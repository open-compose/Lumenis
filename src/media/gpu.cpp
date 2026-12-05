// The GPU path's device (gpu.h, docs/spec/gpu.md): a QRhi on a thread of its own, the compute shaders of
// src/media/shaders/ (baked into the program by qt_add_shaders, CMakeLists.txt), and the operations that run them.
//
// Each operation uploads its pictures as 32-bit float RGBA textures, runs one compute shader over them and reads the
// result back. That round trip costs more than the CPU's blend for one picture; the GPU pays once whole chains stay on
// it (ROADMAP Phase 13, G3 and G4). These first operations are the path's groundwork and its self-test.

#include "lumenis/media/gpu.h"

#include <QtGlobal>

#if LUMENIS_HAVE_GPU

#include <QCoreApplication>
#include <QFile>
#include <QVersionNumber>

#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
#include <rhi/qrhi.h>
#else
#include <QtGui/private/qrhi_p.h>
#include <QtGui/private/qshader_p.h>
#if defined(Q_OS_MACOS)
#include <QtGui/private/qrhimetal_p.h>
#elif defined(Q_OS_WIN)
#include <QtGui/private/qrhid3d11_p.h>
#elif QT_CONFIG(vulkan)
#include <QtGui/private/qrhivulkan_p.h>
#endif
#endif

#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN) && QT_CONFIG(vulkan)
#include <QVulkanInstance>
#define LUMENIS_GPU_VULKAN 1
#endif

#endif // LUMENIS_HAVE_GPU

#include <algorithm>
#include <atomic>
#include <cmath>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <functional>
#include <list>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace lumenis::media::gpu {

namespace {

std::atomic<bool> enabledFlag{true};

} // namespace

bool disabledByEnvironment() {
    return qEnvironmentVariableIntValue("LUMENIS_NO_GPU") != 0;
}

void setEnabled(bool on) {
    enabledFlag = on;
}

QString describe(const Status& s) {
    if (!s.built || (s.started && !s.available)) return QStringLiteral("none (%1)").arg(s.reason);
    if (!s.started) return QStringLiteral("not checked yet");
    QString text = QStringLiteral("%1, %2").arg(s.backend, s.device);
    if (s.software) text += QStringLiteral(" (software)");
    if (!s.enabled) text += QStringLiteral(", turned off (Render setting: Disable GPU effects)");
    return text;
}

#if LUMENIS_HAVE_GPU

namespace {

// The compute shaders, in the order of Device::pipelines_.
enum class Kernel { Mix, Over, Count };
const char* const kShaderFiles[] = {":/lumenis/gpu/mix.comp.qsb", ":/lumenis/gpu/over.comp.qsb"};

// The work queue of the device's thread: run() hands a job over and waits for it.
class Thread {
public:
    Thread() : thread_([this] { loop(); }) {}
    ~Thread() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        wake_.notify_one();
        thread_.join();
    }
    Thread(const Thread&) = delete;
    Thread& operator=(const Thread&) = delete;

    template <typename F>
    auto run(F f) -> decltype(f()) {
        using R = decltype(f());
        std::packaged_task<R()> task(std::move(f));
        std::future<R> done = task.get_future();
        if (std::this_thread::get_id() == thread_.get_id()) {
            task();
            return done.get();
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            jobs_.emplace_back([&task] { task(); });
        }
        wake_.notify_one();
        return done.get();
    }

    void post(std::function<void()> job) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            jobs_.push_back(std::move(job));
        }
        wake_.notify_one();
    }

private:
    void loop() {
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                wake_.wait(lock, [this] { return stopping_ || !jobs_.empty(); });
                if (jobs_.empty()) return;
                job = std::move(jobs_.front());
                jobs_.pop_front();
            }
            job();
        }
    }

    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::function<void()>> jobs_;
    bool stopping_ = false;
    std::thread thread_; // last: it starts with the members above made
};

// Textures and bindings for one picture size, kept for the next picture of that size (a sequence's frames).
struct Slot {
    QSize size;
    std::unique_ptr<QRhiTexture> a, b, result;
    std::unique_ptr<QRhiShaderResourceBindings> bindings;
};

// The device, made and used on the device's thread only.
class Device {
public:
    explicit Device(bool preferSoftware) { make(preferSoftware); }
    ~Device() {
        slots_.clear();
        for (auto& p : pipelines_) p.reset();
        layout_.reset();
        sampler_.reset();
        uniforms_.reset();
        rhi_.reset();
#if LUMENIS_GPU_VULKAN
        vulkan_.reset();
#endif
    }

    const Status& status() const { return status_; }

    // One kernel over `a` and `b` (the same size), `value` its parameter. Nothing when it fails.
    std::optional<Picture> run(Kernel kernel, const Picture& a, const Picture& b, float value) {
        if (!rhi_ || a.isNull() || a.width() != b.width() || a.height() != b.height()) return std::nullopt;
        Slot* slot = slotFor(QSize(a.width(), a.height()));
        if (!slot) return std::nullopt;
        QRhiCommandBuffer* cb = nullptr;
        if (rhi_->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess) return std::nullopt;
        QRhiResourceUpdateBatch* in = rhi_->nextResourceUpdateBatch();
        in->uploadTexture(slot->a.get(), upload(a));
        in->uploadTexture(slot->b.get(), upload(b));
        struct {
            float values[4];
            qint32 size[4];
        } params{{value, 0, 0, 0}, {a.width(), a.height(), 0, 0}};
        in->updateDynamicBuffer(uniforms_.get(), 0, sizeof(params), &params);
        cb->beginComputePass(in);
        cb->setComputePipeline(pipelines_[static_cast<int>(kernel)].get());
        cb->setShaderResources(slot->bindings.get());
        cb->dispatch((a.width() + 15) / 16, (a.height() + 15) / 16, 1);
        QRhiResourceUpdateBatch* out = rhi_->nextResourceUpdateBatch();
        QRhiReadbackResult read;
        out->readBackTexture(QRhiReadbackDescription(slot->result.get()), &read);
        cb->endComputePass(out);
        if (rhi_->endOffscreenFrame() != QRhi::FrameOpSuccess) return std::nullopt;
        const qsizetype bytes = static_cast<qsizetype>(a.width()) * a.height() * 4 * qsizetype(sizeof(float));
        if (read.data.size() < bytes) return std::nullopt;
        Picture result = Picture::uninitialized(a.width(), a.height());
        std::memcpy(result.data().data(), read.data.constData(), static_cast<std::size_t>(bytes));
        return result;
    }

private:
    static QRhiTextureUploadDescription upload(const Picture& p) {
        const qsizetype bytes = static_cast<qsizetype>(p.data().size()) * qsizetype(sizeof(float));
        // No copy: the picture outlives the frame, which uploads before endOffscreenFrame() returns.
        const QByteArray raw = QByteArray::fromRawData(reinterpret_cast<const char*>(p.data().data()), bytes);
        return QRhiTextureUploadDescription({0, 0, QRhiTextureSubresourceUploadDescription(raw)});
    }

    void make(bool preferSoftware) {
        status_.built = true;
        status_.started = true;
        status_.enabled = enabledFlag;
        if (disabledByEnvironment()) {
            status_.reason = QStringLiteral("turned off by LUMENIS_NO_GPU");
            return;
        }
        const QRhi::Flags flags = preferSoftware ? QRhi::PreferSoftwareRenderer : QRhi::Flags();
#if defined(Q_OS_MACOS)
        QRhiMetalInitParams params;
        rhi_.reset(QRhi::create(QRhi::Metal, &params, flags));
        status_.backend = QStringLiteral("Metal");
#elif defined(Q_OS_WIN)
        QRhiD3D11InitParams params;
        rhi_.reset(QRhi::create(QRhi::D3D11, &params, flags));
        status_.backend = QStringLiteral("Direct3D 11");
#elif LUMENIS_GPU_VULKAN
        status_.backend = QStringLiteral("Vulkan");
        vulkan_ = std::make_unique<QVulkanInstance>();
        vulkan_->setApiVersion(QVersionNumber(1, 1));
        vulkan_->setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
        if (!vulkan_->create()) {
            status_.reason = QStringLiteral("no Vulkan (a graphics driver with Vulkan, and on Linux a desktop session)");
            vulkan_.reset();
            return;
        }
        QRhiVulkanInitParams params;
        params.inst = vulkan_.get();
        rhi_.reset(QRhi::create(QRhi::Vulkan, &params, flags));
#else
        status_.reason = QStringLiteral("no graphics interface for this system");
        return;
#endif
        if (!rhi_) {
            status_.reason = QStringLiteral("the graphics driver would not start a %1 device").arg(status_.backend);
            return;
        }
        const QRhiDriverInfo info = rhi_->driverInfo();
        status_.device = QString::fromUtf8(info.deviceName);
        status_.software = info.deviceType == QRhiDriverInfo::CpuDevice;
        if (!rhi_->isFeatureSupported(QRhi::Compute)) return fail(QStringLiteral("the device has no compute shaders"));
        if (!rhi_->isTextureFormatSupported(QRhiTexture::RGBA32F, QRhiTexture::UsedWithLoadStore)) {
            return fail(QStringLiteral("the device cannot write 32-bit float pictures"));
        }
        uniforms_.reset(rhi_->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 32));
        sampler_.reset(rhi_->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None,
                                        QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
        if (!uniforms_->create() || !sampler_->create()) return fail(QStringLiteral("could not make its buffers"));
        // The bindings' layout, for the pipelines; each size's slot has its own set of the same layout.
        Slot probe;
        if (!makeSlot(probe, QSize(16, 16))) return fail(QStringLiteral("could not make textures"));
        layout_ = std::move(probe.bindings);
        for (int k = 0; k < static_cast<int>(Kernel::Count); ++k) {
            QFile file(QString::fromLatin1(kShaderFiles[k]));
            if (!file.open(QIODevice::ReadOnly)) return fail(QStringLiteral("its shaders are missing"));
            const QShader shader = QShader::fromSerialized(file.readAll());
            if (!shader.isValid()) return fail(QStringLiteral("its shaders are not readable by this Qt"));
            pipelines_[k].reset(rhi_->newComputePipeline());
            pipelines_[k]->setShaderStage({QRhiShaderStage::Compute, shader});
            pipelines_[k]->setShaderResourceBindings(layout_.get());
            if (!pipelines_[k]->create()) return fail(QStringLiteral("its shaders would not build"));
        }
        status_.available = selfTest();
        if (!status_.available) fail(QStringLiteral("its results differ from the processor's"));
    }

    void fail(const QString& why) {
        status_.reason = why;
        status_.available = false;
        slots_.clear();
        for (auto& p : pipelines_) p.reset();
        layout_.reset();
        sampler_.reset();
        uniforms_.reset();
        rhi_.reset();
    }

    bool makeSlot(Slot& slot, QSize size) {
        slot.size = size;
        slot.a.reset(rhi_->newTexture(QRhiTexture::RGBA32F, size));
        slot.b.reset(rhi_->newTexture(QRhiTexture::RGBA32F, size));
        slot.result.reset(rhi_->newTexture(QRhiTexture::RGBA32F, size, 1, QRhiTexture::UsedWithLoadStore));
        if (!slot.a->create() || !slot.b->create() || !slot.result->create()) return false;
        slot.bindings.reset(rhi_->newShaderResourceBindings());
        slot.bindings->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::ComputeStage, uniforms_.get()),
            QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::ComputeStage, slot.a.get(), sampler_.get()),
            QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::ComputeStage, slot.b.get(), sampler_.get()),
            QRhiShaderResourceBinding::imageStore(3, QRhiShaderResourceBinding::ComputeStage, slot.result.get(), 0),
        });
        return slot.bindings->create();
    }

    // The slot for a size, made when there is none; the four most recent sizes are kept, the latest first.
    Slot* slotFor(QSize size) {
        for (auto it = slots_.begin(); it != slots_.end(); ++it) {
            if (it->size == size) {
                slots_.splice(slots_.begin(), slots_, it);
                return &slots_.front();
            }
        }
        slots_.emplace_front();
        if (!makeSlot(slots_.front(), size)) {
            slots_.pop_front();
            return nullptr;
        }
        if (slots_.size() > 4) slots_.pop_back();
        return &slots_.front();
    }

    // The kernels against the CPU's blends (compositor.cpp) on a small picture of varied values.
    bool selfTest() {
        Picture a = Picture::uninitialized(37, 23);
        Picture b = Picture::uninitialized(37, 23);
        for (std::size_t i = 0; i < a.data().size(); ++i) {
            a.data()[i] = static_cast<float>((i * 37) % 101) / 100.0f;
            b.data()[i] = static_cast<float>((i * 53) % 97) / 96.0f;
        }
        auto close = [](const std::optional<Picture>& got, const Picture& want) {
            if (!got || got->data().size() != want.data().size()) return false;
            for (std::size_t i = 0; i < want.data().size(); ++i) {
                if (std::abs(got->data()[i] - want.data()[i]) > 1e-5f) return false;
            }
            return true;
        };
        return close(run(Kernel::Mix, a, b, 0.3f), media::mix(a, b, 0.3)) &&
               close(run(Kernel::Over, a, b, 0.0f), media::over(a, b));
    }

    Status status_;
#if LUMENIS_GPU_VULKAN
    std::unique_ptr<QVulkanInstance> vulkan_; // declared first, so it goes after the device made on it
#endif
    std::unique_ptr<QRhi> rhi_;
    std::unique_ptr<QRhiBuffer> uniforms_;
    std::unique_ptr<QRhiSampler> sampler_;
    std::unique_ptr<QRhiShaderResourceBindings> layout_;
    std::unique_ptr<QRhiComputePipeline> pipelines_[static_cast<int>(Kernel::Count)];
    std::list<Slot> slots_;
};

// The thread and the device on it. The device is made on first use, or again when the software choice changes.
struct Path {
    // Without shutdown() (it is called at exit and after tests), a device left at static destruction is not destroyed:
    // the graphics driver and Qt's platform may be gone by then.
    ~Path() { (void)device.release(); }
    std::mutex mutex; // guards thread's existence and the fields below
    std::unique_ptr<Thread> thread;
    std::unique_ptr<Device> device; // touched on the thread only
    bool preferSoftware = false;
    bool made = false;
    Status status;
    std::shared_future<void> ready;
};

Path& path() {
    static Path p;
    return p;
}

// Starts the thread and the device's making; returns when it will be ready.
std::shared_future<void> ensureStarted() {
    Path& p = path();
    std::lock_guard<std::mutex> lock(p.mutex);
    if (!p.thread) {
        p.thread = std::make_unique<Thread>();
        // Ended before Qt's platform goes (the Vulkan instance needs it): at aboutToQuit, and app/main.cpp calls
        // shutdown() when the event loop ends.
        if (QCoreApplication* app = QCoreApplication::instance()) {
            QObject::connect(app, &QCoreApplication::aboutToQuit, app, [] { shutdown(); });
        }
    }
    if (!p.made) {
        p.made = true;
        auto promise = std::make_shared<std::promise<void>>();
        p.ready = promise->get_future().share();
        const bool software = p.preferSoftware;
        p.thread->post([software, promise] {
            Path& q = path();
            q.device.reset();
            auto device = std::make_unique<Device>(software);
            {
                std::lock_guard<std::mutex> guard(q.mutex);
                q.status = device->status();
            }
            q.device = std::move(device);
            promise->set_value();
        });
    }
    return p.ready;
}

std::optional<Picture> runKernel(Kernel kernel, const Picture& a, const Picture& b, float value) {
    if (!usable()) return std::nullopt;
    Path& p = path();
    Thread* thread = nullptr;
    {
        std::lock_guard<std::mutex> lock(p.mutex);
        thread = p.thread.get();
    }
    if (!thread) return std::nullopt;
    return thread->run([&]() -> std::optional<Picture> {
        Device* device = path().device.get();
        if (!device || !device->status().available) return std::nullopt;
        return device->run(kernel, a, b, value);
    });
}

} // namespace

Status status() {
    ensureStarted().wait();
    Path& p = path();
    std::lock_guard<std::mutex> lock(p.mutex);
    Status s = p.status;
    s.enabled = enabledFlag && !disabledByEnvironment();
    return s;
}

Status currentStatus() {
    Path& p = path();
    std::lock_guard<std::mutex> lock(p.mutex);
    if (!p.made || !p.ready.valid() || p.ready.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        Status s;
        s.built = true;
        s.enabled = enabledFlag && !disabledByEnvironment();
        return s;
    }
    Status s = p.status;
    s.enabled = enabledFlag && !disabledByEnvironment();
    return s;
}

void start() {
    ensureStarted();
}

void setPreferSoftware(bool on) {
    Path& p = path();
    std::lock_guard<std::mutex> lock(p.mutex);
    if (p.preferSoftware == on) return;
    p.preferSoftware = on;
    // Made again on its next use.
    p.made = false;
}

bool usable() {
    if (!enabledFlag || disabledByEnvironment()) return false;
    const Status s = status();
    return s.available;
}

std::optional<Picture> mix(const Picture& a, const Picture& b, double t) {
    return runKernel(Kernel::Mix, a, b, static_cast<float>(std::clamp(t, 0.0, 1.0)));
}

std::optional<Picture> over(const Picture& top, const Picture& bottom) {
    return runKernel(Kernel::Over, top, bottom, 0.0f);
}

void shutdown() {
    Path& p = path();
    std::unique_ptr<Thread> thread;
    {
        std::lock_guard<std::mutex> lock(p.mutex);
        thread = std::move(p.thread);
        p.made = false;
        p.status = Status{};
    }
    if (!thread) return;
    thread->run([] { path().device.reset(); });
    thread.reset();
}

#else // !LUMENIS_HAVE_GPU

Status status() {
    Status s;
    s.reason = QStringLiteral("this build has no GPU path (Qt's private GUI headers or Qt Shader Tools were missing)");
    s.enabled = enabledFlag;
    return s;
}

Status currentStatus() {
    return status();
}
void start() {}
void setPreferSoftware(bool) {}
bool usable() {
    return false;
}
std::optional<Picture> mix(const Picture&, const Picture&, double) {
    return std::nullopt;
}
std::optional<Picture> over(const Picture&, const Picture&) {
    return std::nullopt;
}
void shutdown() {}

#endif // LUMENIS_HAVE_GPU

} // namespace lumenis::media::gpu
