#include "pika_controller.hpp"

#include "pika_ids.hpp"
#include "pika_workspace_view.hpp"

#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "public.sdk/source/vst/vstparameters.h"
#include "vstgui/plugin-bindings/vst3editor.h"

#include <cstring>
#include <limits>
#include <vector>

namespace PikaMidi {

Steinberg::FUnknown* Controller::createInstance(void*) {
  return static_cast<Steinberg::Vst::IEditController*>(new Controller);
}

Steinberg::tresult PLUGIN_API Controller::initialize(
    Steinberg::FUnknown* context) {
  const auto result = EditControllerEx1::initialize(context);
  if (result != Steinberg::kResultOk) {
    return result;
  }

  using namespace Steinberg::Vst;
  auto* sync = new StringListParameter(STR16("Tempo Source"), kDawTempoSyncId);
  Steinberg::UString128 sync_name;
  sync_name.fromAscii("Internal");
  sync->appendString(sync_name);
  sync_name.fromAscii("DAW sync");
  sync->appendString(sync_name);
  parameters.addParameter(sync);

  auto* wait_timing =
      new StringListParameter(STR16("WAIT Timing"), kWaitTimingId);
  Steinberg::UString128 wait_name;
  wait_name.fromAscii("Beat-following");
  wait_timing->appendString(wait_name);
  wait_name.fromAscii("Clock-time");
  wait_timing->appendString(wait_name);
  parameters.addParameter(wait_timing);
  return Steinberg::kResultOk;
}

Steinberg::IPlugView* PLUGIN_API Controller::createView(
    Steinberg::FIDString name) {
  if (name != nullptr &&
      std::strcmp(name, Steinberg::Vst::ViewType::kEditor) == 0) {
    return new VSTGUI::VST3Editor(this, "PikaMidiEditor", "pika-midi.uidesc");
  }
  return nullptr;
}

VSTGUI::CView* Controller::createCustomView(
    VSTGUI::UTF8StringPtr name, const VSTGUI::UIAttributes&,
    const VSTGUI::IUIDescription*, VSTGUI::VST3Editor*) {
  if (name != nullptr && std::strcmp(name, "PikaMusicWorkspace") == 0) {
    return new PikaWorkspaceView(VSTGUI::CRect(0.0, 0.0, 832.0, 400.0), this);
  }
  return nullptr;
}

Steinberg::tresult Controller::sendMidiPlan(const MidiPlan& plan) {
  using namespace Steinberg;
  std::vector<std::uint8_t> bytes;
  try {
    bytes = encodeMidiPlan(plan);
  } catch (...) {
    return kResultFalse;
  }
  if (bytes.size() > std::numeric_limits<uint32>::max()) {
    return kResultFalse;
  }

  auto* message = allocateMessage();
  if (message == nullptr) {
    return kResultFalse;
  }
  message->setMessageID("PikaMidiPlan");
  const auto attribute_result = message->getAttributes()->setBinary(
      "plan", bytes.data(), static_cast<uint32>(bytes.size()));
  if (attribute_result != kResultOk) {
    message->release();
    return attribute_result;
  }
  const auto result = sendMessage(message);
  message->release();
  return result;
}

Steinberg::tresult Controller::clearMidiPlan() {
  auto* message = allocateMessage();
  if (message == nullptr) {
    return Steinberg::kResultFalse;
  }
  message->setMessageID("PikaMidiClearPlan");
  const auto result = sendMessage(message);
  message->release();
  return result;
}

}  // namespace PikaMidi
