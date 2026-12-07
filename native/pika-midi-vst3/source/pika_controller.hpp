#pragma once

#include "pika_music_runtime.hpp"
#include "public.sdk/source/vst/vsteditcontroller.h"
#include "vstgui/plugin-bindings/vst3editor.h"

#include <string>

namespace PikaMidi {

class Controller final : public Steinberg::Vst::EditControllerEx1,
                         public VSTGUI::VST3EditorDelegate {
 public:
  static Steinberg::FUnknown* createInstance(void*);
  Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown* context)
      SMTG_OVERRIDE;
  Steinberg::IPlugView* PLUGIN_API createView(Steinberg::FIDString name)
      SMTG_OVERRIDE;
  VSTGUI::CView* createCustomView(
      VSTGUI::UTF8StringPtr name, const VSTGUI::UIAttributes& attributes,
      const VSTGUI::IUIDescription* description,
      VSTGUI::VST3Editor* editor) SMTG_OVERRIDE;

  Steinberg::tresult sendMidiPlan(const MidiPlan& plan);
  Steinberg::tresult clearMidiPlan();
};

}  // namespace PikaMidi
