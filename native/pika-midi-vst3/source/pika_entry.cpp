#include "pika_controller.hpp"
#include "pika_ids.hpp"
#include "pika_processor.hpp"
#include "pika_version.h"

#include "public.sdk/source/main/pluginfactory.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

BEGIN_FACTORY_DEF(stringCompanyName, stringCompanyWeb, stringCompanyEmail)

DEF_CLASS2(INLINE_UID_FROM_FUID(PikaMidi::kProcessorUid),
           PClassInfo::kManyInstances,
           kVstAudioEffectClass,
           stringPluginName,
           kDistributable,
           "Instrument",
           FULL_VERSION_STR,
           kVstVersionString,
           PikaMidi::Processor::createInstance)

DEF_CLASS2(INLINE_UID_FROM_FUID(PikaMidi::kControllerUid),
           PClassInfo::kManyInstances,
           kVstComponentControllerClass,
           stringPluginName " Controller",
           0,
           "",
           FULL_VERSION_STR,
           kVstVersionString,
           PikaMidi::Controller::createInstance)

END_FACTORY
