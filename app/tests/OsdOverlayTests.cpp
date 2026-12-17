#include <QImage>
#include <QtTest>

#include "OsdOverlay.h"

class OsdOverlayTests : public QObject {
    Q_OBJECT

    static QImage render(bool paused, bool fastForward = false, bool rewinding = false)
    {
        OsdOverlay overlay;
        overlay.resize(400, 300);
        OsdOverlay::Options options;
        options.messages = MessageMode::None;
        options.showIndicators = true;
        options.size = 24;
        overlay.setOptions(options);
        overlay.setIndicators(paused, fastForward, rewinding);
        QImage image(overlay.size(), QImage::Format_ARGB32);
        image.fill(Qt::transparent);
        overlay.render(&image);
        return image;
    }

private slots:
    // Regression test for the Xfusion vector pause icon: two bars at fixed positions, not a font glyph.
    void pauseIsTwoVectorBars()
    {
        const QImage image = render(true);
        QCOMPARE(image.pixelColor(24, 30), QColor(Qt::white));
        QCOMPARE(image.pixelColor(32, 30), QColor(Qt::white));
        QVERIFY(image.pixelColor(28, 30).value() < 100);  // the gap is not white
        QVERIFY(image.pixelColor(20, 10).alpha() > 0);    // the common translucent box
    }

    void indicatorsUseTheirOwnShapes()
    {
        const QImage pause = render(true);
        const QImage forward = render(false, true);
        const QImage rewind = render(false, false, true);
        QVERIFY(pause != forward);
        QVERIFY(forward != rewind);
        QVERIFY(!forward.isNull());
        QVERIFY(!rewind.isNull());
    }
};

QTEST_MAIN(OsdOverlayTests)
#include "OsdOverlayTests.moc"
