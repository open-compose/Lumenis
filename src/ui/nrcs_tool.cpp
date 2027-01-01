// The NRCS tool (lumenis/ui/nrcs_tool.h; Editing Guide p.1002-1034).
#include "lumenis/ui/nrcs_tool.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPixmap>
#include <QPushButton>
#include <QRegularExpression>
#include <QSplitter>
#include <QTextCursor>
#include <QTextEdit>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <cmath>

namespace lumenis::ui {

namespace {
constexpr int kDefaultWpm = 180; // "The default wpm rate is 180" (p.1016)
int wordCount(const QString& text) {
    static const QRegularExpression space(QStringLiteral("\\s+"));
    return static_cast<int>(text.split(space, Qt::SkipEmptyParts).size());
}
} // namespace

NrcsTool::NrcsTool(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    auto* top = new QHBoxLayout;
    connect_ = new QPushButton(tr("Connect"));
    connect(connect_, &QPushButton::clicked, this, [this] { emit connectRequested(!connected_); });
    top->addWidget(connect_);
    light_ = new QLabel;
    light_->setFixedSize(10, 10);
    light_->setAccessibleName(tr("Activity light"));
    top->addWidget(light_);
    storyName_ = new QLineEdit;
    storyName_->setReadOnly(true);
    storyName_->setAccessibleName(tr("Story Name"));
    top->addWidget(storyName_, 1);
    mark_ = new QPushButton(tr("Mark IN/OUT"));
    connect(mark_, &QPushButton::clicked, this, [this] {
        const auto [before, count] = selectedWords();
        emit markRequested(readSeconds(before), readSeconds(before + count));
    });
    top->addWidget(mark_);
    build_ = new QPushButton(tr("Build Sequence"));
    connect(build_, &QPushButton::clicked, this,
            [this] { emit buildSequenceRequested(QApplication::keyboardModifiers() & Qt::ShiftModifier); });
    top->addWidget(build_);
    find_ = new QPushButton(tr("Find Sequence"));
    connect(find_, &QPushButton::clicked, this, &NrcsTool::findSequenceRequested);
    top->addWidget(find_);
    readTime_ = new QLabel;
    readTime_->setAccessibleName(tr("Read Time"));
    top->addWidget(readTime_);
    layout->addLayout(top);
    auto* split = new QSplitter(Qt::Horizontal);
    directory_ = new QTreeWidget;
    directory_->setHeaderLabels({tr("Name"), tr("Page")});
    directory_->setAccessibleName(tr("Directory panel"));
    connect(directory_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        const QString id = item->data(0, Qt::UserRole).toString();
        if (!id.isEmpty() && openStory(id)) emit storyOpened(id);
    });
    directory_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(directory_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        QTreeWidgetItem* item = directory_->itemAt(at);
        if (!item || item->data(0, Qt::UserRole).toString().isEmpty()) return;
        QMenu menu(this);
        menu.addAction(tr("Build Sequence from Story"), this, [this, item] {
            if (openStory(item->data(0, Qt::UserRole).toString())) emit buildSequenceRequested(false);
        });
        menu.exec(directory_->viewport()->mapToGlobal(at));
    });
    split->addWidget(directory_);
    production_ = new QListWidget;
    production_->setAccessibleName(tr("Production panel"));
    production_->setViewMode(QListView::ListMode);
    split->addWidget(production_);
    story_ = new QTextEdit;
    story_->setReadOnly(true);
    story_->setAccessibleName(tr("Story panel"));
    connect(story_, &QTextEdit::selectionChanged, this, &NrcsTool::updateReadTime);
    split->addWidget(story_);
    split->setStretchFactor(2, 2);
    layout->addWidget(split, 1);
    setConnected(false);
}

void NrcsTool::setConnected(bool connected) {
    connected_ = connected;
    connect_->setText(connected ? tr("Disconnect") : tr("Connect"));
    light_->setStyleSheet(QStringLiteral("background: #404040; border-radius: 5px;"));
    if (!connected) {
        folders_.clear();
        storyId_.clear();
        directory_->clear();
        showStory();
    }
}

// "A small green light flashes on the Disconnect button as the tool receives stories from the server" (p.1010).
void NrcsTool::flashActivity() {
    light_->setStyleSheet(QStringLiteral("background: #20c020; border-radius: 5px;"));
    QTimer::singleShot(300, light_, [this] { light_->setStyleSheet(QStringLiteral("background: #404040; border-radius: 5px;")); });
}

void NrcsTool::setFolders(const QList<Folder>& folders) {
    folders_ = folders;
    directory_->clear();
    for (const Folder& f : folders_) {
        // "Show running order start date/time" (p.1212).
        const QString name = display_.startDate && !f.start.isEmpty() ? QStringLiteral("%1 (%2)").arg(f.name, f.start) : f.name;
        auto* folder = new QTreeWidgetItem(directory_, {name});
        for (const Story& s : f.stories) {
            const QString shown = display_.pageNumber && !s.page.isEmpty() ? QStringLiteral("%1 %2").arg(s.page, s.name) : s.name;
            auto* item = new QTreeWidgetItem(folder, {shown, s.page});
            item->setData(0, Qt::UserRole, s.id);
            // "Directory stories first display gray in the list, then display black when they become available" (p.1010).
            if (!s.ready) item->setForeground(0, palette().color(QPalette::Disabled, QPalette::Text));
        }
        folder->setExpanded(true);
    }
    // The open story keeps showing its newest text.
    if (!storyId_.isEmpty() && !currentStory()) storyId_.clear();
    showStory();
}

void NrcsTool::setDisplay(const Display& display) {
    display_ = display;
    setFolders(folders_);
}

bool NrcsTool::openStory(const QString& id) {
    for (const Folder& f : folders_) {
        for (const Story& s : f.stories) {
            if (s.id == id) {
                storyId_ = id;
                pictures_.clear();
                showStory();
                return true;
            }
        }
    }
    return false;
}

const NrcsTool::Story* NrcsTool::currentStory() const {
    for (const Folder& f : folders_) {
        for (const Story& s : f.stories) {
            if (s.id == storyId_) return &s;
        }
    }
    return nullptr;
}

QSize NrcsTool::headFrameSize() const {
    static const QSize sizes[] = {QSize(48, 27), QSize(80, 45), QSize(128, 72)};
    return sizes[std::clamp(headFrameStep_, 0, 2)];
}

void NrcsTool::showStory() {
    const Story* s = currentStory();
    storyName_->setText(s ? s->name : QString());
    story_->setPlainText(s ? s->paragraphs.join(QStringLiteral("\n\n")) : QString());
    production_->clear();
    production_->setIconSize(headFrameSize());
    if (s) {
        for (qsizetype i = 0; i < s->items.size(); ++i) {
            const Item& item = s->items.at(i);
            QString text = item.name.isEmpty() ? item.objectId : item.name;
            if (display_.mosId && !item.mosId.isEmpty()) text += QLatin1Char('\n') + item.mosId;
            auto* row = new QListWidgetItem(text, production_);
            if (i < pictures_.size() && !pictures_.at(i).isNull()) {
                row->setIcon(QIcon(QPixmap::fromImage(pictures_.at(i).scaled(headFrameSize(), Qt::KeepAspectRatio))));
            }
        }
    }
    // "The Build Sequence button is active only when the Story panel displays a story" (p.1018).
    build_->setEnabled(s != nullptr);
    find_->setEnabled(s != nullptr);
    mark_->setEnabled(s != nullptr);
    updateReadTime();
}

void NrcsTool::selectWords(int first, int count) {
    QTextCursor c(story_->document());
    c.movePosition(QTextCursor::Start);
    int words = 0;
    const QString text = story_->toPlainText();
    qsizetype start = -1;
    qsizetype end = text.size();
    static const QRegularExpression word(QStringLiteral("\\S+"));
    auto it = word.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        if (words == first) start = m.capturedStart();
        if (words == first + count - 1) {
            end = m.capturedEnd();
            break;
        }
        ++words;
    }
    if (start < 0) return;
    c.setPosition(static_cast<int>(start));
    c.setPosition(static_cast<int>(end), QTextCursor::KeepAnchor);
    story_->setTextCursor(c);
    updateReadTime();
}

std::pair<int, int> NrcsTool::selectedWords() const {
    const QTextCursor c = story_->textCursor();
    const QString text = story_->toPlainText();
    if (!c.hasSelection()) return {0, wordCount(text)};
    return {wordCount(text.left(c.selectionStart())), wordCount(c.selectedText())};
}

int NrcsTool::wordsPerMinute() const {
    const Story* s = currentStory();
    return s && s->wordsPerMinute > 0 ? s->wordsPerMinute : kDefaultWpm;
}

double NrcsTool::readSeconds(int words) const { return 60.0 * words / wordsPerMinute(); }

QString NrcsTool::readTimeText() const { return readTime_->text(); }

void NrcsTool::updateReadTime() {
    const auto [before, count] = selectedWords();
    Q_UNUSED(before)
    const int seconds = static_cast<int>(std::lround(readSeconds(count)));
    readTime_->setText(currentStory() ? QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0')) : QString());
    // "If you have ToolTips enabled, the current wpm rate appears in the label for the Read Time display" (p.1017).
    readTime_->setToolTip(tr("Read rate: %1 wpm").arg(wordsPerMinute()));
}

void NrcsTool::setHeadFrameStep(int step) {
    headFrameStep_ = std::clamp(step, 0, 2);
    showStory();
}

void NrcsTool::setItemPicture(int item, const QImage& picture) {
    while (pictures_.size() <= item) pictures_ << QImage();
    pictures_[item] = picture;
    if (QListWidgetItem* row = production_->item(item)) row->setIcon(QIcon(QPixmap::fromImage(picture.scaled(headFrameSize(), Qt::KeepAspectRatio))));
}

} // namespace lumenis::ui
