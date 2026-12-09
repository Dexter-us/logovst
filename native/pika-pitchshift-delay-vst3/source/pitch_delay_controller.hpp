#pragma once

#include "pitch_delay_plan.hpp"

#include "public.sdk/source/vst/vsteditcontroller.h"
#include "vstgui/plugin-bindings/vst3editor.h"

#include <string>
#include <string_view>

namespace PyShiftDelay {

class Controller final : public Steinberg::Vst::EditControllerEx1,
                         public VSTGUI::VST3EditorDelegate {
 public:
  static Steinberg::FUnknown* createInstance(void*);
  Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown* context)
      SMTG_OVERRIDE;
  Steinberg::IPlugView* PLUGIN_API createView(
      Steinberg::FIDString name) SMTG_OVERRIDE;
  VSTGUI::CView* createCustomView(
      VSTGUI::UTF8StringPtr name, const VSTGUI::UIAttributes& attributes,
      const VSTGUI::IUIDescription* description,
      VSTGUI::VST3Editor* editor) SMTG_OVERRIDE;
  Steinberg::tresult compileAndSend(std::string_view source,
                                    std::string& status);

 private:
  Steinberg::tresult sendPlan(const DelayPlan& plan);
};

}  // namespace PyShiftDelay
