#include "pitch_delay_controller.hpp"
#include "pitch_delay_ids.hpp"
#include "pitch_delay_processor.hpp"
#include "pitch_delay_version.h"

#include "public.sdk/source/main/pluginfactory.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

BEGIN_FACTORY_DEF(stringCompanyName, stringCompanyWeb, stringCompanyEmail)

DEF_CLASS2(INLINE_UID_FROM_FUID(PyShiftDelay::kProcessorUid),
           PClassInfo::kManyInstances,
           kVstAudioEffectClass,
           stringPluginName,
           kDistributable,
           "Fx|Delay",
           FULL_VERSION_STR,
           kVstVersionString,
           PyShiftDelay::Processor::createInstance)

DEF_CLASS2(INLINE_UID_FROM_FUID(PyShiftDelay::kControllerUid),
           PClassInfo::kManyInstances,
           kVstComponentControllerClass,
           stringPluginName " Controller",
           0,
           "",
           FULL_VERSION_STR,
           kVstVersionString,
           PyShiftDelay::Controller::createInstance)

END_FACTORY
