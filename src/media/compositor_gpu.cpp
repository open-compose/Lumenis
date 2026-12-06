// G3, frames on the GPU (docs/spec/gpu.md "Frames on the GPU"; ROADMAP Phase 13): composeFrame() hands a frame here
// first. When every layer and effect at the frame has a GPU step (gpu.h's Chain), the frame is built as one chain: each
// decoded frame uploaded once as 8-bit, every layer and blend kept on the card, the rounding to the project's precision
// as its own step, and only the composed picture read back. Anything else (a nest, a title, a key, a 3D effect, a wipe,
// stamps ...) returns nothing and the processor composes the frame as before.
//
// The walk below mirrors composeFrame() in compositor.cpp branch for branch for what it takes; a change there to a
// branch this file takes is a change here too (tst_gpu composes the same sequences both ways). It runs twice: first
// without decoding anything, to see whether the frame can and should go to the card, then building the chain.

#include "effect_drawing.h"

#include "lumenis/media/gpu.h"
#include "lumenis/media/ofx_host.h"
#include "lumenis/media/plasma_wipe.h"
#include "lumenis/model/color_correction.h"
#include "lumenis/model/correction_keyframes.h"
#include "lumenis/media/tracking.h"
#include "lumenis/model/correction_shapes.h"
#include "lumenis/model/effect_render.h"
#include "lumenis/model/matte_key_clip.h"
#include "lumenis/model/title_clip.h"
#include "lumenis/model/intraframe.h"
#include "lumenis/model/timewarp.h"

#include <algorithm>
#include <memory>

namespace lumenis::media::detail {

namespace {

using Image = gpu::Chain::Image;

// LUMENIS_GPU_COMPOSE: 0 never composes on the card, 1 whenever a frame can (tests, measuring); unset, when the card
// is a real one (not a software renderer, which is the processor again) and the frame is worth it.
bool isDissolveFamily(const model::Effect& e) {
    static const QStringList names{QStringLiteral("Dissolve"),     QStringLiteral("Fade to Color"), QStringLiteral("Fade from Color"),
                                   QStringLiteral("Dip to Color"), QStringLiteral("Film Dissolve"), QStringLiteral("Film Fade")};
    // transitionPicture() takes these kinds before the names.
    if (is3DEffect(e) || model::isAniMatte(e) || isOfxEffect(e) || isMissingOfxEffect(e) || isIllusionTransition(e) || isPlasmaWipe(e) ||
        isWipe(e)) {
        return false;
    }
    return names.contains(e.name);
}

// One walk over the frame's tracks. Planning (`build` false) decodes nothing and only says whether the GPU can take the
// frame and how much work it is; building makes the chain.
class Walk {
public:
    Walk(const Composition& c, std::int64_t frame, bool* missing, bool build)
        : c_(c), frame_(frame), missing_(missing), build_(build), w_(c.size.width()), h_(c.size.height()) {}

    // False when the frame needs the processor.
    bool run() {
        if (!c_.sequence || w_ <= 0 || h_ <= 0) return false;
        // Effect Apertures' DV25 stretches pictures on the processor (effectAperture()).
        if (c_.dv25Aperture && c_.raster == QSize(720, 486)) return false;
        if (c_.effects && !noStampsOrMatteKeys()) return false;
        qsizetype first = 0;
        if (c_.rendered) {
            for (qsizetype i = c_.tracks.size() - 1; i >= 0; --i) {
                const auto target = model::renderTargetAt(*c_.sequence, c_.tracks.at(i), frame_);
                if (!target || !model::isRenderedAt(*c_.sequence, *target, frame_ - target->start)) continue;
                if (!build_) {
                    // Whether the render is online is known only by reading it: the tracks below are planned too.
                    break;
                }
                const std::optional<QImage> image = c_.rendered(*model::renderOf(*c_.sequence, *target), frame_ - target->start, c_.size);
                if (!image) continue;
                result_ = quantized(imageInput(*image));
                blank_ = false;
                first = i + 1;
                break;
            }
        }
        int streams = first > 0 ? 1 : 0;
        for (qsizetype i = first; i < c_.tracks.size(); ++i) {
            const auto tf = trackFrame(*c_.sequence, c_.tracks.at(i), frame_);
            if (!tf) continue;
            if (c_.streamLimit > 0) {
                const int needed = tf->transition ? 2 : (tf->segment && !tf->segment->isFiller() ? 1 : 0);
                if (streams + needed > c_.streamLimit) {
                    if (build_ && c_.streamsLeftOut) c_.streamsLeftOut();
                    break;
                }
                streams += needed;
            }
            if (!track(*tf)) return false;
        }
        return true;
    }

    bool blank() const { return blank_; }
    Image result() const { return result_; }
    gpu::Chain& chain() { return chain_; }
    // The processor's work this frame would be, in rough 1080p milliseconds (docs/spec/gpu.md "When").
    double processorCost() const { return cost_; }

private:
    // Stamps (a per-track buffer over time) and Matte Key's three layers are the processor's.
    bool noStampsOrMatteKeys() const {
        for (const QString& name : c_.tracks) {
            if (const model::Track* t = c_.sequence->track(name)) {
                for (const model::Segment& g : t->segments) {
                    if (g.effect && !stampTimes(*g.effect).isEmpty()) return false;
                }
            }
            const auto tf = trackFrame(*c_.sequence, name, frame_);
            const model::Segment* s = tf ? tf->segment : nullptr;
            if (s && s->effect && s->effect->category == QLatin1String("Key") && s->effect->name == QLatin1String("Matte Key")) return false;
        }
        return true;
    }

    Image transparent() {
        cost_ += 1.0;
        return build_ ? chain_.solid(w_, h_, QColor(0, 0, 0, 0)) : 0;
    }
    Image quantized(Image i) {
        if (c_.precision == EffectPrecision::Bits32) return i;
        cost_ += 1.0;
        return build_ ? chain_.quantized(i, c_.precision) : 0;
    }
    Image over(Image top, Image bottom) {
        cost_ += 2.5;
        return build_ ? chain_.over(top, bottom) : 0;
    }
    // The picture so far (composeFrame()'s below()): transparent until something is laid on it.
    Image below() {
        if (result_ < 0) result_ = transparent();
        return result_;
    }
    // A decoded picture as Picture::fromImage() makes it: 8-bit when it is the frame's size, else fitted here first.
    Image imageInput(const QImage& image) {
        if (image.size() == QSize(w_, h_)) return chain_.input(image);
        return chain_.input(Picture::fromImage(image, w_, h_, c_.interpolation));
    }

    // uncorrectedSegmentPicture() and segmentPicture()'s correction.
    std::optional<Image> segment(const model::Segment* s, std::int64_t frame, double blend, std::int64_t offset) {
        if (s && s->hasNest() && c_.source) return std::nullopt;
        Image layer = -1;
        if (!s || s->isFiller() || !c_.source) {
            layer = transparent();
        } else {
            if (offset >= 0 && s->effect && model::isTimewarp(*s->effect)) {
                // convertedPicture(): a Timewarp with fields is made on the processor.
                const model::Timewarp t = model::timewarpOf(*s->effect);
                if (model::sourceFormat(t, c_.interlaced) != model::TimewarpFormat::Progressive ||
                    model::outputFormat(t, c_.interlaced) != model::TimewarpFormat::Progressive) {
                    return std::nullopt;
                }
            }
            if (blend > 1e-3) {
                const model::TimewarpType type = model::timewarpOf(*s->effect).type;
                if (type == model::TimewarpType::FluidMotion || type == model::TimewarpType::FluidMotionDraft) return std::nullopt;
            }
            if (!build_) {
                cost_ += blend > 1e-3 ? 3.0 : 0.0;
                layer = 0;
            } else {
                const std::optional<QImage> image = c_.source(*s, frame, c_.size);
                if (!image) {
                    if (missing_) *missing_ = true;
                    layer = transparent();
                } else {
                    layer = imageInput(*image);
                    if (blend > 1e-3) {
                        if (const std::optional<QImage> next = c_.source(*s, frame + 1, c_.size); next && !next->isNull()) {
                            layer = chain_.mix(layer, imageInput(*next), blend);
                        }
                    }
                }
            }
        }
        if (c_.corrections && s && s->hasCorrection()) {
            const model::ColorCorrection correction = model::segmentCorrection(*s);
            const model::EffectSpan span(std::max<std::int64_t>(s->length, 1));
            cost_ += 40.0;
            if (build_) {
                layer = chain_.colorCorrected(layer, correction.keyframes.isEmpty()
                                                         ? correction
                                                         : model::correctionAt(correction, span.timeOf(static_cast<double>(std::max<std::int64_t>(offset, 0))), span));
            }
        }
        return layer;
    }

    // One track's layer at the frame, laid over the picture so far; false for what the GPU does not take.
    bool track(const TrackFrame& tf) {
        const bool wasBlank = blank_;
        blank_ = false;
        Image layer = -1;
        if (tf.transition) {
            const auto out = segment(tf.outgoing, tf.outgoingFrame, tf.outgoingBlend, tf.outgoingOffset);
            const auto in = segment(tf.segment, tf.frame, tf.blend, tf.segmentOffset);
            if (!out || !in) return false;
            if (c_.effects) {
                const model::Effect& e = tf.transition->effect;
                const TransitionSettings s = transitionSettingsOf(*tf.transition, tf.progress);
                Image a = *out, b = *in;
                if (s.swap) std::swap(a, b);
                if (is3DEffect(e)) {
                    // transitionPicture(): the 3D Warp on the incoming picture over the outgoing (G5).
                    const auto warp = gpu::warp3dOf(e, tf.progress, model::EffectSpan(tf.transition->duration, true), w_, h_);
                    if (!warp) return false;
                    cost_ += 15.0;
                    if (build_) {
                        const auto made = gpu::warp3dOver(chain_, b, a, *warp);
                        if (!made) return false;
                        layer = *made;
                    }
                } else {
                    if (isFluidEffect(e, "FluidMorph") || !isDissolveFamily(e)) return false;
                    cost_ += e.name.startsWith(QLatin1String("Film")) ? 15.0 : 3.0;
                    if (build_) {
                        const auto made = gpu::dissolveFamily(chain_, e.name, a, b, s.progress, s.colour);
                        if (!made) return false;
                        layer = *made;
                    }
                }
            } else {
                // Without effects a transition is its cut.
                const double cutAt = static_cast<double>(tf.transition->before() + 1) / static_cast<double>(tf.transition->duration + 1);
                layer = tf.progress < cutAt ? *out : *in;
            }
            layer = quantized(layer);
        } else if (tf.segment && tf.segment->effect &&
                   (model::isClassicTitleEffect(*tf.segment->effect) || model::isMatteKeyClipEffect(*tf.segment->effect))) {
            return false;
        } else {
            const auto made = segment(tf.segment, tf.frame, tf.blend, tf.segmentOffset);
            if (!made) return false;
            layer = *made;
        }
        if (c_.effects && tf.segment && tf.segment->effect && !tf.transition) {
            const std::int64_t length = tf.segment->length;
            const double time = length > 1 ? static_cast<double>(tf.offset) / static_cast<double>(length - 1) : 0.0;
            const model::Effect e =
                trackedEffect(*tf.segment->effect, time, length, w_ > 0 && h_ > 0 ? static_cast<double>(w_) / h_ : 16.0 / 9.0);
            const model::EffectSpan span(std::max<std::int64_t>(length, 1));
            if (model::isColorCorrectionEffect(e)) {
                // The Color Correction effect without shapes (composeFrame(); colorCorrectedShapesPicture() is then the
                // base correction alone).
                if (model::hasCorrectionShapes(e)) return false;
                const model::ColorCorrection own = model::colorCorrectionOf(e);
                const double t = span.timeOf(static_cast<double>(tf.offset));
                const model::ColorCorrection at = own.keyframes.isEmpty() ? own : model::correctionAt(own, t, span);
                cost_ += 40.0;
                if (tf.segment->isFiller()) {
                    // On filler it corrects the tracks below (p.692).
                    const Image under = below();
                    result_ = quantized(build_ ? chain_.colorCorrected(under, at) : 0);
                    return true;
                }
                layer = quantized(build_ ? chain_.colorCorrected(layer, at) : 0);
                result_ = quantized(over(layer, below()));
                return true;
            }
            if (is3DEffect(e)) {
                // The flat 3D Warp over the tracks below (G5; composeFrame()'s warp3dPicture()); its shapes, keys and
                // the rest are the processor's.
                const auto warp = gpu::warp3dOf(e, time, model::EffectSpan(length), w_, h_);
                if (!warp) return false;
                cost_ += 15.0;
                if (build_) {
                    const auto made = gpu::warp3dOver(chain_, layer, below(), *warp);
                    if (!made) return false;
                    result_ = *made;
                }
                result_ = quantized(build_ ? result_ : 0);
                return true;
            }
            // The Intraframe effects (Paint, Blur and Mosaic within drawn objects, ...) come before the image effects
            // in composeFrame(), and are the processor's.
            if (model::isIntraframeEffect(e)) return false;
            if (isImageEffect(e)) {
                const auto placement = gpu::placementOf(e, time, model::EffectSpan(length), w_, h_);
                if (placement && e.name != QLatin1String("Stabilize")) {
                    cost_ += 10.0;
                    if (build_) layer = chain_.placed(layer, *placement);
                } else if (e.name == QLatin1String("Safe Color Limiter") && !c_.limitSafeColors) {
                    // Left off (Composition::limitSafeColors): the layer as it is.
                } else {
                    return false;
                }
                layer = quantized(layer);
                result_ = quantized(over(layer, below()));
                return true;
            }
            // Superimpose (p.458), 50 until a level is set, is the one other segment effect taken; any other is the
            // processor's, its Level keyframed or not.
            if (e.name != QLatin1String("Superimpose")) return false;
            cost_ += 2.0;
            const double value = model::numberAt(e, QStringLiteral("Foreground"), QStringLiteral("Level"), time, length).value_or(50.0) / 100.0;
            layer = quantized(build_ ? chain_.faded(layer, value) : 0);
        }
        if (wasBlank && (!build_ || chain_.size(layer) == QSize(w_, h_))) {
            result_ = layer;
        } else {
            result_ = over(layer, below());
        }
        result_ = quantized(result_);
        return true;
    }

    const Composition& c_;
    std::int64_t frame_;
    bool* missing_;
    bool build_;
    int w_, h_;
    gpu::Chain chain_;
    Image result_ = -1;
    bool blank_ = true;
    double cost_ = 0.0;
};

} // namespace

namespace {

// The frame's walk, built, when it goes to the card: it can (every layer and effect has a GPU step) and, in the automatic
// mode, the processor's work would be more than the card's round trip. Nothing otherwise.
std::unique_ptr<Walk> cardWalk(const Composition& c, std::int64_t frame, bool* missing) {
    const gpu::Use mode = gpu::use();
    if (mode == gpu::Use::Never || !gpu::usable()) return nullptr;
    if (mode == gpu::Use::Auto) {
        // A software renderer is the processor again (gpu.md: llvmpipe is slower than our own code).
        if (gpu::status().software) return nullptr;
    }
    Walk plan(c, frame, nullptr, false);
    if (!plan.run() || plan.blank()) return nullptr;
    // The card's round trip (docs/spec/gpu.md, the owner's measurements) against the processor's work: a frame of one
    // plain picture or a dissolve is quicker on the processor.
    constexpr double kRoundTrip = 12.0;
    if (mode == gpu::Use::Auto && plan.processorCost() < kRoundTrip) return nullptr;
    auto walk = std::make_unique<Walk>(c, frame, missing, true);
    if (!walk->run() || walk->blank() || walk->chain().failed()) return nullptr;
    return walk;
}

} // namespace

std::optional<Picture> gpuComposeFrame(const Composition& c, std::int64_t frame, bool* missing) {
    const std::unique_ptr<Walk> walk = cardWalk(c, frame, missing);
    if (!walk) return std::nullopt;
    // A frame that came to one picture as it was read (a render in date over everything, at 32-bit): that picture,
    // without the card, and without the processor reading it again.
    if (auto same = walk->chain().inputPicture(walk->result())) return same;
    return walk->chain().run(walk->result());
}

std::optional<QImage> gpuComposeImage(const Composition& c, std::int64_t frame, bool* missing) {
    const std::unique_ptr<Walk> walk = cardWalk(c, frame, missing);
    if (!walk) return std::nullopt;
    if (auto same = walk->chain().inputPicture(walk->result())) return same->toImage();
    return walk->chain().runImage(walk->result());
}

} // namespace lumenis::media::detail
