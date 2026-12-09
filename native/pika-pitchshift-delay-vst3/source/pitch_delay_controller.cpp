#include "pitch_delay_controller.hpp"

#include "pitch_delay_editor.hpp"
#include "pitch_delay_ids.hpp"

#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "public.sdk/source/vst/vstparameters.h"
#include "vstgui/plugin-bindings/vst3editor.h"

#include <algorithm>
#include <cstring>

namespace PyShiftDelay {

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
  auto* pitch_mode =
      new StringListParameter(STR16("Pitch Mode"), kPitchModeId);
  Steinberg::UString128 label;
  label.fromAscii("Independent");
  pitch_mode->appendString(label);
  label.fromAscii("Tape");
  pitch_mode->appendString(label);
  parameters.addParameter(pitch_mode);

  auto* tempo_source =
      new StringListParameter(STR16("Tempo Source"), kTempoSourceId);
  label.fromAscii("DAW sync");
  tempo_source->appendString(label);
  label.fromAscii("Internal");
  tempo_source->appendString(label);
  parameters.addParameter(tempo_source);

  parameters.addParameter(new RangeParameter(
      STR16("Internal BPM"), kInternalTempoId, STR16("BPM"), 30.0, 300.0,
      120.0, 0, ParameterInfo::kCanAutomate));
  parameters.addParameter(new RangeParameter(
      STR16("Dry/Wet"), kWetMixId, STR16("%"), 0.0, 100.0, 35.0, 1,
      ParameterInfo::kCanAutomate));
  return Steinberg::kResultOk;
}

Steinberg::IPlugView* PLUGIN_API Controller::createView(
    Steinberg::FIDString name) {
  if (name != nullptr &&
      std::strcmp(name, Steinberg::Vst::ViewType::kEditor) == 0) {
    return new VSTGUI::VST3Editor(this, "PyShiftDelayEditor",
                                  "pyshift-delay.uidesc");
  }
  return nullptr;
}

VSTGUI::CView* Controller::createCustomView(
    VSTGUI::UTF8StringPtr name, const VSTGUI::UIAttributes&,
    const VSTGUI::IUIDescription*, VSTGUI::VST3Editor*) {
  if (name != nullptr && std::strcmp(name, "PyShiftDelayWorkspace") == 0) {
    return new Editor(VSTGUI::CRect(0.0, 0.0, 824.0, 430.0), this);
  }
  return nullptr;
}

Steinberg::tresult Controller::compileAndSend(std::string_view source,
                                              std::string& status) {
  const double internal_tempo =
      30.0 + std::clamp(getParamNormalized(kInternalTempoId), 0.0, 1.0) *
                 (300.0 - 30.0);
  const auto result = compileScript(source, internal_tempo);
  if (!result.succeeded()) {
    status = result.error.empty() ? "The script did not define any delay taps."
                                  : result.error;
    return Steinberg::kResultFalse;
  }
  const auto send_result = sendPlan(result.plan);
  if (send_result != Steinberg::kResultOk) {
    status = "The delay plan could not be sent to the audio processor.";
    return send_result;
  }
  status = "Prepared " + std::to_string(result.plan.tap_count) +
           " taps. Audio processing uses native DSP.";
  return Steinberg::kResultOk;
}

Steinberg::tresult Controller::sendPlan(const DelayPlan& plan) {
  auto* message = allocateMessage();
  if (message == nullptr) {
    return Steinberg::kResultFalse;
  }
  message->setMessageID("PyShiftDelayPlan");
  auto* attributes = message->getAttributes();
  if (attributes == nullptr) {
    message->release();
    return Steinberg::kResultFalse;
  }
  const auto attribute_result = attributes->setBinary(
      "plan", &plan, static_cast<Steinberg::uint32>(sizeof(plan)));
  if (attribute_result != Steinberg::kResultOk) {
    message->release();
    return attribute_result;
  }
  const auto result = sendMessage(message);
  message->release();
  return result;
}

}  // namespace PyShiftDelay
