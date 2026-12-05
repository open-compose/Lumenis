// The GPU path's device and operations (lumenis/media/gpu.h, docs/spec/gpu.md) against the processor's blends
// (compositor.h). Without a device (no GPU path in this build, no driver, Qt's offscreen platform on Linux) the tests
// that need one skip, unless LUMENIS_REQUIRE_GPU_DEVICE=1 (CI's Linux and Windows jobs, on software renderers) makes
// that a failure.

#include "lumenis/media/compositor.h"
#include "lumenis/media/gpu.h"

#include <QGuiApplication>
#include <QTest>

#include <cmath>

using namespace lumenis;
using namespace lumenis::media;

namespace {

// width x height pixels of varied values, premultiplied (each colour at most the alpha).
Picture pattern(int width, int height, int seed) {
    Picture p = Picture::uninitialized(width, height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float* px = p.pixel(x, y);
            const float alpha = static_cast<float>((x * 7 + y * 13 + seed * 31) % 101) / 100.0f;
            for (int c = 0; c < 3; ++c) px[c] = alpha * static_cast<float>((x * (c + 3) + y * 5 + seed) % 97) / 96.0f;
            px[3] = alpha;
        }
    }
    return p;
}

// The largest difference between two pictures of one size.
float largestDifference(const Picture& a, const Picture& b) {
    float most = 0.0f;
    for (std::size_t i = 0; i < a.data().size(); ++i) most = std::max(most, std::abs(a.data()[i] - b.data()[i]));
    return most;
}

bool deviceRequired() {
    return qEnvironmentVariableIntValue("LUMENIS_REQUIRE_GPU_DEVICE") != 0;
}

} // namespace

class TestGpu : public QObject {
    Q_OBJECT

private slots:
    void cleanupTestCase() { gpu::shutdown(); }

    // The device is made with its self-test; it says what it is, or why there is none.
    void deviceStatus() {
        const gpu::Status s = gpu::status();
        QVERIFY(s.started || !s.built);
        qInfo().noquote() << "GPU:" << (s.available ? QStringLiteral("%1, %2%3").arg(s.backend, s.device, s.software ? QStringLiteral(" (software)") : QString())
                                                    : QStringLiteral("none: %1").arg(s.reason));
        if (s.available) {
            QVERIFY(!s.backend.isEmpty());
            QVERIFY(s.reason.isEmpty());
        } else {
            QVERIFY(!s.reason.isEmpty());
            if (deviceRequired()) QFAIL(qPrintable(QStringLiteral("no GPU device: %1").arg(s.reason)));
        }
    }

    // mix() as the processor's, at sizes that do not fill the shaders' 16 x 16 groups and at HD.
    void mixMatchesTheProcessor_data() {
        QTest::addColumn<int>("width");
        QTest::addColumn<int>("height");
        QTest::addColumn<double>("t");
        QTest::newRow("tiny") << 1 << 1 << 0.5;
        QTest::newRow("odd") << 37 << 19 << 0.25;
        QTest::newRow("hd") << 1920 << 1080 << 0.7;
        QTest::newRow("ends") << 64 << 64 << 1.0;
    }
    void mixMatchesTheProcessor() {
        QFETCH(int, width);
        QFETCH(int, height);
        QFETCH(double, t);
        if (!gpu::usable()) {
            if (deviceRequired()) QFAIL("no GPU device");
            QSKIP("no GPU device");
        }
        const Picture a = pattern(width, height, 1);
        const Picture b = pattern(width, height, 2);
        const auto got = gpu::mix(a, b, t);
        QVERIFY(got);
        QCOMPARE(got->width(), width);
        QCOMPARE(got->height(), height);
        QVERIFY(largestDifference(*got, media::mix(a, b, t)) < 1e-5f);
    }

    // over() as the processor's: premultiplied, the top's alpha keeping what is under it.
    void overMatchesTheProcessor() {
        if (!gpu::usable()) {
            if (deviceRequired()) QFAIL("no GPU device");
            QSKIP("no GPU device");
        }
        for (const QSize size : {QSize(33, 17), QSize(720, 486), QSize(33, 17)}) {
            const Picture top = pattern(size.width(), size.height(), 3);
            const Picture bottom = pattern(size.width(), size.height(), 4);
            const auto got = gpu::over(top, bottom);
            QVERIFY(got);
            QVERIFY(largestDifference(*got, media::over(top, bottom)) < 1e-5f);
        }
    }

    // Pictures of more sizes than the device keeps textures for, then the first size again.
    void manySizes() {
        if (!gpu::usable()) QSKIP("no GPU device");
        for (int n = 1; n <= 6; ++n) {
            const Picture a = pattern(10 * n, 7 * n, n);
            const Picture b = pattern(10 * n, 7 * n, n + 1);
            const auto got = gpu::mix(a, b, 0.5);
            QVERIFY(got);
            QVERIFY(largestDifference(*got, media::mix(a, b, 0.5)) < 1e-5f);
        }
    }

    // Pictures of different sizes are the processor's to blend (its result keeps the first picture's size).
    void differentSizesAreRefused() {
        if (!gpu::usable()) QSKIP("no GPU device");
        QVERIFY(!gpu::mix(pattern(8, 8, 1), pattern(9, 8, 1), 0.5));
    }

    // The Render setting's Disable GPU effects (p.1216) and LUMENIS_NO_GPU: nothing runs on the GPU.
    void disabling() {
        const Picture a = pattern(16, 16, 1);
        gpu::setEnabled(false);
        QVERIFY(!gpu::usable());
        QVERIFY(!gpu::mix(a, a, 0.5));
        QVERIFY(!gpu::status().enabled);
        gpu::setEnabled(true);
        qputenv("LUMENIS_NO_GPU", "1");
        QVERIFY(gpu::disabledByEnvironment());
        QVERIFY(!gpu::usable());
        qunsetenv("LUMENIS_NO_GPU");
        QCOMPARE(gpu::usable(), gpu::status().available);
    }

    // A software renderer asked for (Video Display's Software OpenGL, p.1224): the device is made again, and still
    // matches the processor.
    void preferSoftware() {
        if (!gpu::usable()) QSKIP("no GPU device");
        gpu::setPreferSoftware(true);
        const gpu::Status s = gpu::status();
        qInfo().noquote() << "GPU (software asked for):" << s.backend << s.device << s.reason;
        if (s.available) {
            const Picture a = pattern(40, 30, 5);
            const Picture b = pattern(40, 30, 6);
            const auto got = gpu::mix(a, b, 0.4);
            QVERIFY(got);
            QVERIFY(largestDifference(*got, media::mix(a, b, 0.4)) < 1e-5f);
        }
        gpu::setPreferSoftware(false);
        QVERIFY(gpu::status().started);
    }
};

QTEST_MAIN(TestGpu)
#include "tst_gpu.moc"
