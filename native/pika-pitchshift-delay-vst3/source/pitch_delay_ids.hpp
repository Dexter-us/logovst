#pragma once

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"

namespace PyShiftDelay {

static const Steinberg::FUID kProcessorUid(
    0x7C55D09B, 0xFB3C4E0A, 0xA46743D9, 0xE37A88C2);
static const Steinberg::FUID kControllerUid(
    0xAF37D19E, 0x98C14756, 0xB92E0F43, 0x67A5D281);

enum ParameterId : Steinberg::Vst::ParamID {
  kPitchModeId = 300,
  kTempoSourceId = 301,
  kInternalTempoId = 302,
  kWetMixId = 303,
};

}  // namespace PyShiftDelay
