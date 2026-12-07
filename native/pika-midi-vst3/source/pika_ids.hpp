#pragma once

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"

namespace PikaMidi {

static const Steinberg::FUID kProcessorUid(
    0x0D7D164A, 0x85E6443C, 0xA5A6B2F9, 0x193E7081);
static const Steinberg::FUID kControllerUid(
    0x81C42F70, 0x956A47F3, 0x9B04D16E, 0x2CA837B5);

enum ParameterId : Steinberg::Vst::ParamID {
  kDawTempoSyncId = 200,
  kWaitTimingId = 201,
};
constexpr int kMidiChannelCount = 16;

}  // namespace PikaMidi
