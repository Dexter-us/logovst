project(pyshift_delay VERSION 0.1.0 LANGUAGES CXX)

add_library(pika_pitch_delay_runtime STATIC
  source/pitch_delay_dsp.cpp
  source/pitch_delay_script.cpp
)
target_include_directories(pika_pitch_delay_runtime
  PUBLIC source
)
target_link_libraries(pika_pitch_delay_runtime
  PUBLIC pika_music_runtime
)
target_compile_features(pika_pitch_delay_runtime PUBLIC cxx_std_17)
set_target_properties(pika_pitch_delay_runtime PROPERTIES
  POSITION_INDEPENDENT_CODE ON
)

if(LOGO_MIDI_BUILD_TESTS)
  add_executable(pika_pitch_delay_tests
    tests/pitch_delay_tests.cpp
  )
  target_link_libraries(pika_pitch_delay_tests PRIVATE pika_pitch_delay_runtime)
  target_compile_features(pika_pitch_delay_tests PRIVATE cxx_std_17)
  target_compile_definitions(pika_pitch_delay_tests PRIVATE
    PYSHIFT_DELAY_EXAMPLE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/examples/swing_ratchet.py"
    PYSHIFT_DELAY_MUSIC_EXAMPLE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/examples/music_taps.py"
  )
  add_test(NAME pika_pitch_delay_tests COMMAND pika_pitch_delay_tests)
endif()

if(LOGO_MIDI_BUILD_PYSHIFT_DELAY_VST3 AND COMMAND smtg_add_vst3plugin)
  smtg_add_vst3plugin(pyshift-delay-vst3
    resource/pyshift-delay.uidesc
    source/pitch_delay_controller.cpp
    source/pitch_delay_controller.hpp
    source/pitch_delay_editor.cpp
    source/pitch_delay_editor.hpp
    source/pitch_delay_entry.cpp
    source/pitch_delay_ids.hpp
    source/pitch_delay_processor.cpp
    source/pitch_delay_processor.hpp
    source/pitch_delay_version.h
    ../pika-midi-vst3/source/pika_editor_assistance.cpp
    ../pika-midi-vst3/source/pika_editor_assistance.hpp
  )

  set_target_properties(pyshift-delay-vst3 PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED YES
  )
  target_include_directories(pyshift-delay-vst3 PRIVATE
    source
    ../pika-midi-vst3/source
    "${VST3_SDK_ROOT}"
  )
  target_link_libraries(pyshift-delay-vst3 PRIVATE
    pika_pitch_delay_runtime sdk vstgui_support
  )
  target_compile_features(pyshift-delay-vst3 PRIVATE cxx_std_17)
  smtg_target_add_plugin_resources(pyshift-delay-vst3
    RESOURCES resource/pyshift-delay.uidesc
  )

  if(WIN32)
    target_sources(pyshift-delay-vst3 PRIVATE
      "${VST3_SDK_ROOT}/public.sdk/source/main/dllmain.cpp")
  elseif(APPLE)
    target_sources(pyshift-delay-vst3 PRIVATE
      "${VST3_SDK_ROOT}/public.sdk/source/main/macmain.cpp")
  else()
    target_sources(pyshift-delay-vst3 PRIVATE
      "${VST3_SDK_ROOT}/public.sdk/source/main/linuxmain.cpp")
  endif()
endif()
