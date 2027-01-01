// The NRCS tool (ROADMAP 16.7; docs/spec/nrcs.md; Editing Guide p.1002-1034): Tools > NRCS Tool. Its parts follow the
// guide's picture for an MOS server (p.1008): the Connect/Disconnect button with its activity light, the Story Name box,
// Mark IN/OUT, Build Sequence and Find Sequence, the Read Time display with the words-per-minute rate, and the Directory,
// Production and Story panels. MainWindow fills it from the MOS listener or a newsroom module and does what its buttons ask.
#pragma once

#include <QImage>
#include <QList>
#include <QString>
#include <QWidget>

#include <cstdint>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTextEdit;
class QTreeWidget;

namespace lumenis::ui {

class NrcsTool : public QWidget {
    Q_OBJECT
public:
    struct Item {
        QString name;
        QString objectId;
        QString mosId;
        std::int64_t durationFrames = 0;
    };
    struct Story {
        QString id;
        QString name;
        QString page;
        QStringList paragraphs;  // the text read, in order
        QList<int> itemAnchors;  // for each item, the paragraph it comes before
        QList<Item> items;
        std::int64_t durationFrames = 0; // the tape time (0: none)
        QString tapeId;
        int wordsPerMinute = 0;  // 0: the default, 180 (p.1016)
        bool ready = true;       // its text has come (gray in the list until then, p.1010)
    };
    struct Folder {
        QString id;
        QString name;            // a running order's slug, or a directory
        QString start;           // the running order's editorial start
        QList<Story> stories;
    };
    struct Display {
        bool startDate = false;  // Show running order start date/time (p.1212)
        bool pageNumber = false; // Show story page number
        bool mosId = false;      // Show MOS ID below MOS object cues
    };

    explicit NrcsTool(QWidget* parent = nullptr);

    void setConnected(bool connected);
    bool isConnected() const { return connected_; }
    void flashActivity();
    void setFolders(const QList<Folder>& folders);
    void setDisplay(const Display& display);
    // Opens a story (double-click or Enter in the Directory panel); false when there is none of that id.
    bool openStory(const QString& id);
    const Story* currentStory() const;
    // The story's text selected, as word counts: words before the selection and words in it. Select All when nothing is.
    void selectWords(int first, int count);
    std::pair<int, int> selectedWords() const;
    // Seconds to read `words` at the story's rate (p.1016: "the number of words in the story and the read rate in words per
    // minute (wpm) of the presenter").
    double readSeconds(int words) const;
    int wordsPerMinute() const;
    QString readTimeText() const;

    // HeadFrames (Edit > Enlarge/Reduce HeadFrames, p.1016): the size of the pictures in the Production panel.
    void setHeadFrameStep(int step);
    int headFrameStep() const { return headFrameStep_; }
    void setItemPicture(int item, const QImage& picture);

signals:
    void connectRequested(bool connect);
    void storyOpened(const QString& id);
    // Build Sequence; `newBin` with Shift (p.1018).
    void buildSequenceRequested(bool newBin);
    void findSequenceRequested();
    // Mark IN/OUT: the selection's place and length in seconds of read time (p.1019-1020).
    void markRequested(double inSeconds, double outSeconds);

private:
    void showStory();
    void updateReadTime();
    QSize headFrameSize() const;

    QList<Folder> folders_;
    Display display_;
    QString storyId_;
    bool connected_ = false;
    int headFrameStep_ = 1;
    QList<QImage> pictures_;
    QPushButton* connect_ = nullptr;
    QLabel* light_ = nullptr;
    QLineEdit* storyName_ = nullptr;
    QPushButton* mark_ = nullptr;
    QPushButton* build_ = nullptr;
    QPushButton* find_ = nullptr;
    QLabel* readTime_ = nullptr;
    QTreeWidget* directory_ = nullptr;
    QListWidget* production_ = nullptr;
    QTextEdit* story_ = nullptr;
};

} // namespace lumenis::ui
