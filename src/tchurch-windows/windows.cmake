# SPDX-License-Identifier: GPL-2.0-or-later
target_sources(obs-studio PRIVATE
    widgets/TchurchProduction.cpp
    widgets/TchurchPersonalMusic.cpp
    widgets/TchurchCameraBlur.cpp
    tchurch-home/Home.cpp
    tchurch-windows/Capture.cpp
    tchurch-windows/Services.cpp
    tchurch-windows/studio.qrc
)
target_include_directories(obs-studio PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tchurch-windows")
target_compile_definitions(obs-studio PRIVATE NOMINMAX)
target_compile_options(obs-studio PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/utf-8>")
