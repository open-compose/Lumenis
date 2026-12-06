// The GPU path's device (gpu.h, docs/spec/gpu.md): a QRhi on a thread of its own, the compute shaders of
// src/media/shaders/ (baked into the program by qt_add_shaders, CMakeLists.txt), and the operations that run them.
//
// A chain (gpu.h, G2) uploads its input pictures as 32-bit float RGBA textures, runs one compute shader per step, each
// writing a texture of the device's pool that later steps read, and reads the last back: one round trip however long
// the chain. Every kernel shares one layout of bindings (src/media/shaders/common.glsl's): a block of parameters, two
// pictures, a table (curves, LUTs) and the result.

#include "lumenis/media/gpu.h"

#include "lumenis/media/color_correction.h"
#include "lumenis/media/color_transform.h"
#include "lumenis/media/lut_file.h"
#include "lumenis/media/optical_flow.h"

#include <QtGlobal>

#if LUMENIS_HAVE_GPU

#include <QCoreApplication>
#include <QGuiApplication>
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
#include <array>
#include <iterator>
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
#include <string_view>
#include <thread>
#include <vector>

namespace lumenis::media::gpu {

namespace {

std::atomic<bool> enabledFlag{true};
std::atomic<std::uint64_t> chainCount{0};

} // namespace

bool disabledByEnvironment() {
    return qEnvironmentVariableIntValue("LUMENIS_NO_GPU") != 0;
}

void setEnabled(bool on) {
    enabledFlag = on;
}

std::uint64_t chainsRun() {
    return chainCount;
}

QString describe(const Status& s) {
    if (!s.built || (s.started && !s.available)) return QStringLiteral("none (%1)").arg(s.reason);
    if (!s.started) return QStringLiteral("not checked yet");
    QString text = QStringLiteral("%1, %2").arg(s.backend, s.device);
    if (s.software) text += QStringLiteral(" (software)");
    if (!s.enabled) text += QStringLiteral(", turned off (Render setting: Disable GPU effects)");
    return text;
}


// ---------------------------------------------------------------- the chain's steps

namespace {

// The compute shaders, in the order of kShaderFiles.
enum class Kernel { Mix, Over, Faded, FilmMix, Fill, Place, BoxBlur, Transform, Correct, Quantize, Pack, Flow, Warp3d, Count };

} // namespace

// One picture of a chain: an input (`picture` or `owned`) or a step (a kernel over images a and b).
struct Chain::Data {
    struct Node {
        int kernel = -1; // -1 for an input
        Image a = -1, b = -1;
        QSize size;
        const Picture* picture = nullptr;
        std::shared_ptr<const Picture> owned;
        // An 8-bit input (input(QImage)): premultiplied RGBA bytes, uploaded as they are and read as bytes / 255.
        QImage image;
        // A step whose result is the display's bytes (runImage(): Kernel::Pack into an RGBA8 texture), not floats.
        bool packed = false;
        // The kernel's parameters, as common.glsl's block lays them out after its ivec4 size: p[0] ... p[254].
        std::array<float, 1020> params{};
        // A table the kernel reads (curves, a LUT), RGBA rows of tableSize.width().
        std::vector<float> table;
        QSize tableSize;
    };
    std::vector<Node> nodes;
    bool failed = false;

    bool has(Image i) const { return i >= 0 && i < static_cast<Image>(nodes.size()); }
    // A step of `kernel` over a and b, or -1 (and the chain failed) when an image is missing or sizes differ.
    Image step(Kernel kernel, Image a, Image b, QSize size, bool sameSizes) {
        if ((a >= 0 && !has(a)) || (b >= 0 && !has(b)) || size.isEmpty()) return fail();
        if (sameSizes && a >= 0 && b >= 0 && nodes[static_cast<std::size_t>(a)].size != nodes[static_cast<std::size_t>(b)].size) return fail();
        Node n;
        n.kernel = static_cast<int>(kernel);
        n.a = a;
        n.b = b;
        n.size = size;
        nodes.push_back(std::move(n));
        return static_cast<Image>(nodes.size() - 1);
    }
    Image fail() {
        failed = true;
        return -1;
    }
    Node& last() { return nodes.back(); }
};

Use use() {
    const QByteArray v = qgetenv("LUMENIS_GPU_COMPOSE");
    if (v == "0") return Use::Never;
    if (v == "1") return Use::Always;
    return Use::Auto;
}

Chain::Chain() : d_(std::make_unique<Data>()) {}
Chain::~Chain() = default;

Chain::Image Chain::input(const Picture& picture) {
    if (picture.isNull()) return d_->fail();
    Data::Node n;
    n.picture = &picture;
    n.size = QSize(picture.width(), picture.height());
    d_->nodes.push_back(std::move(n));
    return static_cast<Image>(d_->nodes.size() - 1);
}

Chain::Image Chain::input(Picture&& picture) {
    if (picture.isNull()) return d_->fail();
    Data::Node n;
    n.owned = std::make_shared<const Picture>(std::move(picture));
    n.picture = n.owned.get();
    n.size = QSize(n.picture->width(), n.picture->height());
    d_->nodes.push_back(std::move(n));
    return static_cast<Image>(d_->nodes.size() - 1);
}

Chain::Image Chain::input(const QImage& image) {
    if (image.isNull()) return d_->fail();
    Data::Node n;
    // Picture::fromImage()'s bytes: premultiplied RGBA, each divided by 255 (the card's 8-bit normalised read).
    n.image = image.format() == QImage::Format_RGBA8888_Premultiplied ? image : image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    n.size = image.size();
    d_->nodes.push_back(std::move(n));
    return static_cast<Image>(d_->nodes.size() - 1);
}

Chain::Image Chain::quantized(Image picture, EffectPrecision precision) {
    if (!d_->has(picture)) return d_->fail();
    if (precision == EffectPrecision::Bits32) return picture; // nothing to round
    const Image i = d_->step(Kernel::Quantize, picture, -1, size(picture), false);
    if (i >= 0) d_->last().params[0] = precision == EffectPrecision::Bits8 ? 255.0f : 65535.0f;
    return i;
}

Chain::Image Chain::solid(int width, int height, const QColor& colour) {
    const Image i = d_->step(Kernel::Fill, -1, -1, QSize(width, height), false);
    if (i < 0) return i;
    // As Picture::solid(): the colour premultiplied by its alpha, in single precision.
    const float a = static_cast<float>(colour.alphaF());
    auto& p = d_->last().params;
    p[0] = static_cast<float>(colour.redF()) * a;
    p[1] = static_cast<float>(colour.greenF()) * a;
    p[2] = static_cast<float>(colour.blueF()) * a;
    p[3] = a;
    return i;
}

Chain::Image Chain::mix(Image a, Image b, double t) {
    const Image i = d_->step(Kernel::Mix, a, b, size(a), true);
    if (i >= 0) d_->last().params[0] = static_cast<float>(std::clamp(t, 0.0, 1.0));
    return i;
}

Chain::Image Chain::over(Image top, Image bottom) {
    return d_->step(Kernel::Over, top, bottom, size(top), true);
}

Chain::Image Chain::faded(Image picture, double level) {
    const Image i = d_->step(Kernel::Faded, picture, -1, size(picture), false);
    if (i >= 0) d_->last().params[0] = static_cast<float>(std::clamp(level, 0.0, 1.0));
    return i;
}

Chain::Image Chain::filmMix(Image a, Image b, double t) {
    const Image i = d_->step(Kernel::FilmMix, a, b, size(a), true);
    if (i >= 0) d_->last().params[0] = static_cast<float>(std::clamp(t, 0.0, 1.0));
    return i;
}

Chain::Image Chain::placed(Image layer, const Placement& pl) {
    if (!d_->has(layer) || size(layer) != QSize(pl.width, pl.height)) return d_->fail();
    const Image i = d_->step(Kernel::Place, layer, -1, QSize(pl.width, pl.height), false);
    if (i < 0) return i;
    // place.comp's parameters; the processor works in double, the card in float (a ten-thousandth of a pixel at HD).
    auto& p = d_->last().params;
    auto f = [](double v) { return static_cast<float>(v); };
    const float values[] = {f(pl.sx), f(pl.sy), f(pl.dx), f(pl.dy),                          // p[0]
                            f(pl.x0), f(pl.y0), f(pl.x1), f(pl.y1),                          // p[1]
                            pl.background[0], pl.background[1], pl.background[2], pl.background[3], // p[2]
                            pl.level, f(pl.borderWidth), f(pl.borderEdge), (pl.empty ? 1.0f : 0.0f) + (pl.transparent ? 2.0f : 0.0f), // p[3]
                            f(pl.borderColour[0]), f(pl.borderColour[1]), f(pl.borderColour[2]), 0.0f, // p[4]
                            f(pl.borderBlend[0]), f(pl.borderBlend[1]), f(pl.borderBlend[2]), 0.0f};   // p[5]
    std::copy(std::begin(values), std::end(values), p.begin());
    return i;
}

Chain::Image Chain::flowed(Image a, Image b, const FlowField& flow, double t) {
    const Image i = d_->step(Kernel::Flow, a, b, size(a), true);
    if (i < 0) return i;
    Data::Node& n = d_->last();
    const bool field = !flow.isEmpty() && flow.columns > 0 && flow.rows > 0;
    n.params[0] = static_cast<float>(std::clamp(t, 0.0, 1.0));
    n.params[1] = static_cast<float>(flow.block);
    n.params[2] = field ? static_cast<float>(flow.columns) : 0.0f;
    n.params[3] = field ? static_cast<float>(flow.rows) : 0.0f;
    if (field) {
        // The field as a table: a texel a block, its motion in red and green.
        n.tableSize = QSize(flow.columns, flow.rows);
        n.table.assign(static_cast<std::size_t>(flow.columns) * static_cast<std::size_t>(flow.rows) * 4, 0.0f);
        for (std::size_t k = 0; k < flow.dx.size() && k * 4 + 1 < n.table.size(); ++k) {
            n.table[k * 4] = flow.dx[k];
            n.table[k * 4 + 1] = flow.dy[k];
        }
    }
    return i;
}

Chain::Image Chain::warped3d(Image layer, const Warp3d& g) {
    const Image i = d_->step(Kernel::Warp3d, layer, -1, size(layer), false);
    if (i < 0) return i;
    if (size(layer) != QSize(g.width, g.height)) return d_->fail();
    // warp3d.comp's parameters.
    float* p = d_->last().params.data();
    std::copy(g.map.begin(), g.map.end(), p);
    p[9] = g.threshold;
    p[10] = g.t;
    p[11] = static_cast<float>((g.none ? 1 : 0) | (g.inFront ? 2 : 0) | (g.highlight ? 4 : 0));
    std::copy(g.crop.begin(), g.crop.end(), p + 12);
    p[16] = static_cast<float>(g.width);
    p[17] = static_cast<float>(g.height);
    p[18] = g.border;
    p[19] = g.borderSoft;
    std::copy(g.borderColour.begin(), g.borderColour.end(), p + 20);
    p[23] = static_cast<float>(g.borderType);
    const float highlight[] = {g.hx, g.hy, g.hr, g.hsoft, g.hintensity, g.hcos, g.hsin, g.haspect};
    std::copy(std::begin(highlight), std::end(highlight), p + 24);
    std::copy(g.highlightColour.begin(), g.highlightColour.end(), p + 32);
    p[35] = g.opacity;
    return i;
}

Chain::Image Chain::blurred(Image picture, int rx, int ry) {
    if (!d_->has(picture)) return d_->fail();
    // As color_effects.cpp's boxBlur(), three times across and three times down; a radius of 0 leaves it.
    Image at = picture;
    for (const auto& [radius, across] : {std::pair{rx, 1.0f}, std::pair{ry, 0.0f}}) {
        if (radius <= 0) continue;
        for (int pass = 0; pass < 3; ++pass) {
            at = d_->step(Kernel::BoxBlur, at, -1, size(at), false);
            if (at < 0) return at;
            d_->last().params[0] = static_cast<float>(radius);
            d_->last().params[1] = across;
        }
    }
    // A blur of nothing is the picture itself: faded by 1 so the chain still has a step to run.
    return at == picture ? faded(picture, 1.0) : at;
}

namespace {

// transform.comp's operations: each five vec4s of the parameters, a header (type, table row, entries, another row) and
// four of values; the tables in rows of kTableWidth texels.
enum class ColorOp { Curve = 0, Matrix = 1, CdlSop = 2, CdlSaturation = 3, LutFile = 4, Cube = 5, Bytes = 6 };
constexpr int kTableWidth = 4096;
constexpr int kOpVectors = 5;
constexpr int kMaxColorOps = (255 - 1) / kOpVectors;
constexpr int kCurveEntries = 4096; // a tabulated curve's
constexpr int kCubeSize = 33;       // a baked mapping's

// The parameters and table of a colorTransformed() step, as they are built.
struct ColorProgram {
    std::array<float, 1020>* params;
    std::vector<float>* table;
    int ops = 0;
    int rows = 0;
    // Room for `entries` RGBA texels from a new row; its first row.
    int reserve(int entries) {
        const int row = rows;
        rows += (entries + kTableWidth - 1) / kTableWidth;
        table->resize(static_cast<std::size_t>(rows) * kTableWidth * 4, 0.0f);
        return row;
    }
    void texel(int row, int index, const std::array<double, 3>& rgb) {
        const std::size_t at = (static_cast<std::size_t>(row) * kTableWidth + static_cast<std::size_t>(index)) * 4;
        for (std::size_t c = 0; c < 3; ++c) (*table)[at + c] = static_cast<float>(rgb[c]);
    }
    // A new operation's header and values (p[1 + 5n] ...); false when there is no room for it.
    bool add(ColorOp type, std::array<float, 4> header, std::initializer_list<std::array<double, 4>> values) {
        if (ops >= kMaxColorOps) return false;
        header[0] = static_cast<float>(type);
        float* p = params->data() + (1 + ops * kOpVectors) * 4;
        std::copy(header.begin(), header.end(), p);
        int k = 1;
        for (const auto& v : values) {
            for (std::size_t c = 0; c < 4; ++c) p[k * 4 + static_cast<int>(c)] = static_cast<float>(v[c]);
            ++k;
        }
        ++ops;
        (*params)[0] = static_cast<float>(ops);
        return true;
    }
};

// The lowest and highest value each step after `from` meets on its input, any channel, over the 8-bit colours' corners
// and a grid between them (a matrix's extremes are at the corners), for tabulating curves and baking mappings.
std::vector<std::array<double, 6>> stepRanges(const QList<ColorStep>& steps, qsizetype from, const std::array<double, 256>& lead) {
    std::vector<std::array<double, 6>> ranges(static_cast<std::size_t>(steps.size()),
                                              std::array<double, 6>{1e300, 1e300, 1e300, -1e300, -1e300, -1e300});
    auto visit = [&](std::array<double, 3> c) {
        for (qsizetype i = from; i < steps.size(); ++i) {
            auto& r = ranges[static_cast<std::size_t>(i)];
            for (std::size_t k = 0; k < 3; ++k) {
                r[k] = std::min(r[k], c[k]);
                r[3 + k] = std::max(r[3 + k], c[k]);
            }
            const ColorStep& s = steps.at(i);
            if (s.mapping) {
                c = s.mapping(c);
            } else if (s.isMatrix) {
                const auto& m = s.matrix;
                c = {m[0] * c[0] + m[1] * c[1] + m[2] * c[2], m[3] * c[0] + m[4] * c[1] + m[5] * c[2], m[6] * c[0] + m[7] * c[1] + m[8] * c[2]};
            } else if (s.curve) {
                for (double& v : c) v = s.curve(v);
            }
        }
    };
    constexpr int kGrid = 18; // every 15th code value, 0 to 255
    for (int r = 0; r < kGrid; ++r) {
        for (int g = 0; g < kGrid; ++g) {
            for (int b = 0; b < kGrid; ++b) {
                visit({lead[static_cast<std::size_t>(r * 15)], lead[static_cast<std::size_t>(g * 15)], lead[static_cast<std::size_t>(b * 15)]});
            }
        }
    }
    for (std::size_t v = 0; v < 256; ++v) visit({lead[v], lead[v], lead[v]});
    return ranges;
}

} // namespace

Chain::Image Chain::colorTransformed(Image picture, const QStringList& names) {
    if (!d_->has(picture)) return d_->fail();
    const QList<ColorStep> steps = colorTransformationSteps(names);
    if (steps.isEmpty()) return faded(picture, 1.0); // nothing to apply: the picture, as a step
    const Image i = d_->step(Kernel::Transform, picture, -1, size(picture), false);
    if (i < 0) return i;
    Data::Node& node = d_->last();
    ColorProgram program{&node.params, &node.table};
    // The curves before the first step that mixes channels, as applyColorTransformations()' table of the 8-bit values.
    qsizetype first = 0;
    while (first < steps.size() && !steps.at(first).mixes()) ++first;
    std::array<double, 256> lead{};
    for (std::size_t v = 0; v < 256; ++v) {
        double x = static_cast<double>(v) / 255.0;
        for (qsizetype k = 0; k < first; ++k) {
            if (steps.at(k).curve) x = steps.at(k).curve(x);
        }
        lead[v] = x;
    }
    bool ok = true;
    const int leadRow = program.reserve(256);
    for (std::size_t v = 0; v < 256; ++v) program.texel(leadRow, static_cast<int>(v), {lead[v], lead[v], lead[v]});
    ok = ok && program.add(ColorOp::Bytes, {0, float(leadRow), 256, 0}, {});
    const auto ranges = stepRanges(steps, first, lead);
    for (qsizetype k = first; k < steps.size() && ok; ++k) {
        const ColorStep& s = steps.at(k);
        const auto& range = ranges[static_cast<std::size_t>(k)];
        if (s.cdlSop) {
            const auto& n = *s.cdlSop;
            ok = program.add(ColorOp::CdlSop, {}, {{n[0], n[1], n[2], 0}, {n[3], n[4], n[5], 0}, {n[6], n[7], n[8], 0}});
        } else if (s.cdlSaturation) {
            ok = program.add(ColorOp::CdlSaturation, {}, {{*s.cdlSaturation, 0, 0, 0}});
        } else if (s.lut) {
            const LutFile& lut = *s.lut;
            const int entries1D = lut.table1D.size() >= 2 ? static_cast<int>(lut.table1D.size()) : 0;
            const bool cube = lut.size3D >= 2 && lut.table3D.size() == static_cast<qsizetype>(lut.size3D) * lut.size3D * lut.size3D;
            const int row1D = entries1D ? program.reserve(entries1D) : 0;
            for (int e = 0; e < entries1D; ++e) {
                program.texel(row1D + e / kTableWidth, e % kTableWidth, lut.table1D.at(e));
            }
            const int entries3D = cube ? static_cast<int>(lut.table3D.size()) : 0;
            const int row3D = entries3D ? program.reserve(entries3D) : 0;
            for (int e = 0; e < entries3D; ++e) program.texel(row3D + e / kTableWidth, e % kTableWidth, lut.table3D.at(e));
            ok = program.add(ColorOp::LutFile, {0, float(row1D), float(entries1D), float(row3D)},
                             {{cube ? static_cast<double>(lut.size3D) : 0.0, 0, 0, 0},
                              {lut.domainMin[0], lut.domainMin[1], lut.domainMin[2], 0},
                              {lut.domainMax[0], lut.domainMax[1], lut.domainMax[2], 0}});
        } else if (s.isMatrix) {
            const auto& m = s.matrix;
            ok = program.add(ColorOp::Matrix, {}, {{m[0], m[1], m[2], 0}, {m[3], m[4], m[5], 0}, {m[6], m[7], m[8], 0}});
        } else if (s.mapping) {
            // A provider's mapping: a cube over the colours it meets, looked up trilinearly.
            std::array<double, 3> low{range[0], range[1], range[2]}, high{range[3], range[4], range[5]};
            for (std::size_t c = 0; c < 3; ++c) {
                if (high[c] - low[c] < 1e-6) high[c] = low[c] + 1e-6;
            }
            const int row = program.reserve(kCubeSize * kCubeSize * kCubeSize);
            int e = 0;
            for (int b = 0; b < kCubeSize; ++b) {
                for (int g = 0; g < kCubeSize; ++g) {
                    for (int r = 0; r < kCubeSize; ++r, ++e) {
                        const std::array<int, 3> at{r, g, b};
                        std::array<double, 3> c{};
                        for (std::size_t x = 0; x < 3; ++x) c[x] = low[x] + (high[x] - low[x]) * at[x] / (kCubeSize - 1.0);
                        program.texel(row + e / kTableWidth, e % kTableWidth, s.mapping(c));
                    }
                }
            }
            ok = program.add(ColorOp::Cube, {0, 0, 0, float(row)},
                             {{kCubeSize, 0, 0, 0}, {low[0], low[1], low[2], 0}, {high[0], high[1], high[2], 0}});
        } else if (s.curve) {
            // A curve after a mixing step: tabulated over the values it meets, spaced evenly in asinh(v / s) so that the
            // entries crowd about black, where log and power curves bend most, and thin out over a scene-linear range's
            // highlights (an even spacing over 0 to 80 was two 8-bit steps out near black).
            constexpr double scale = 1.0 / 256.0;
            const double low = std::asinh(std::min({range[0], range[1], range[2]}) / scale) - 0.01;
            const double high = std::asinh(std::max({range[3], range[4], range[5]}) / scale) + 0.01;
            const int row = program.reserve(kCurveEntries);
            for (int e = 0; e < kCurveEntries; ++e) {
                const double v = s.curve(scale * std::sinh(low + (high - low) * e / (kCurveEntries - 1.0)));
                program.texel(row, e, {v, v, v});
            }
            ok = program.add(ColorOp::Curve, {0, float(row), kCurveEntries, 0}, {{low, high, scale, 0}});
        }
    }
    if (!ok) return d_->fail(); // more steps than the parameters hold: the processor's
    node.tableSize = QSize(kTableWidth, std::max(program.rows, 1));
    return i;
}

Chain::Image Chain::colorCorrected(Image picture, const model::ColorCorrection& correction) {
    if (!d_->has(picture)) return d_->fail();
    const Image i = d_->step(Kernel::Correct, picture, -1, size(picture), false);
    if (i < 0) return i;
    if (!CorrectionPlan(correction).gpuParameters(d_->last().params.data(), d_->last().params.size())) return d_->fail();
    return i;
}

std::optional<Picture> Chain::inputPicture(Image image) const {
    if (!d_->has(image)) return std::nullopt;
    const Data::Node& n = d_->nodes[static_cast<std::size_t>(image)];
    if (n.kernel >= 0) return std::nullopt;
    if (!n.image.isNull()) return Picture::fromImage(n.image, n.size.width(), n.size.height());
    return *n.picture;
}

QSize Chain::size(Image image) const {
    return d_->has(image) ? d_->nodes[static_cast<std::size_t>(image)].size : QSize();
}

bool Chain::failed() const {
    return d_->failed;
}

std::optional<Chain::Image> warp3dOver(Chain& chain, Chain::Image segment, Chain::Image behind, const Warp3d& warp) {
    // warp3dComposite(): the sources swapped as asked, the background the colour, what is behind, or transparent.
    if (warp.swap && behind < 0) return std::nullopt;
    const Chain::Image foreground = warp.swap ? behind : segment;
    Chain::Image under = warp.swap ? segment : behind;
    if (warp.background) {
        under = chain.solid(warp.width, warp.height, *warp.background);
    } else if (under < 0) {
        under = chain.solid(warp.width, warp.height, QColor(0, 0, 0, 0));
    }
    const Chain::Image placed = chain.warped3d(foreground, warp);
    if (placed < 0 || under < 0) return std::nullopt;
    return chain.over(placed, under);
}

std::optional<Chain::Image> dissolveFamily(Chain& chain, const QString& name, Chain::Image outgoing, Chain::Image incoming,
                                           double progress, const QColor& colour) {
    // As transitionPicture() in compositor.cpp, step for step.
    const QSize size = chain.size(outgoing);
    if (name == QLatin1String("Dissolve")) return chain.mix(outgoing, incoming, progress);
    if (name == QLatin1String("Fade to Color")) return chain.mix(outgoing, chain.solid(size.width(), size.height(), colour), progress);
    if (name == QLatin1String("Fade from Color")) return chain.mix(chain.solid(size.width(), size.height(), colour), incoming, progress);
    if (name == QLatin1String("Dip to Color")) {
        const Chain::Image solid = chain.solid(size.width(), size.height(), colour);
        return progress < 0.5 ? chain.mix(outgoing, solid, progress * 2.0) : chain.mix(solid, incoming, progress * 2.0 - 1.0);
    }
    if (name == QLatin1String("Film Dissolve") || name == QLatin1String("Film Fade")) return chain.filmMix(outgoing, incoming, progress);
    return std::nullopt;
}

std::optional<Picture> mix(const Picture& a, const Picture& b, double t) {
    Chain chain;
    return chain.run(chain.mix(chain.input(a), chain.input(b), t));
}

std::optional<Picture> over(const Picture& top, const Picture& bottom) {
    Chain chain;
    return chain.run(chain.over(chain.input(top), chain.input(bottom)));
}

#if LUMENIS_HAVE_GPU

namespace {

const char* const kShaderFiles[] = {":/lumenis/gpu/mix.comp.qsb", ":/lumenis/gpu/over.comp.qsb", ":/lumenis/gpu/faded.comp.qsb",
                                    ":/lumenis/gpu/film_mix.comp.qsb", ":/lumenis/gpu/fill.comp.qsb", ":/lumenis/gpu/place.comp.qsb",
                                    ":/lumenis/gpu/box_blur.comp.qsb", ":/lumenis/gpu/transform.comp.qsb",
                                    ":/lumenis/gpu/correct.comp.qsb", ":/lumenis/gpu/quantize.comp.qsb",
                                    ":/lumenis/gpu/pack.comp.qsb", ":/lumenis/gpu/flow.comp.qsb",
                                    ":/lumenis/gpu/warp3d.comp.qsb"};
static_assert(std::size(kShaderFiles) == static_cast<std::size_t>(Kernel::Count));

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

// The device, made and used on the device's thread only.
class Device {
public:
    explicit Device(bool preferSoftware) { make(preferSoftware); }
    ~Device() { release(); }

    const Status& status() const { return status_; }
    bool holdsGraphics() const { return rhi_ != nullptr; }

    // A chain's steps on the device and `result` read back, tightly packed rows (RGBA32F, or 8-bit for a packed step);
    // nothing when it fails.
    std::optional<QByteArray> run(const Chain::Data& chain, Chain::Image result) {
        if (!rhi_ || chain.failed || !chain.has(result)) return std::nullopt;
        // An input as the result is read back by its caller, who has it (and an 8-bit one is no float picture).
        if (chain.nodes[static_cast<std::size_t>(result)].kernel < 0) return std::nullopt;
        const std::size_t count = static_cast<std::size_t>(result) + 1; // nodes after the result are not needed
        const int largest = rhi_->resourceLimit(QRhi::TextureSizeMax);
        for (std::size_t i = 0; i < count; ++i) {
            const QSize size = chain.nodes[i].size;
            if (size.width() > largest || size.height() > largest) return std::nullopt;
        }
        // A texture for every node, from the pool; given back when the chain is done.
        std::vector<QRhiTexture*> textures(count, nullptr);
        struct GiveBack {
            Device* device;
            std::vector<QRhiTexture*>* textures;
            ~GiveBack() {
                for (QRhiTexture*& t : *textures) device->giveBack(t);
            }
        } giveBack{this, &textures};
        for (std::size_t i = 0; i < count; ++i) {
            const Chain::Data::Node& n = chain.nodes[i];
            const bool bytes = !n.image.isNull() || n.packed;
            textures[i] = take(n.size, bytes ? QRhiTexture::RGBA8 : QRhiTexture::RGBA32F, n.kernel >= 0);
            if (!textures[i]) return std::nullopt;
        }
        std::size_t steps = 0;
        for (std::size_t i = 0; i < count; ++i) steps += chain.nodes[i].kernel >= 0 ? 1u : 0u;
        if (steps == 0) return std::nullopt; // nothing to run: the caller has the picture already
        while (uniforms_.size() < steps) {
            std::unique_ptr<QRhiBuffer> buffer(rhi_->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, kParamsBytes));
            if (!buffer->create()) return std::nullopt;
            uniforms_.push_back(std::move(buffer));
        }
        // Tables the chain's steps use, kept on the card by their contents (a sequence's frames reuse one effect's);
        // the cache is trimmed after the frame, so none used here goes while it runs.
        struct Trim {
            Device* device;
            ~Trim() {
                while (device->tables_.size() > kTablesKept) device->tables_.pop_back();
            }
        } trim{this};

        QRhiCommandBuffer* cb = nullptr;
        if (rhi_->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess) return std::nullopt;
        QRhiResourceUpdateBatch* updates = rhi_->nextResourceUpdateBatch();
        // The steps' bindings, made for this run (they name its textures) and kept until the frame is done.
        std::vector<std::unique_ptr<QRhiShaderResourceBindings>> bindings;
        std::size_t step = 0;
        for (std::size_t i = 0; i < count; ++i) {
            const Chain::Data::Node& n = chain.nodes[i];
            if (n.kernel < 0) {
                if (!n.image.isNull()) {
                    updates->uploadTexture(textures[i], QRhiTextureUploadDescription({0, 0, QRhiTextureSubresourceUploadDescription(n.image)}));
                } else {
                    updates->uploadTexture(textures[i], upload(*n.picture));
                }
                continue;
            }
            struct {
                qint32 size[4];
                float params[1020];
            } block{};
            block.size[0] = n.size.width();
            block.size[1] = n.size.height();
            std::copy(n.params.begin(), n.params.end(), block.params);
            static_assert(sizeof(block) == kParamsBytes);
            updates->updateDynamicBuffer(uniforms_[step].get(), 0, kParamsBytes, &block);
            QRhiTexture* table = dummy_.get();
            if (!n.table.empty()) {
                table = tableFor(n, updates);
                if (!table) {
                    rhi_->endOffscreenFrame();
                    return std::nullopt;
                }
            }
            auto texture = [&](Chain::Image image) { return image >= 0 ? textures[static_cast<std::size_t>(image)] : dummy_.get(); };
            std::unique_ptr<QRhiShaderResourceBindings> b(rhi_->newShaderResourceBindings());
            b->setBindings({
                QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::ComputeStage, uniforms_[step].get()),
                QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::ComputeStage, texture(n.a), sampler_.get()),
                QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::ComputeStage, texture(n.b), sampler_.get()),
                QRhiShaderResourceBinding::sampledTexture(3, QRhiShaderResourceBinding::ComputeStage, table, sampler_.get()),
                QRhiShaderResourceBinding::imageStore(4, QRhiShaderResourceBinding::ComputeStage, textures[i], 0),
            });
            if (!b->create()) {
                rhi_->endOffscreenFrame();
                return std::nullopt;
            }
            bindings.push_back(std::move(b));
            ++step;
        }
        // One compute pass a step, so each sees the one before it written (the backends put the barriers between
        // passes); the uploads before the first, the read-back after the last.
        QRhiReadbackResult read;
        step = 0;
        for (std::size_t i = 0; i < count; ++i) {
            const Chain::Data::Node& n = chain.nodes[i];
            if (n.kernel < 0) continue;
            cb->beginComputePass(step == 0 ? updates : nullptr);
            cb->setComputePipeline(pipelines_[static_cast<std::size_t>(n.kernel)].get());
            cb->setShaderResources(bindings[step].get());
            cb->dispatch((n.size.width() + 15) / 16, (n.size.height() + 15) / 16, 1);
            QRhiResourceUpdateBatch* out = nullptr;
            if (step + 1 == steps) {
                out = rhi_->nextResourceUpdateBatch();
                out->readBackTexture(QRhiReadbackDescription(textures[static_cast<std::size_t>(result)]), &read);
            }
            cb->endComputePass(out);
            ++step;
        }
        if (rhi_->endOffscreenFrame() != QRhi::FrameOpSuccess) return std::nullopt;
        const Chain::Data::Node& last = chain.nodes[static_cast<std::size_t>(result)];
        const qsizetype bytes = static_cast<qsizetype>(last.size.width()) * last.size.height() * 4 *
                                (last.packed ? qsizetype(1) : qsizetype(sizeof(float)));
        if (read.data.size() < bytes) return std::nullopt;
        return std::move(read.data);
    }

private:
    static constexpr quint32 kParamsBytes = 4096; // common.glsl's block: an ivec4 and 255 vec4s
    static constexpr std::size_t kPoolLimit = 24;  // textures kept between chains
    static constexpr std::size_t kTablesKept = 16; // tables kept by their contents

    static QRhiTextureUploadDescription upload(const Picture& p) {
        const qsizetype bytes = static_cast<qsizetype>(p.data().size()) * qsizetype(sizeof(float));
        // No copy: the picture outlives the frame, which uploads before endOffscreenFrame() returns.
        const QByteArray raw = QByteArray::fromRawData(reinterpret_cast<const char*>(p.data().data()), bytes);
        return QRhiTextureUploadDescription({0, 0, QRhiTextureSubresourceUploadDescription(raw)});
    }

    // A texture of `size` and `format` from the pool (the latest given back first, so a sequence's frames reuse theirs),
    // or a new one. `written` for a step's result, which the kernel stores to; an input is only uploaded and read.
    QRhiTexture* take(QSize size, QRhiTexture::Format format, bool written) {
        const QRhiTexture::Flags flags = written ? QRhiTexture::UsedWithLoadStore : QRhiTexture::Flags();
        for (auto it = pool_.begin(); it != pool_.end(); ++it) {
            if ((*it)->pixelSize() == size && (*it)->format() == format && (*it)->flags() == flags) {
                QRhiTexture* t = it->release();
                pool_.erase(it);
                return t;
            }
        }
        std::unique_ptr<QRhiTexture> t(rhi_->newTexture(format, size, 1, flags));
        return t->create() ? t.release() : nullptr;
    }

    // A step's table on the card: the one kept with the same contents, or a new one uploaded with `updates` and kept,
    // the latest used first. Nothing when it cannot be made.
    QRhiTexture* tableFor(const Chain::Data::Node& n, QRhiResourceUpdateBatch* updates) {
        const std::string_view bytes(reinterpret_cast<const char*>(n.table.data()), n.table.size() * sizeof(float));
        const std::size_t hash = std::hash<std::string_view>{}(bytes);
        for (auto it = tables_.begin(); it != tables_.end(); ++it) {
            if (it->hash == hash && it->texture->pixelSize() == n.tableSize) {
                tables_.splice(tables_.begin(), tables_, it);
                return tables_.front().texture.get();
            }
        }
        std::unique_ptr<QRhiTexture> texture(rhi_->newTexture(QRhiTexture::RGBA32F, n.tableSize));
        if (!texture->create()) return nullptr;
        // Copied: the kept table outlives the chain that made it.
        const QByteArray raw(bytes.data(), static_cast<qsizetype>(bytes.size()));
        updates->uploadTexture(texture.get(), QRhiTextureUploadDescription({0, 0, QRhiTextureSubresourceUploadDescription(raw)}));
        tables_.push_front({hash, std::move(texture)});
        return tables_.front().texture.get();
    }

    void giveBack(QRhiTexture*& t) {
        if (!t) return;
        pool_.emplace_front(t);
        t = nullptr;
        while (pool_.size() > kPoolLimit) pool_.pop_back();
    }

    void make(bool preferSoftware) {
        status_.built = true;
        status_.started = true;
        status_.enabled = enabledFlag;
        if (disabledByEnvironment()) {
            status_.reason = QStringLiteral("turned off by LUMENIS_NO_GPU");
            return;
        }
        // Qt's graphics interfaces need its GUI application (a Vulkan instance crashes without one): a command-line run
        // or a test made with QCoreApplication composes on the processor.
        if (!qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
            status_.reason = QStringLiteral("no graphical application (a command-line run)");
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
        sampler_.reset(rhi_->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None,
                                        QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
        // Bound where a kernel has no picture or table, so that every kernel has the same layout of bindings.
        dummy_.reset(rhi_->newTexture(QRhiTexture::RGBA32F, QSize(1, 1)));
        std::unique_ptr<QRhiBuffer> uniforms(rhi_->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, kParamsBytes));
        std::unique_ptr<QRhiTexture> output(rhi_->newTexture(QRhiTexture::RGBA32F, QSize(1, 1), 1, QRhiTexture::UsedWithLoadStore));
        if (!sampler_->create() || !dummy_->create() || !uniforms->create() || !output->create()) {
            return fail(QStringLiteral("could not make its buffers"));
        }
        // The layout the pipelines are made with; each run's bindings are of the same layout.
        layout_.reset(rhi_->newShaderResourceBindings());
        layout_->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::ComputeStage, uniforms.get()),
            QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::ComputeStage, dummy_.get(), sampler_.get()),
            QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::ComputeStage, dummy_.get(), sampler_.get()),
            QRhiShaderResourceBinding::sampledTexture(3, QRhiShaderResourceBinding::ComputeStage, dummy_.get(), sampler_.get()),
            QRhiShaderResourceBinding::imageStore(4, QRhiShaderResourceBinding::ComputeStage, output.get(), 0),
        });
        if (!layout_->create()) return fail(QStringLiteral("could not make its bindings"));
        uniforms_.push_back(std::move(uniforms));
        layoutOutput_ = std::move(output);
        for (std::size_t k = 0; k < std::size(kShaderFiles); ++k) {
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

    void release() {
        pool_.clear();
        tables_.clear();
        for (auto& p : pipelines_) p.reset();
        layout_.reset();
        layoutOutput_.reset();
        uniforms_.clear();
        dummy_.reset();
        sampler_.reset();
        rhi_.reset();
#if LUMENIS_GPU_VULKAN
        vulkan_.reset();
#endif
    }

    void fail(const QString& why) {
        status_.reason = why;
        status_.available = false;
        release();
    }

    // The blends against the processor's (compositor.cpp) on a small picture of varied values, as one chain.
    bool selfTest() {
        Picture a = Picture::uninitialized(37, 23);
        Picture b = Picture::uninitialized(37, 23);
        for (std::size_t i = 0; i < a.data().size(); ++i) {
            a.data()[i] = static_cast<float>((i * 37) % 101) / 100.0f;
            b.data()[i] = static_cast<float>((i * 53) % 97) / 96.0f;
        }
        Chain chain;
        const Chain::Image x = chain.input(a), y = chain.input(b);
        const Chain::Image result = chain.over(chain.mix(x, y, 0.3), y);
        const std::optional<QByteArray> got = run(chain.data(), result);
        const Picture want = media::over(media::mix(a, b, 0.3), b);
        if (!got || static_cast<std::size_t>(got->size()) < want.data().size() * sizeof(float)) return false;
        const auto* values = reinterpret_cast<const float*>(got->constData());
        for (std::size_t i = 0; i < want.data().size(); ++i) {
            if (std::abs(values[i] - want.data()[i]) > 1e-5f) return false;
        }
        return true;
    }

    Status status_;
#if LUMENIS_GPU_VULKAN
    std::unique_ptr<QVulkanInstance> vulkan_; // declared first, so it goes after the device made on it
#endif
    std::unique_ptr<QRhi> rhi_;
    std::unique_ptr<QRhiSampler> sampler_;
    std::unique_ptr<QRhiTexture> dummy_;
    std::unique_ptr<QRhiTexture> layoutOutput_;
    std::unique_ptr<QRhiShaderResourceBindings> layout_;
    std::unique_ptr<QRhiComputePipeline> pipelines_[static_cast<int>(Kernel::Count)];
    std::vector<std::unique_ptr<QRhiBuffer>> uniforms_; // one a step: each step's parameters stand until the frame runs
    struct KeptTable {
        std::size_t hash = 0;
        std::unique_ptr<QRhiTexture> texture;
    };
    std::list<KeptTable> tables_;                       // by their contents, the latest used first
    std::list<std::unique_ptr<QRhiTexture>> pool_;      // results and inputs, the latest given back first
};

// The thread and the device on it. The device is made on first use, or again when the software choice changes.
struct Path {
    // Without shutdown() (it is called at exit and after tests), a device left at static destruction is not destroyed:
    // the graphics driver and Qt's platform may be gone by then.
    // A device that never made a graphics device (none there, or a command-line run) holds nothing of the driver's and
    // is deleted.
    ~Path() {
        if (device && device->holdsGraphics()) {
            (void)device.release();
        }
    }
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

std::optional<QByteArray> runChain(const Chain::Data& chain, Chain::Image result) {
    if (!usable()) return std::nullopt;
    Path& p = path();
    Thread* thread = nullptr;
    {
        std::lock_guard<std::mutex> lock(p.mutex);
        thread = p.thread.get();
    }
    if (!thread) return std::nullopt;
    return thread->run([&]() -> std::optional<QByteArray> {
        Device* device = path().device.get();
        if (!device || !device->status().available) return std::nullopt;
        return device->run(chain, result);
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

std::optional<Picture> Chain::run(Image result) {
    if (d_->failed || !d_->has(result)) return std::nullopt;
    const std::optional<QByteArray> read = runChain(*d_, result);
    if (!read) return std::nullopt;
    const QSize size = d_->nodes[static_cast<std::size_t>(result)].size;
    Picture picture = Picture::uninitialized(size.width(), size.height());
    std::memcpy(picture.data().data(), read->constData(), picture.data().size() * sizeof(float));
    ++chainCount;
    return picture;
}

std::optional<QImage> flowFrame(const QImage& a, const QImage& b, const FlowField& flow, double t) {
    const Use u = use();
    if (u == Use::Never || a.isNull() || a.size() != b.size() || !usable()) return std::nullopt;
    if (u == Use::Auto && status().software) return std::nullopt;
    Chain chain;
    return chain.runImage(chain.flowed(chain.input(a), chain.input(b), flow, t));
}

std::optional<QImage> Chain::runImage(Image result) {
    if (d_->failed || !d_->has(result)) return std::nullopt;
    const QSize size = d_->nodes[static_cast<std::size_t>(result)].size;
    const Image packed = d_->step(Kernel::Pack, result, -1, size, false);
    if (packed < 0) return std::nullopt;
    d_->last().packed = true;
    std::optional<QByteArray> read = runChain(*d_, packed);
    // The pack step taken off again: the chain stays as its caller built it (run() or runImage() again).
    d_->nodes.pop_back();
    if (!read) return std::nullopt;
    // The read-back's rows are the image's (tightly packed BGRA bytes: Format_RGB32 in memory on our little-endian
    // platforms), so the image keeps them without a copy.
    auto* kept = new QByteArray(std::move(*read));
    QImage image(reinterpret_cast<const uchar*>(kept->constData()), size.width(), size.height(), size.width() * 4,
                 QImage::Format_RGB32, [](void* bytes) { delete static_cast<QByteArray*>(bytes); }, kept);
    ++chainCount;
    return image;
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
std::optional<Picture> Chain::run(Image) {
    return std::nullopt;
}
std::optional<QImage> Chain::runImage(Image) {
    return std::nullopt;
}
std::optional<QImage> flowFrame(const QImage&, const QImage&, const FlowField&, double) {
    return std::nullopt;
}
void shutdown() {}

#endif // LUMENIS_HAVE_GPU

} // namespace lumenis::media::gpu
