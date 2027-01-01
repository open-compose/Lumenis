// The Video Input tool (lumenis/ui/video_input_tool.h; Editing Guide p.161-167, p.1225).
#include "lumenis/ui/video_input_tool.h"

#include "lumenis/media/scopes.h"
#include "lumenis/media/video_input.h"
#include "lumenis/ui/translation.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPixmap>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

#include <cmath>

namespace lumenis::ui {

namespace {
constexpr int kSteps = 10; // slider steps a unit: tenths of an IRE, a percent, a degree
}

VideoInputTool::VideoInputTool(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    auto* top = new QHBoxLayout;
    waveform_ = new QPushButton(tr("Waveform"));
    waveform_->setCheckable(true);
    waveform_->setToolTip(tr("Waveform Monitor"));
    vectorscope_ = new QPushButton(tr("Vectorscope"));
    vectorscope_->setCheckable(true);
    vectorscope_->setToolTip(tr("Vectorscope Monitor"));
    connect(waveform_, &QPushButton::toggled, this, [this](bool on) { showWaveform(on); });
    connect(vectorscope_, &QPushButton::toggled, this, [this](bool on) { showVectorscope(on); });
    top->addWidget(waveform_);
    top->addWidget(vectorscope_);
    top->addStretch();
    input_ = new QComboBox;
    input_->setToolTip(tr("Input"));
    connect(input_, &QComboBox::activated, this, [this] {
        levels_.input = input_->currentData().toString();
        rebuild();
        emit levelsChanged(levels_);
    });
    top->addWidget(input_);
    settings_ = new QPushButton(tr("Settings"));
    auto* menu = new QMenu(settings_);
    QAction* save = menu->addAction(tr("Save for Tape"));
    connect(save, &QAction::triggered, this, [this] {
        if (!tape_.isEmpty()) emit saveForTapeRequested(tape_);
    });
    connect(menu, &QMenu::aboutToShow, this, [this, save] {
        save->setEnabled(!tape_.isEmpty());
        save->setText(tape_.isEmpty() ? tr("Save for Tape") : tr("Save for Tape %1").arg(tape_));
    });
    settings_->setMenu(menu);
    top->addWidget(settings_);
    layout->addLayout(top);
    monitor_ = new QLabel;
    monitor_->setMinimumSize(256, 160);
    monitor_->setAlignment(Qt::AlignCenter);
    monitor_->setAccessibleName(tr("Waveform and Vectorscope monitor"));
    monitor_->setVisible(false);
    layout->addWidget(monitor_, 1);
    lineSlider_ = new QSlider(Qt::Horizontal);
    lineSlider_->setAccessibleName(tr("Line"));
    lineSlider_->setRange(0, 1079);
    lineSlider_->setValue(line_);
    lineSlider_->setVisible(false);
    connect(lineSlider_, &QSlider::valueChanged, this, [this](int v) { setLine(v); });
    layout->addWidget(lineSlider_);
    sliderBox_ = new QWidget;
    sliders_ = new QVBoxLayout(sliderBox_);
    sliders_->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(sliderBox_);
    auto* bottom = new QHBoxLayout;
    bars100_ = new QPushButton(tr("100% Bars"));
    bars100_->setCheckable(true);
    connect(bars100_, &QPushButton::toggled, this, [this](bool on) {
        levels_.bars100 = on;
        emit levelsChanged(levels_);
    });
    bottom->addWidget(bars100_);
    signalLock_ = new QComboBox;
    signalLock_->setToolTip(tr("SignalLock"));
    signalLock_->addItem(tr("Professional"));
    signalLock_->addItem(tr("Consumer"));
    connect(signalLock_, &QComboBox::activated, this, [this](int i) {
        levels_.consumer = i == 1;
        emit levelsChanged(levels_);
    });
    bottom->addWidget(signalLock_);
    bottom->addStretch();
    layout->addLayout(bottom);
    setFormat(false, false);
}

void VideoInputTool::setFormat(bool hd, bool pal) {
    pal_ = pal;
    input_->clear();
    for (const QString& name : model::videoInputs(hd)) input_->addItem(translatedResource("VideoInput", name), name);
    // "The source format you select in the Video Input tool remains the default for that project" (p.166).
    if (input_->findData(levels_.input) < 0) levels_.input = input_->itemData(0).toString();
    input_->setCurrentIndex(input_->findData(levels_.input));
    rebuild();
}

void VideoInputTool::setLevels(const model::VideoInputLevels& levels) {
    levels_ = levels;
    if (input_->findData(levels_.input) < 0) levels_.input = input_->itemData(0).toString();
    input_->setCurrentIndex(input_->findData(levels_.input));
    bars100_->setChecked(levels_.bars100);
    signalLock_->setCurrentIndex(levels_.consumer ? 1 : 0);
    rebuild();
}

void VideoInputTool::setTape(const QString& name) { tape_ = name; }

void VideoInputTool::rebuild() {
    qDeleteAll(sliderBox_->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly));
    sliderOf_.clear();
    presetOf_.clear();
    const QList<model::VideoInputSlider> list = model::videoInputSliders(levels_.input, pal_);
    if (list.isEmpty()) {
        // "If you are capturing SDI or HD-SDI ... you cannot adjust levels" (p.161).
        auto* note = new QLabel(tr("The levels of a digital input cannot be adjusted here: adjust them at the deck."));
        note->setWordWrap(true);
        sliders_->addWidget(note);
    }
    for (const model::VideoInputSlider& s : list) {
        auto* row = new QWidget;
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        auto* preset = new QPushButton(QStringLiteral("\u25B6"));
        preset->setCheckable(true);
        preset->setFixedWidth(28);
        preset->setToolTip(tr("Factory preset for %1").arg(translatedResource("VideoInput", s.label)));
        auto* label = new QLabel(translatedResource("VideoInput", s.label));
        label->setMinimumWidth(60);
        auto* slider = new QSlider(Qt::Horizontal);
        slider->setAccessibleName(translatedResource("VideoInput", s.label));
        slider->setRange(static_cast<int>(s.minimum * kSteps), static_cast<int>(s.maximum * kSteps));
        auto* value = new QLabel;
        value->setMinimumWidth(48);
        h->addWidget(preset);
        h->addWidget(label);
        h->addWidget(slider, 1);
        h->addWidget(value);
        sliders_->addWidget(row);
        sliderOf_.insert(s.key, slider);
        presetOf_.insert(s.key, preset);
        const QString key = s.key;
        auto show = [this, key, slider, preset, value] {
            const QSignalBlocker b1(slider);
            const QSignalBlocker b2(preset);
            const double v = levels_.value(key);
            slider->setValue(static_cast<int>(std::lround(v * kSteps)));
            preset->setChecked(levels_.isFactory(key));
            // Lit (green) at the factory preset, a black arrow otherwise (p.162).
            preset->setStyleSheet(levels_.isFactory(key) ? QStringLiteral("color: #20c020;") : QStringLiteral("color: black;"));
            value->setText(QString::number(v, 'f', 1));
        };
        show();
        connect(slider, &QSlider::valueChanged, this, [this, key, show](int v) {
            setValue(key, static_cast<double>(v) / kSteps);
            show();
        });
        connect(preset, &QPushButton::clicked, this, [this, key, show] {
            togglePreset(key);
            show();
        });
    }
    refreshMonitor();
}

void VideoInputTool::setValue(const QString& key, double value) {
    levels_.values.insert(key, value);
    manual_.insert(key, value);
    refreshMonitor();
    emit levelsChanged(levels_);
}

void VideoInputTool::togglePreset(const QString& key) {
    if (levels_.isFactory(key)) {
        // "When you click a lit preset button, the arrow changes to black, and the slider returns to the last manual
        // setting."
        if (manual_.contains(key)) levels_.values.insert(key, manual_.value(key));
        else return;
    } else {
        levels_.values.remove(key);
    }
    refreshMonitor();
    emit levelsChanged(levels_);
    if (sliderOf_.contains(key)) {
        const QSignalBlocker b(sliderOf_.value(key));
        sliderOf_.value(key)->setValue(static_cast<int>(std::lround(levels_.value(key) * kSteps)));
    }
}

void VideoInputTool::setFrame(const QImage& frame) {
    frame_ = frame;
    if (!frame.isNull()) lineSlider_->setRange(0, frame.height() - 1);
    refreshMonitor();
}

bool VideoInputTool::waveformShown() const { return waveform_->isChecked(); }
bool VideoInputTool::vectorscopeShown() const { return vectorscope_->isChecked(); }

void VideoInputTool::showWaveform(bool on) {
    const QSignalBlocker b(waveform_);
    waveform_->setChecked(on);
    if (on) {
        const QSignalBlocker b2(vectorscope_);
        vectorscope_->setChecked(false);
    }
    refreshMonitor();
}

void VideoInputTool::showVectorscope(bool on) {
    const QSignalBlocker b(vectorscope_);
    vectorscope_->setChecked(on);
    if (on) {
        const QSignalBlocker b2(waveform_);
        waveform_->setChecked(false);
    }
    refreshMonitor();
}

void VideoInputTool::setLine(int line) {
    line_ = line;
    const QSignalBlocker b(lineSlider_);
    lineSlider_->setValue(line);
    refreshMonitor();
}

// The monitors show the picture as the levels make it: the Waveform of the chosen line ("Adjust the Line slider ... to
// display the appropriate line of the test pattern", p.164), the Vectorscope of the whole picture.
QImage VideoInputTool::monitorImage() const {
    if (frame_.isNull() || (!waveform_->isChecked() && !vectorscope_->isChecked())) return {};
    const QImage adjusted = media::applyVideoInput(frame_, levels_);
    if (vectorscope_->isChecked()) return media::scopeImage(adjusted, media::Scope::Vectorscope, QSize(256, 256), pal_);
    const int row = std::clamp(line_, 0, adjusted.height() - 1);
    const QImage oneLine = adjusted.copy(0, row, adjusted.width(), 1).scaled(adjusted.width(), 16);
    return media::scopeImage(oneLine, media::Scope::YWaveform, QSize(320, 200), pal_);
}

void VideoInputTool::refreshMonitor() {
    const bool open = waveform_->isChecked() || vectorscope_->isChecked();
    monitor_->setVisible(open);
    lineSlider_->setVisible(waveform_->isChecked());
    const QImage image = monitorImage();
    if (image.isNull()) monitor_->clear();
    else monitor_->setPixmap(QPixmap::fromImage(image));
}

} // namespace lumenis::ui
