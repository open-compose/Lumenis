#pragma once

#include "lumenis/model/bin.h"
#include "lumenis/model/multichannel.h"

#include <QDialog>
#include <QHash>
#include <QList>

class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;
class QToolButton;

namespace lumenis::ui {

// Clip > Audio > Set Multichannel (2026.12 guide p.674-675; What's New 2026.12 p.5-6; docs/spec/multichannel.md "Set
// Multichannel Audio"): "You can change the multichannel format of multiple master clips and subclips simultaneously,
// including converting them to Adaptive format." The window as pictured on What's New p.6: the number of clips and the
// first one's name, Show all channels, and a table of Track, Format, Channel and Actions.
//
// The table has a row for each group of channels in the layout (model::channelLayout over the clips' channels): its
// track (A1, ...), a Format menu (Mono, Stereo, 5.1, 7.1 and Adaptive - 1 to 16, those that fit from its first channel),
// and its first channel with an Actions button; Show all channels adds a row for each other channel of a group (ours:
// the picture shows them; the guide does not say what the button hides). The Actions button takes a channel out of an
// Adaptive group or a mono channel into the Adaptive group before it (model::toggleChannel). The layout starts as the
// first clip's Track Formats.
class SetMultichannelDialog : public QDialog {
    Q_OBJECT

public:
    explicit SetMultichannelDialog(const QList<model::BinItem>& clips, QWidget* parent = nullptr);

    // The layout over channels() channels, every channel in a group.
    const QList<model::ChannelGroup>& groups() const { return groups_; }
    int channels() const { return channels_; }
    // A group's format: `count` channels for Adaptive. False (nothing changed) when it does not fit there.
    bool setGroupFormat(int group, model::AudioFormat format, int count = 0);
    // A channel's (1 for A1) Actions button.
    void toggleChannel(int channel);
    bool showsAllChannels() const;
    void setShowAllChannels(bool on);

    // The clips with the layout (model::layoutForClip, model::setTrackFormats): master clips and subclips whose
    // channels it fits; `supported` says how many of `clips` could take it ("Only 2 of 5 selected clips support this
    // edit", What's New p.6). Sequences, group clips and clips without audio are not.
    QList<model::BinItem> apply(const QList<model::BinItem>& clips, int* supported) const;

    QTableWidget* table() const { return table_; }
    QPushButton* showAllButton() const { return showAll_; }
    // A group's Format menu and a channel's Actions button; null when not shown.
    QComboBox* formatMenu(int group) const;
    QToolButton* channelButton(int channel) const;
    QLabel* clipsLabel() const { return clipsLabel_; }

private:
    void rebuild();

    int channels_ = 0;
    QList<model::ChannelGroup> groups_;
    QTableWidget* table_ = nullptr;
    QPushButton* showAll_ = nullptr;
    QLabel* clipsLabel_ = nullptr;
    // The table's current Format menus (by group) and Actions buttons (by channel); rebuild() makes them again.
    QHash<int, QComboBox*> menus_;
    QHash<int, QToolButton*> buttons_;
};

} // namespace lumenis::ui
