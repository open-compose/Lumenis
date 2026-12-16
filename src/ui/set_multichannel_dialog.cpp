// The Set Multichannel Audio dialog of 2026.12 (set_multichannel_dialog.h): the layout of channel groups over the
// selected clips' channels, kept in groups_ and changed through lumenis/model/multichannel.h's layout helpers; the table
// is made again from it after each change.
#include "lumenis/ui/set_multichannel_dialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace lumenis::ui {

namespace {

bool takesFormats(const model::BinItem& item) {
    return (item.kind == model::BinItemKind::MasterClip || item.kind == model::BinItemKind::AudioClip ||
            item.kind == model::BinItemKind::Subclip) &&
           model::audioChannelsOf(item) > 0;
}

// The Format menu's text for a group: "Adaptive - 8" as pictured (What's New p.6), else the format's name.
QString formatText(model::AudioFormat format, int count) {
    if (format == model::AudioFormat::Adaptive) return SetMultichannelDialog::tr("Adaptive - %1").arg(count);
    return model::formatName(format);
}

} // namespace

SetMultichannelDialog::SetMultichannelDialog(const QList<model::BinItem>& clips, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("setMultichannel"));
    setWindowTitle(tr("Set Multichannel Audio"));
    QList<model::BinItem> usable;
    for (const model::BinItem& c : clips) {
        if (takesFormats(c)) usable << c;
    }
    for (const model::BinItem& c : usable) channels_ = std::max(channels_, model::audioChannelsOf(c));
    groups_ = model::channelLayout(usable.isEmpty() ? QList<model::ChannelGroup>{} : model::trackFormatsOf(usable.first()), channels_);

    // The top row: "1 Clip" and the clip's name, and Show all channels (What's New p.6).
    clipsLabel_ = new QLabel(tr("%n Clip(s)", "", static_cast<int>(usable.size())), this);
    clipsLabel_->setObjectName(QStringLiteral("multichannelClips"));
    auto* name = new QLabel(usable.isEmpty() ? QString() : usable.first().name, this);
    showAll_ = new QPushButton(tr("Show all channels"), this);
    showAll_->setObjectName(QStringLiteral("showAllChannels"));
    showAll_->setCheckable(true);
    connect(showAll_, &QPushButton::toggled, this, [this] { rebuild(); });
    auto* top = new QHBoxLayout;
    top->addWidget(clipsLabel_);
    top->addWidget(name, 1);
    top->addWidget(showAll_);

    table_ = new QTableWidget(0, 4, this);
    table_->setObjectName(QStringLiteral("multichannelTable"));
    table_->setHorizontalHeaderLabels({tr("Track"), tr("Format"), tr("Channel"), tr("Actions")});
    table_->verticalHeader()->hide();
    table_->setSelectionMode(QAbstractItemView::NoSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);

    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    box->button(QDialogButtonBox::Ok)->setEnabled(channels_ > 0);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(table_, 1);
    if (channels_ == 0) layout->addWidget(new QLabel(tr("The selected clips have no audio tracks."), this));
    layout->addWidget(box);
    resize(520, 420);
    rebuild();
}

bool SetMultichannelDialog::showsAllChannels() const {
    return showAll_->isChecked();
}

void SetMultichannelDialog::setShowAllChannels(bool on) {
    showAll_->setChecked(on);
}

bool SetMultichannelDialog::setGroupFormat(int group, model::AudioFormat format, int count) {
    if (group < 0 || group >= groups_.size()) return false;
    const auto next = model::setGroupAt(groups_, channels_, groups_.at(group).first, format, count);
    if (!next) return false;
    groups_ = *next;
    rebuild();
    return true;
}

void SetMultichannelDialog::toggleChannel(int channel) {
    groups_ = model::toggleChannel(groups_, channels_, channel);
    rebuild();
}

QComboBox* SetMultichannelDialog::formatMenu(int group) const {
    return menus_.value(group);
}

QToolButton* SetMultichannelDialog::channelButton(int channel) const {
    return buttons_.value(channel);
}

void SetMultichannelDialog::rebuild() {
    // The old cell widgets go with their rows (a button being clicked is deleted later, by the table).
    menus_.clear();
    buttons_.clear();
    table_->setRowCount(0);
    for (int i = 0; i < groups_.size(); ++i) {
        const model::ChannelGroup g = groups_.at(i);
        const int shown = showsAllChannels() ? g.channels() : 1;
        for (int k = 0; k < shown; ++k) {
            const int channel = g.first + k;
            const int row = table_->rowCount();
            table_->insertRow(row);
            if (k == 0) {
                table_->setItem(row, 0, new QTableWidgetItem(QStringLiteral("A%1").arg(g.first)));
                // The formats that fit from the group's first channel (model::setGroupAt).
                auto* menu = new QComboBox(table_);
                menu->setAccessibleName(tr("Format of A%1").arg(g.first)); // screen readers (10.3)
                for (model::AudioFormat f : {model::AudioFormat::Mono, model::AudioFormat::Stereo, model::AudioFormat::Surround51,
                                             model::AudioFormat::Surround71}) {
                    if (model::setGroupAt(groups_, channels_, g.first, f)) menu->addItem(formatText(f, 0), QList<QVariant>{static_cast<int>(f), 0});
                }
                for (int n = 1; n <= model::kMaxAdaptiveChannels && g.first + n - 1 <= channels_; ++n) {
                    menu->addItem(formatText(model::AudioFormat::Adaptive, n), QList<QVariant>{static_cast<int>(model::AudioFormat::Adaptive), n});
                }
                menu->setCurrentText(formatText(g.format, g.count));
                connect(menu, &QComboBox::activated, this, [this, i, menu](int index) {
                    const QList<QVariant> v = menu->itemData(index).toList();
                    setGroupFormat(i, static_cast<model::AudioFormat>(v.value(0).toInt()), v.value(1).toInt());
                });
                table_->setCellWidget(row, 1, menu);
                menus_.insert(i, menu);
            }
            table_->setItem(row, 2, new QTableWidgetItem(tr("Ch%1").arg(channel)));
            // The power button: on while the channel is in its group (What's New p.6's picture).
            auto* action = new QToolButton(table_);
            action->setCheckable(true);
            action->setText(QStringLiteral("⏻"));
            action->setAccessibleName(tr("Channel %1 in the group").arg(channel)); // screen readers (10.3)
            const bool adaptive = g.format == model::AudioFormat::Adaptive;
            const bool joins = g.format == model::AudioFormat::Mono && i > 0 &&
                               groups_.at(i - 1).format == model::AudioFormat::Adaptive &&
                               groups_.at(i - 1).count < model::kMaxAdaptiveChannels;
            action->setChecked(adaptive);
            action->setEnabled(adaptive || joins);
            connect(action, &QToolButton::clicked, this, [this, channel] { toggleChannel(channel); });
            table_->setCellWidget(row, 3, action);
            buttons_.insert(channel, action);
        }
    }
}

QList<model::BinItem> SetMultichannelDialog::apply(const QList<model::BinItem>& clips, int* supported) const {
    QList<model::BinItem> out;
    int ok = 0;
    for (model::BinItem clip : clips) {
        if (!takesFormats(clip)) continue;
        const auto layout = model::layoutForClip(groups_, model::audioChannelsOf(clip));
        if (!layout || !model::setTrackFormats(clip, *layout)) continue;
        ++ok;
        out << clip;
    }
    if (supported) *supported = ok;
    return out;
}

} // namespace lumenis::ui
