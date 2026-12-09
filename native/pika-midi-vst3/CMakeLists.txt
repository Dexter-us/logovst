project(pylogo_groove VERSION 0.1.0 LANGUAGES C CXX)

set(PIKA_PROJECT_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
set(PIKA_GENERATED_DIR "${PIKA_PROJECT_DIR}/pikapython-generated")
set(PIKA_SOURCE_MANIFEST "${PIKA_GENERATED_DIR}/source-manifest.json")
if(NOT EXISTS "${PIKA_SOURCE_MANIFEST}")
  message(FATAL_ERROR
    "PikaPython sources are not generated. Run PikaPython CLI install and "
    "build --prebuild-only in native/pika-midi-vst3 first.")
endif()

file(READ "${PIKA_SOURCE_MANIFEST}" PIKA_MANIFEST_JSON)
string(JSON PIKA_SOURCE_COUNT LENGTH "${PIKA_MANIFEST_JSON}" sources)
if(PIKA_SOURCE_COUNT EQUAL 0)
  message(FATAL_ERROR "PikaPython source manifest contains no sources.")
endif()

math(EXPR PIKA_SOURCE_LAST "${PIKA_SOURCE_COUNT} - 1")
set(PIKA_SOURCES)
foreach(PIKA_INDEX RANGE 0 ${PIKA_SOURCE_LAST})
  string(JSON PIKA_RELATIVE_SOURCE GET "${PIKA_MANIFEST_JSON}"
    sources ${PIKA_INDEX})
  if(PIKA_RELATIVE_SOURCE MATCHES "/")
    set(PIKA_SOURCE_PATH "${PIKA_PROJECT_DIR}/${PIKA_RELATIVE_SOURCE}")
  else()
    set(PIKA_SOURCE_PATH "${PIKA_GENERATED_DIR}/${PIKA_RELATIVE_SOURCE}")
  endif()
  if(NOT EXISTS "${PIKA_SOURCE_PATH}")
    message(FATAL_ERROR "PikaPython source is missing: ${PIKA_RELATIVE_SOURCE}")
  endif()
  list(APPEND PIKA_SOURCES "${PIKA_SOURCE_PATH}")
endforeach()

string(JSON PIKA_INCLUDE_COUNT LENGTH "${PIKA_MANIFEST_JSON}"
  includeDirectories)
set(PIKA_INCLUDE_DIRECTORIES)
if(PIKA_INCLUDE_COUNT GREATER 0)
  math(EXPR PIKA_INCLUDE_LAST "${PIKA_INCLUDE_COUNT} - 1")
  foreach(PIKA_INDEX RANGE 0 ${PIKA_INCLUDE_LAST})
    string(JSON PIKA_RELATIVE_INCLUDE GET "${PIKA_MANIFEST_JSON}"
      includeDirectories ${PIKA_INDEX})
    list(APPEND PIKA_INCLUDE_DIRECTORIES
      "${PIKA_PROJECT_DIR}/${PIKA_RELATIVE_INCLUDE}")
  endforeach()
endif()

add_library(pika_midi_runtime STATIC ${PIKA_SOURCES})
set_target_properties(pika_midi_runtime PROPERTIES
  C_STANDARD 11
  C_STANDARD_REQUIRED YES
  C_EXTENSIONS OFF
  POSITION_INDEPENDENT_CODE ON
)
target_include_directories(pika_midi_runtime PUBLIC ${PIKA_INCLUDE_DIRECTORIES})
target_compile_definitions(pika_midi_runtime PRIVATE
  PIKA_SCRIPT_MAIN_ENABLE=0
  PIKA_REPL_SHELL_MAIN_ENABLE=0
  PIKA_FRONTEND_MODULE_LIMIT=16u
  PIKA_FRONTEND_SOURCE_BYTE_LIMIT=65536u
  PIKA_FRONTEND_FUNCTION_LIMIT=64u
  PIKA_FRONTEND_CLASS_LIMIT=8u
  PIKA_FRONTEND_IDENTIFIER_BYTE_LIMIT=63u
  PIKA_FRONTEND_SYMBOL_LIMIT=128u
  PIKA_FRONTEND_PARAMETER_LIMIT=16u
  PIKA_FRONTEND_ARGUMENT_LIMIT=16u
  PIKA_FRONTEND_COLLECTION_ELEMENT_LIMIT=64u
  PIKA_FRONTEND_EXCEPTION_HANDLER_LIMIT=16u
  PIKA_RUNTIME_VALUE_LIMIT=128u
)

add_library(pika_music_runtime STATIC
  source/pika_clock_scheduler.cpp
  source/pika_editor_assistance.cpp
  source/pika_music_runtime.cpp
)
target_include_directories(pika_music_runtime
  PUBLIC source
  PRIVATE ../include
)
target_link_libraries(pika_music_runtime
  PUBLIC pika_midi_runtime logo_midi_engine
)
target_compile_features(pika_music_runtime PUBLIC cxx_std_17)
set_target_properties(pika_music_runtime PROPERTIES
  POSITION_INDEPENDENT_CODE ON
)

add_library(pika_audio_runtime STATIC
  source/pika_audio_runtime.cpp
)
target_include_directories(pika_audio_runtime
  PUBLIC source
)
target_link_libraries(pika_audio_runtime
  PUBLIC pika_midi_runtime
)
target_compile_features(pika_audio_runtime PUBLIC cxx_std_17)
set_target_properties(pika_audio_runtime PROPERTIES
  POSITION_INDEPENDENT_CODE ON
)

if(LOGO_MIDI_BUILD_TESTS)
  add_executable(pika_midi_script_tests tests/script_tests.cpp)
  target_link_libraries(pika_midi_script_tests PRIVATE
    pika_music_runtime
    pika_audio_runtime
  )
  target_compile_features(pika_midi_script_tests PRIVATE cxx_std_17)
  target_compile_definitions(pika_midi_script_tests PRIVATE
    PIKA_MIDI_EXAMPLE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/examples/four_bar_loop.py"
    PIKA_MIDI_MATH_EXAMPLE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/examples/python_math_scale.py"
    PIKA_MIDI_COMMANDS_EXAMPLE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/examples/music_commands_tour.py"
  )
  add_test(NAME pika_midi_script_tests COMMAND pika_midi_script_tests)
endif()

if(LOGO_MIDI_BUILD_BENCHMARKS)
  add_executable(pika_midi_script_benchmarks tests/script_benchmarks.cpp)
  target_link_libraries(pika_midi_script_benchmarks PRIVATE
    pika_music_runtime
    pika_audio_runtime
  )
  target_compile_features(pika_midi_script_benchmarks PRIVATE cxx_std_17)
endif()

if(LOGO_MIDI_BUILD_PIKA_VST3 AND COMMAND smtg_add_vst3plugin)
  smtg_add_vst3plugin(pylogo-groove-vst3
    resource/pika-midi.uidesc
    source/pika_controller.cpp
    source/pika_controller.hpp
    source/pika_entry.cpp
    source/pika_editor_assistance.hpp
    source/pika_ids.hpp
    source/pika_processor.cpp
    source/pika_processor.hpp
    source/pika_version.h
    source/pika_workspace_view.cpp
    source/pika_workspace_view.hpp
  )

  set_target_properties(pylogo-groove-vst3 PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED YES
  )
  target_include_directories(pylogo-groove-vst3 PRIVATE
    ../include
    source
    "${VST3_SDK_ROOT}"
  )
  target_link_libraries(pylogo-groove-vst3 PRIVATE
    pika_music_runtime sdk vstgui_support
  )
  target_compile_features(pylogo-groove-vst3 PRIVATE cxx_std_17)
  smtg_target_add_plugin_resources(pylogo-groove-vst3
    RESOURCES resource/pika-midi.uidesc
  )

  if(WIN32)
    target_sources(pylogo-groove-vst3 PRIVATE
      "${VST3_SDK_ROOT}/public.sdk/source/main/dllmain.cpp")
  elseif(APPLE)
    target_sources(pylogo-groove-vst3 PRIVATE
      "${VST3_SDK_ROOT}/public.sdk/source/main/macmain.cpp")
  else()
    target_sources(pylogo-groove-vst3 PRIVATE
      "${VST3_SDK_ROOT}/public.sdk/source/main/linuxmain.cpp")
  endif()
endif()
