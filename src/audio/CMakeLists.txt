aimtrainer_require_miniaudio()

add_library(aimtrainer_audio STATIC
    audio_engine.cpp
    procedural_cues.cpp
    miniaudio_impl.c
)
add_library(aimtrainer::audio ALIAS aimtrainer_audio)
target_link_libraries(aimtrainer_audio
    PUBLIC aimtrainer::core
    PRIVATE aimtrainer::miniaudio
)
aimtrainer_apply_strict_warnings(aimtrainer_audio)
if(MSVC)
    set_source_files_properties(miniaudio_impl.c PROPERTIES COMPILE_OPTIONS "/w")
else()
    set_source_files_properties(miniaudio_impl.c PROPERTIES COMPILE_OPTIONS "-w")
endif()
