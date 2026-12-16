#pragma once

#include "lumenis/model/effect.h"

#include <QByteArray>
#include <QString>

#include <cstdint>
#include <optional>

// The Lottie effect (2026.12 FX Guide p.219-220; What's New 2026.12 p.19-20; ROADMAP 15.8b; docs/spec/lottie.md):
// "Apply the Lottie Effect to a clip in the Timeline. Open the Effect Editor. Click Select Lottie File ... Click Load.
// The Lottie animation is loaded into the effect and appears in the sequence." The animation's JSON is kept in the
// effect, so a sequence plays it wherever its file is; its parameters are those pictured on What's New p.19.
namespace lumenis::model {

// The Effect Palette's Generator category (ours: the guide does not name the category), as SubCap and Timecode Burn-In.
inline constexpr char kLottieEffectCategory[] = "Generator";
inline constexpr char kLottieEffectName[] = "Lottie Effect";
// The parameter categories, as pictured: Lottie Effect (Select Lottie File), Lottie Animation (Start Frame, Playback
// Speed (%), Repeat Count, Edit Lottie), Transform, Blend Mode and Opacity.
inline constexpr char kLottieCategory[] = "Lottie Effect";
inline constexpr char kLottieAnimationCategory[] = "Lottie Animation";
inline constexpr char kLottieTransformCategory[] = "Transform";
inline constexpr char kLottieBlendCategory[] = "Blend Mode";
inline constexpr char kLottieOpacityCategory[] = "Opacity";
// Where the animation is kept in the effect's parameters (not a category the Effect Editor shows).
inline constexpr char kLottieDataKey[] = "Lottie Data";

bool isLottieEffect(const Effect& effect);

// The animation an effect plays: the file it was loaded from, its JSON (perhaps changed by the Lottie Editor, 15.8c)
// and its name.
struct LottieAnimation {
    QString file;
    QByteArray json;
    QString name;
    bool operator==(const LottieAnimation&) const = default;
};
std::optional<LottieAnimation> lottieAnimationOf(const Effect& effect);
void setLottieAnimation(Effect& effect, const LottieAnimation& animation);

// The animation's frame shown `offset` sequence frames into the segment: from Start Frame, at Playback Speed (%) of the
// animation's own rate (`animationRate` frames a second) against the sequence's (`sequenceRate`), played Repeat Count
// times through its `frames` from Start Frame and then holding its last frame (ours: the guide names the controls only).
// A sequence rate of 0 takes one animation frame a sequence frame.
double lottieFrameAt(double startFrame, double speedPercent, int repeats, double frames, double animationRate, double sequenceRate,
                     std::int64_t offset);

} // namespace lumenis::model
