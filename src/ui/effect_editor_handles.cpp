// The Effect Editor's direct manipulation (ROADMAP 6.7a4; FX Guide p.92-93, p.292-293; docs/spec/3d-effects.md,
// "Direct manipulation"): the 3D handle buttons and Outline/Path, the overlay it gives the Composer's Effect
// Preview monitor, and handle drags turned into the shown effect's values. The geometry is media's
// (effect_handles.h); this file keeps the Effect Editor's ways of storing values (keyframes, ranges, one undo
// step per drag). Also Pan and Scan's wire frame actions (6.7b1, p.235-236, p.564; docs/spec/pan-scan.md) and the
// FrameFlex effect's box and Layout button (8.5b3; Editing Guide p.533-534; docs/spec/frameflex.md).
#include "lumenis/ui/effect_editor.h"

#include "lumenis/media/ofx_host.h"
#include "lumenis/media/compositor.h"
#include "lumenis/media/frame_flex.h"
#include "lumenis/model/pan_scan.h"
#include "lumenis/ui/timeline.h"
#include "lumenis/ui/titler_tool.h"

#include <QFileInfo>
#include <QImageReader>
#include <QJsonObject>
#include <QSignalBlocker>
#include <QToolButton>

#include <algorithm>
#include <cmath>

namespace lumenis::ui {

namespace {

QPointF fraction(const QPointF& p, const QSizeF& size) {
    return {p.x() / size.width(), p.y() / size.height()};
}

} // namespace

void EffectEditor::setHandleTool(media::HandleTool tool) {
    handleTool_ = tool;
    // One button at a time; the selected one again turns the handles off (p.292).
    for (auto it = handleButtons_.cbegin(); it != handleButtons_.cend(); ++it) {
        it.value()->setChecked(it.key() == static_cast<int>(tool) && tool != media::HandleTool::None);
    }
    syncPreview();
}

void EffectEditor::setOutlineShown(bool shown) {
    outlineShown_ = shown;
    if (outline_->isChecked() != shown) outline_->setChecked(shown);
    syncPreview();
}

QSizeF EffectEditor::previewSize() const {
    const Rational a = timeline_.composer().aspectRatio();
    const double ratio = a.num() > 0 && a.den() > 0 ? static_cast<double>(a.num()) / static_cast<double>(a.den()) : 16.0 / 9.0;
    return {1920.0, 1920.0 / ratio};
}

void EffectEditor::syncHandleButtons() {
    const bool threeD = current_ && media::is3DEffect(*current_);
    for (QToolButton* b : std::as_const(handleButtons_)) b->setVisible(threeD);
    if (!threeD && handleTool_ != media::HandleTool::None) {
        handleTool_ = media::HandleTool::None;
        for (QToolButton* b : std::as_const(handleButtons_)) b->setChecked(false);
    }
    // HQ follows the effect shown (FX Guide p.153).
    if (hq_) {
        const QSignalBlocker quiet(hq_);
        hq_->setEnabled(threeD);
        hq_->setChecked(threeD && model::highQuality(*current_));
    }
    // An OFX plug-in's overlay shows with Outline/Path too (p.162).
    outline_->setEnabled(current_ && (media::hasEffectOutline(*current_) || media::ofxHasOverlay(*current_) || model::isFramingEffect(*current_)));
}

void EffectEditor::fillOverlay(const model::Effect& effect, Composer::EffectPreview& preview) const {
    if (model::isFramingEffect(effect)) {
        fillFramingOverlay(effect, preview);
        return;
    }
    if (model::isTitlerEffect(effect)) {
        if (titler_) titler_->fillOverlay(preview);
        return;
    }
    if (media::isOfxEffect(effect)) {
        // "You access these overlays by clicking the Outline/Path button at the bottom of the Effect Editor" (p.162).
        if (outlineShown_) preview.pluginShapes = media::ofxOverlayDraw(effect, positionTime(), span_, overlayPixelScale());
        return;
    }
    fillTrackers(effect, preview);
    if (!media::hasEffectOutline(effect)) return;
    const QSizeF size = previewSize();
    const double t = positionTime();
    const bool threeD = media::is3DEffect(effect);
    // 2D effects always show their wire frame and handles (ours: p.92 lets them be displayed); 3D effects
    // those of the button selected; Outline/Path the outline and the path for both.
    const bool handles = !threeD || handleTool_ != media::HandleTool::None;
    if (handles || outlineShown_) {
        if (const auto o = media::effectOutline(effect, t, span_, size)) {
            for (const QPointF& c : o->corners) preview.outline << fraction(c, size);
        }
    }
    if (handles) {
        for (const media::EffectHandle& h : media::effectHandles(effect, handleTool_, t, span_, size)) {
            preview.handles << Composer::EffectPreview::Handle{
                h.id, fraction(h.at, size), h.from ? std::optional<QPointF>(fraction(*h.from, size)) : std::nullopt};
        }
    }
    for (const QPolygonF& guide : media::effectGuides(effect, t, span_, size)) {
        QList<QPointF> points;
        for (const QPointF& p : guide) points << fraction(p, size);
        preview.guides << points;
    }
    if (outlineShown_) {
        const media::EffectPath path = media::effectPath(effect, span_, size);
        for (const QPointF& p : path.line) preview.path << fraction(p, size);
        for (const QPointF& p : path.dots) preview.pathDots << fraction(p, size);
    }
}

void EffectEditor::putValue(model::Effect& effect, const QString& category, const QString& parameter, const QJsonValue& value) const {
    model::ParameterKeyframes keys = model::keyframesOf(effect, category, parameter);
    // The FrameFlex box: "Media Composer automatically creates a new keyframe on this frame" (p.533).
    if (keys.keys.isEmpty() && !model::isFramingEffect(effect)) {
        QJsonObject group = effect.parameters.value(category).toObject();
        group.insert(parameter, value);
        effect.parameters.insert(category, group);
        return;
    }
    // "make sure that the appropriate keyframe is selected, and then manipulate the wire frame and handles"
    // (p.92): the selected keyframes take the value; with none selected, a keyframe at the position does.
    const QString k = category + QLatin1Char('/') + parameter;
    bool any = false;
    for (const KeyframeId& id : selection_) {
        if (id.parameter != k || id.index >= keys.keys.size()) continue;
        keys.keys[id.index].value = value;
        any = true;
    }
    if (any) {
        model::setKeyframes(effect, category, parameter, keys);
    } else {
        model::setKeyframe(effect, category, parameter, positionTime(), span_, value);
    }
}

bool EffectEditor::dragHandle(const QString& id, const QPointF& from, const QPointF& to, bool finished, bool shift) {
    if (id.startsWith(QLatin1String("track:"))) return dragTrackerBox(id, from, to, finished);
    if (id.startsWith(QLatin1String("trackpoint:"))) return dragTrackPoint(id, from, to, finished, shift);
    if (current_ && model::isFramingEffect(*current_)) return dragFraming(id, from, to, finished);
    if (!shown_ || !current_ || !timeline_.isEffectMode() || !media::hasEffectOutline(*current_)) {
        handleStart_.reset();
        return false;
    }
    if (!handleStart_) handleStart_ = *current_;
    const model::Effect start = *handleStart_;
    if (finished) handleStart_.reset();
    const QSizeF size = previewSize();
    const QPointF a(from.x() * size.width(), from.y() * size.height());
    const QPointF b(to.x() * size.width(), to.y() * size.height());
    const QList<media::HandleValue> values = media::dragEffectHandle(start, handleTool_, id, a, b, positionTime(), span_, size, shift);
    model::Effect edited = start;
    for (const media::HandleValue& v : values) {
        // The slider's steps within its range, as the sliders give them.
        QJsonValue value = static_cast<int>(std::lround(v.value));
        if (const EffectParameter* info = parameterInfo(v.category + QLatin1Char('/') + v.name)) {
            value = info->fromSlider(info->sliderPosition(std::clamp(v.value, info->min, info->max)));
        }
        putValue(edited, v.category, v.name, value);
    }
    if (!values.isEmpty()) setActiveParameter(values.first().category + QLatin1Char('/') + values.first().name);
    if (!finished) {
        preview_ = edited;
        syncValues(edited);
        syncPreview();
        return edited.parameters != start.parameters;
    }
    preview_.reset();
    if (edited.parameters == start.parameters) {
        syncValues(start);
        syncPreview();
        return false;
    }
    const QJsonObject parameters = edited.parameters;
    return changeShown(tr("Modify Effect"), [&](model::Effect& e) { e.parameters = parameters; });
}

// ---------------------------------------------------------------- The FrameFlex effect (8.5b3)

namespace {

// The box `effect` gives `segment` at `offset` frames into it.
std::optional<model::FrameFlex> framingOf(const model::Segment& segment, const model::Effect& effect, double offset) {
    if (!segment.spatial) return std::nullopt;
    model::SpatialAdapter a = *segment.spatial;
    a.framing = effect;
    // Bypassed or not, the box is drawn to work on (ours).
    model::setFramingBypassed(a.framing, false);
    return model::framingAt(a, offset, segment.length);
}

} // namespace

std::optional<model::Segment> EffectEditor::framingSegment() const {
    if (!shown_ || shown_->target != model::EffectTarget::Spatial || !current_) return std::nullopt;
    auto segment = model::segmentFor(recordSequence(), model::SegmentRef{shown_->track, shown_->frame});
    if (!segment || !segment->spatial) return std::nullopt;
    if (preview_) segment->spatial->framing = *preview_;
    return segment;
}

QSize EffectEditor::framingSourceSize() const {
    const auto segment = framingSegment();
    QSize size = segment && framingSource_ ? framingSource_(*segment) : QSize();
    if (size.isEmpty()) size = previewSize().toSize();
    return size;
}

void EffectEditor::fillFramingOverlay(const model::Effect& effect, Composer::EffectPreview& preview) const {
    const auto segment = framingSegment();
    if (!segment) return;
    const auto box = framingOf(*segment, effect, span_.frameOf(positionTime()));
    if (!box) return;
    const QSizeF size = previewSize();
    const QSize source = framingSourceSize();
    for (const QPointF& c : media::framingOutline(source, *box, size.toSize(), size)) preview.outline << fraction(c, size);
    for (const media::FramingHandle& h : media::framingHandles(source, *box, size.toSize(), size)) {
        preview.handles << Composer::EffectPreview::Handle{h.id, fraction(h.at, size),
                                                           h.from ? std::optional<QPointF>(fraction(*h.from, size)) : std::nullopt};
    }
}

bool EffectEditor::dragFraming(const QString& id, const QPointF& from, const QPointF& to, bool finished) {
    const auto segment = framingSegment();
    if (!shown_ || !current_ || !segment || !timeline_.isEffectMode()) {
        handleStart_.reset();
        return false;
    }
    if (!handleStart_) handleStart_ = *current_;
    const model::Effect start = *handleStart_;
    if (finished) handleStart_.reset();
    const double t = positionTime();
    const auto box = framingOf(*segment, start, span_.frameOf(t));
    if (!box) return false;
    const QSizeF size = previewSize();
    const QPointF a(from.x() * size.width(), from.y() * size.height());
    const QPointF b(to.x() * size.width(), to.y() * size.height());
    const model::FrameFlex moved = media::dragFraming(framingSourceSize(), *box, id, a, b, size.toSize(), size);
    model::Effect edited = start;
    const QString group = QString::fromLatin1(model::kFramingParameters);
    const QList<std::pair<QString, std::pair<double, double>>> values{{QStringLiteral("X"), {box->x, moved.x}},
                                                                      {QStringLiteral("Y"), {box->y, moved.y}},
                                                                      {QStringLiteral("Size"), {box->size, moved.size}},
                                                                      {QStringLiteral("Z Rotation"), {box->rotation, moved.rotation}}};
    QString first;
    for (const auto& [name, change] : values) {
        if (std::abs(change.first - change.second) < 1e-9) continue;
        QJsonValue value = change.second;
        if (const EffectParameter* info = parameterInfo(group + QLatin1Char('/') + name)) {
            value = info->fromSlider(info->sliderPosition(std::clamp(change.second, info->min, info->max)));
        }
        putValue(edited, group, name, value);
        if (first.isEmpty()) first = name;
    }
    if (!first.isEmpty()) setActiveParameter(group + QLatin1Char('/') + first);
    if (!finished) {
        preview_ = edited;
        syncValues(edited);
        syncPreview();
        timeline_.composer().refreshDisplay();
        return edited.parameters != start.parameters;
    }
    preview_.reset();
    if (edited.parameters == start.parameters) {
        syncValues(start);
        syncPreview();
        timeline_.composer().refreshDisplay();
        return false;
    }
    const QJsonObject parameters = edited.parameters;
    return changeShown(tr("Modify Effect"), [&](model::Effect& e) { e.parameters = parameters; });
}

bool EffectEditor::setFramingBypassed(bool bypassed) {
    if (!shown_ || !current_ || !model::isFramingEffect(*current_)) return false;
    if (model::framingBypassed(*current_) == bypassed) {
        if (layout_) layout_->setChecked(!bypassed);
        return false;
    }
    const bool done = changeShown(bypassed ? tr("Bypass Framing") : tr("Enable Framing"),
                                  [&](model::Effect& e) { model::setFramingBypassed(e, bypassed); });
    if (layout_ && current_) layout_->setChecked(!model::framingBypassed(*current_));
    return done;
}

bool EffectEditor::resetFraming() {
    const auto segment = framingSegment();
    if (!segment || !segment->spatial->frameFlex || !current_) return false;
    model::Effect edited = *current_;
    if (!model::resetFramingAt(edited, *segment->spatial->frameFlex, positionTime(), segment->length)) return false;
    const QJsonObject parameters = edited.parameters;
    return changeShown(tr("Reset Framing"), [&](model::Effect& e) { e.parameters = parameters; });
}

// ---------------------------------------------------------------- Pan and Scan

namespace {

const QString kScaling = QStringLiteral("Scaling");
const QString kPosition = QStringLiteral("Position");

} // namespace

bool EffectEditor::establishOrigin() {
    if (!shown_ || !current_ || !model::isPanAndScanEffect(*current_)) return false;
    model::Effect edited = *current_;
    model::establishOrigin(edited, positionTime(), span_);
    if (edited.parameters == current_->parameters) return false;
    const QJsonObject parameters = edited.parameters;
    return changeShown(tr("Establish Origin"), [&](model::Effect& e) { e.parameters = parameters; });
}

bool EffectEditor::resetToOrigin() {
    if (!shown_ || !current_ || !model::isPanAndScanEffect(*current_)) return false;
    // "Reset to Origin is useful for quickly centering the wire frame after you move it" (p.235): the values go
    // where the controls would put them.
    const model::PanScanOrigin o = model::panScanOrigin(*current_);
    model::Effect edited = *current_;
    putValue(edited, kScaling, QStringLiteral("X"), o.scaleX);
    putValue(edited, kScaling, QStringLiteral("Y"), o.scaleY);
    putValue(edited, kPosition, QStringLiteral("X"), o.x);
    putValue(edited, kPosition, QStringLiteral("Y"), o.y);
    if (edited.parameters == current_->parameters) return false;
    const QJsonObject parameters = edited.parameters;
    return changeShown(tr("Reset to Origin"), [&](model::Effect& e) { e.parameters = parameters; });
}

bool EffectEditor::chooseTarget(const QString& target) {
    if (!shown_ || !current_ || !model::isPanAndScanEffect(*current_)) return false;
    // "Each Target aspect ratio has default position and scaling settings. You can return to these default
    // settings at any time by selecting the aspect ratio again" (p.235): the wire frame's values, keyframes and
    // origin go.
    model::Effect edited = *current_;
    QJsonObject ratios = edited.parameters.value(QLatin1String(model::kPanScanCategory)).toObject();
    ratios.insert(QStringLiteral("Target"), target);
    edited.parameters.insert(QLatin1String(model::kPanScanCategory), ratios);
    model::clearOrigin(edited);
    for (const QString& group : {kScaling, kPosition}) {
        edited.parameters.remove(group);
        for (const QString& name : {QStringLiteral("X"), QStringLiteral("Y")}) model::setKeyframes(edited, group, name, {});
    }
    if (edited.parameters == current_->parameters) {
        if (current_) syncValues(*current_); // the menu shows the stored Target again
        return false;
    }
    const QJsonObject parameters = edited.parameters;
    return changeShown(tr("Modify Effect"), [&](model::Effect& e) { e.parameters = parameters; });
}

bool EffectEditor::subdivideEffect() {
    if (!shown_ || !current_ || !model::isPanAndScanEffect(*current_) || level_ != 0) return false;
    const QString track = shown_->track;
    const std::int64_t frame = shown_->frame;
    return timeline_.changeRecordSequence(tr("Subdivide Effect"), [&](model::Sequence& s) {
        return model::subdivideEffect(s, track, frame, timeline_.patch().selectedRecordTracks(s));
    });
}

// ---------------------------------------------------------------- Avid Pan & Zoom

bool EffectEditor::importImage(const QString& path) {
    if (!shown_ || !current_ || !media::isPanAndZoom(*current_)) return false;
    // "If you select a file that Media Composer does not recognize as an image file, Media Composer takes no
    // action and no error message appears" (p.240).
    if (QImageReader(path).size().isEmpty()) return false;
    const QString absolute = QFileInfo(path).absoluteFilePath();
    model::Effect edited = *current_;
    QJsonObject group = edited.parameters.value(QStringLiteral("Avid Pan & Zoom Effect Parameters")).toObject();
    if (group.value(QStringLiteral("Image")).toString() == absolute) return false;
    group.insert(QStringLiteral("Image"), absolute);
    edited.parameters.insert(QStringLiteral("Avid Pan & Zoom Effect Parameters"), group);
    const QJsonObject parameters = edited.parameters;
    return changeShown(tr("Import Image"), [&](model::Effect& e) { e.parameters = parameters; });
}

} // namespace lumenis::ui

namespace lumenis::ui {

// ---------------------------------------------------------------- OFX plug-in overlays (6.11c2)

bool PluginOverlayInput::overlayPress(const QPointF& at, Qt::KeyboardModifiers, bool) {
    return editor_.pluginPen(media::OfxPen::Down, at);
}

void PluginOverlayInput::overlayMove(const QPointF& at, Qt::KeyboardModifiers) {
    editor_.pluginPen(media::OfxPen::Motion, at);
}

void PluginOverlayInput::overlayRelease(const QPointF& at, Qt::KeyboardModifiers) {
    editor_.pluginPen(media::OfxPen::Up, at);
}

PluginOverlayInput* EffectEditor::pluginOverlay() {
    if (!pluginOverlay_) pluginOverlay_ = std::make_unique<PluginOverlayInput>(*this);
    return pluginOverlay_.get();
}

double EffectEditor::overlayPixelScale() const {
    const MonitorPicture* picture = timeline_.composer().picture(MonitorId::Record);
    const int shown = picture ? picture->pictureRect().width() : 0;
    const QSize project = media::ofxProjectSize();
    return shown > 0 ? project.width() / static_cast<double>(shown) : 1.0;
}

bool EffectEditor::pluginPen(media::OfxPen pen, const QPointF& at) {
    const model::Effect* e = shownEffect();
    if (!shown_ || !e || !current_) return false;
    const media::OfxPluginInfo* plugin = media::ofxPluginOf(*e);
    if (!plugin) return false;
    const media::OfxPenResult result = media::ofxOverlayPen(*e, pen, at, positionTime(), span_, overlayPixelScale());
    if (pen == media::OfxPen::Down) pluginDragging_ = result.taken;
    if (pen == media::OfxPen::Up) pluginDragging_ = false;
    model::Effect edited = *e;
    const QString category = media::ofxParameterCategory(*plugin);
    for (auto it = result.values.constBegin(); it != result.values.constEnd(); ++it) putValue(edited, category, it.key(), it.value());
    if (pen != media::OfxPen::Up) {
        // Shown while the pointer is down, stored when it is released.
        if (!result.values.isEmpty()) {
            preview_ = edited;
            syncValues(edited);
            syncPreview();
        }
        return result.taken;
    }
    preview_.reset();
    if (edited.parameters == current_->parameters) {
        syncValues(*current_);
        syncPreview();
        return result.taken;
    }
    const QJsonObject parameters = edited.parameters;
    changeShown(tr("Modify Effect"), [&](model::Effect& stored) { stored.parameters = parameters; });
    return result.taken;
}

} // namespace lumenis::ui
