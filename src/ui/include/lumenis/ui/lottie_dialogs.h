#pragma once

#include "lumenis/core/rational.h"
#include "lumenis/media/lottie.h"
#include "lumenis/model/lottie_effect.h"

#include <QDialog>
#include <QHash>
#include <QImage>
#include <QString>

#include <cstdint>
#include <functional>

class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QSpinBox;
class QStackedWidget;
class QTableWidget;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QSlider;
class QTimer;

namespace lumenis::ui {

// The Select Lottie Animation window (2026.12 FX Guide p.219; What's New 2026.12 p.19 and its picture; ROADMAP 15.8b;
// docs/spec/lottie.md): "Click Select Lottie File. The Select Lottie Animation window opens. Browse to the Lottie .json
// file that you want to use. Click Load." As pictured: Search ("Filter Lottie files"), Path and Browse, a thumbnail of
// each animation in the folder with its name and "6.00s · 180 fr · 30 fps", the chosen one's line at the bottom, Size,
// and Scrub, Play, Refresh, Load and Cancel.
//
// Ours where the picture says no more: the folder's .json files that read as Lottie are listed (others left out), each
// thumbnail its middle frame; Search keeps those whose name has the text; Size sets the thumbnails' size; with Scrub on,
// moving the pointer across a thumbnail shows its frames; Play plays the chosen one's thumbnail; Refresh reads the folder
// again; a double-click is Load.
class LottieBrowser : public QDialog {
    Q_OBJECT

public:
    explicit LottieBrowser(const QString& folder, QWidget* parent = nullptr);

    QString folder() const { return folder_; }
    // Lists `folder`'s animations (Browse and the Path box).
    void setFolder(const QString& folder);
    // Reads the folder again.
    void refresh();
    // The chosen animation's file (absolute), empty for none; choosing one by its file name.
    QString selectedFile() const;
    bool selectFile(const QString& fileName);
    // The file names listed, as the Search box leaves them.
    QStringList shownFiles() const;
    // A thumbnail's frame while scrubbing: `fraction` (0 to 1) across it.
    void scrub(const QString& fileName, double fraction);
    // The picture a listed animation's thumbnail shows now (tests).
    QImage thumbnail(const QString& fileName) const;

    QLineEdit* searchBox() const { return search_; }
    QLineEdit* pathBox() const { return path_; }
    QListWidget* list() const { return list_; }
    QLabel* statusLine() const { return status_; }
    QSlider* sizeSlider() const { return size_; }
    QPushButton* scrubButton() const { return scrubButton_; }
    QPushButton* playButton() const { return play_; }
    QPushButton* loadButton() const { return load_; }

    // "6.00s · 180 fr · 30 fps", as pictured.
    static QString describe(const media::LottieInfo& info);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Entry {
        QString path;
        QByteArray json;
        media::LottieInfo info;
    };
    void filter();
    void showChosen();
    void setThumbnail(QListWidgetItem* item, double frame);
    QListWidgetItem* itemOf(const QString& fileName) const;

    QString folder_;
    QHash<QString, Entry> entries_; // by file name
    QLineEdit* search_ = nullptr;
    QLineEdit* path_ = nullptr;
    QListWidget* list_ = nullptr;
    QLabel* status_ = nullptr;
    QSlider* size_ = nullptr;
    QPushButton* scrubButton_ = nullptr;
    QPushButton* play_ = nullptr;
    QPushButton* load_ = nullptr;
    QTimer* timer_ = nullptr;
    double playFrame_ = 0;
};

// What the Lottie Editor needs of the effect it edits: the animation, where its segment is (sequence timecode of its
// first frame, its length, the sequence's rate) and the Lottie Animation parameters it plays with.
struct LottieEditorContext {
    model::LottieAnimation animation;
    std::int64_t startTimecode = 0; // the segment's first frame as a timecode frame count (TC1)
    std::int64_t length = 1;        // the effect's length in sequence frames
    Rational rate;                  // the sequence's
    bool dropFrame = false;
    double startFrame = 0;
    double speed = 100; // Playback Speed (%)
    int repeats = 1;    // Repeat Count
};

// The Lottie Editor (2026.12 FX Guide p.219-220; What's New 2026.12 p.20 and its picture; ROADMAP 15.8c;
// docs/spec/lottie.md): "Select Edit Lottie. The Lottie Editor opens. Modify the available text, font, and animation
// parameters. Preview the changes. Click Apply. The changes are applied to the Lottie animation in the sequence." As
// pictured: the Viewer; under it "TC1 ... Frame ... Lottie TC ... Lottie Frame" and "Lottie Duration ... Frame ... Effect
// Duration ... Frame", the transport (go to start, play, go to end, -10, -1, +1, +10), Speed with its slider and
// percentage, Fill, Loop, and a position bar with dots; Text Layers with Select All ("No text layers to edit" when there
// are none), Search fonts with the fonts and their styles, Size; Reset, Save As..., Cancel and Apply.
//
// Ours where the picture says no more: each text layer is a row with its name and its text, edited in place; the font
// and Size apply to the layers selected (Select All selects them all), and show the first one's; Speed is the effect's
// Playback Speed (%) and Loop the times it plays again (Repeat Count less one), both kept by Apply; Fill fills the Viewer
// with the frame (cropping) rather than fitting it; the dots are the frames where the animation has keyframes, the bar
// spanning the animation's frames; Reset goes back to the animation as the editor opened; Save As... writes the changed
// animation to a .json file for other projects, which the effect then names.
class LottieEditor : public QDialog {
    Q_OBJECT

public:
    explicit LottieEditor(const LottieEditorContext& context, QWidget* parent = nullptr);

    // The changed animation (its JSON with the text edits, and its file after Save As...), Speed and Repeat Count.
    model::LottieAnimation animation() const { return animation_; }
    double speed() const;
    int repeats() const;

    // The position in the effect (0 to length - 1), as the transport moves it.
    std::int64_t position() const { return position_; }
    void setPosition(std::int64_t position);
    // The animation's frame shown at the position.
    double lottieFrame() const;
    // The frame shown in the Viewer (tests).
    QImage shownImage() const { return shown_; }
    QString positionText() const;
    QString durationText() const;

    // The text layers' rows; changing a layer's text, font or size; selecting rows.
    QTableWidget* textLayers() const { return layers_; }
    QList<media::LottieTextLayer> layers() const { return textLayers_; }
    void setLayerText(int row, const QString& text);
    void setLayerFont(const QString& postscriptName); // the selected layers
    void setLayerSize(double size);                   // the selected layers
    void selectAll();
    QLabel* noLayersLabel() const { return noLayers_; }

    QLineEdit* fontSearch() const { return fontSearch_; }
    QListWidget* families() const { return families_; }
    QListWidget* styles() const { return styles_; }
    QSlider* sizeSlider() const { return size_; }
    QDoubleSpinBox* speedBox() const { return speedBox_; }
    QSpinBox* loopBox() const { return loop_; }
    QPushButton* fillButton() const { return fill_; }
    QPushButton* playButton() const { return play_; }

    // Back to the animation as the editor opened.
    void reset();
    // Writes the changed animation to `path` (Save As... asks for it through the hook, else a file dialog); false with a
    // message when it cannot be written.
    bool saveAs(const QString& path);
    void setSaveAsHook(std::function<QString()> hook) { saveAsHook_ = std::move(hook); }

    // The bar with dots (tests): the animation's keyframe times.
    QList<double> keyframeDots() const { return keyframes_; }

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void load(const LottieEditorContext& context);
    void fillLayers();
    void fillFamilies();
    void fillStyles(const QString& family);
    void layerSelectionChanged();
    void rebuildJson();
    void updatePicture();
    void updateLabels();
    QString timecode(std::int64_t frames, const Rational& rate, bool dropFrame) const;

    LottieEditorContext context_;
    model::LottieAnimation original_;
    model::LottieAnimation animation_;
    media::LottieInfo info_;
    QList<media::LottieTextLayer> textLayers_;
    QList<media::LottieFont> fonts_;
    QList<double> keyframes_;
    std::int64_t position_ = 0;
    bool syncing_ = false;
    QImage shown_;
    QLabel* viewer_ = nullptr;
    QLabel* positionLabel_ = nullptr;
    QLabel* durationLabel_ = nullptr;
    QWidget* bar_ = nullptr;
    QStackedWidget* layerStack_ = nullptr;
    QTableWidget* layers_ = nullptr;
    QLabel* noLayers_ = nullptr;
    QLineEdit* fontSearch_ = nullptr;
    QListWidget* families_ = nullptr;
    QListWidget* styles_ = nullptr;
    QSlider* size_ = nullptr;
    QSlider* speedSlider_ = nullptr;
    QDoubleSpinBox* speedBox_ = nullptr;
    QSpinBox* loop_ = nullptr;
    QPushButton* fill_ = nullptr;
    QPushButton* play_ = nullptr;
    QTimer* timer_ = nullptr;
    std::function<QString()> saveAsHook_;
};

} // namespace lumenis::ui
