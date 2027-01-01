#pragma once

#include <QSlider>

// The Effect Editor setting's Thumbwheels (Editing Guide p.1171): "When this option is selected, variable controls
// appear as thumbwheels" in place of the default sliders. The guide describes thumbwheels only in the Help, so the look
// and feel are ours: a horizontal wheel seen edge on, its ridges turning with the value; dragging sideways turns it by
// one step for every two pixels however long its range, so fine changes are easy; the arrow keys and Shift+arrow step
// as a slider's do, and so does the mouse wheel. A QSlider underneath, so the editor uses it as it uses its sliders: valueChanged while turning,
// isSliderDown() between press and release, sliderReleased when the drag ends.
namespace lumenis::ui {

class ThumbWheel : public QSlider {
    Q_OBJECT

public:
    explicit ThumbWheel(QWidget* parent = nullptr);

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    int pressX_ = 0;
    int pressValue_ = 0;
};

} // namespace lumenis::ui
