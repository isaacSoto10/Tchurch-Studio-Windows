# SPDX-License-Identifier: GPL-2.0-or-later
target_sources(obs-studio PRIVATE
    widgets/TchurchProduction.cpp
    widgets/TchurchPersonalMusic.cpp
    widgets/TchurchCameraBlur.cpp
    tchurch-home/Home.cpp
    tchurch-windows/Capture.cpp
    tchurch-windows/Services.cpp
    tchurch-windows/Media.cpp
    tchurch-windows/studio.qrc
)
target_include_directories(obs-studio PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tchurch-windows")
target_compile_definitions(obs-studio PRIVATE NOMINMAX)
target_compile_options(obs-studio PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/utf-8>")

find_package(FFmpeg REQUIRED COMPONENTS avformat avcodec avutil swscale swresample)
add_executable(PrepararMedio
    tchurch-windows/PrepararMedio.cpp
    tchurch-windows/Slides.cpp
    tchurch-windows/Cut.cpp
    tchurch-windows/ClipExport.cpp
    tchurch-windows/FrameFocus.cpp
)
target_compile_definitions(PrepararMedio PRIVATE NOMINMAX)
target_compile_options(PrepararMedio PRIVATE /utf-8)
target_link_libraries(PrepararMedio PRIVATE Qt::Core Qt::Gui FFmpeg::avformat FFmpeg::avcodec FFmpeg::avutil FFmpeg::swscale FFmpeg::swresample windowsapp)
install(TARGETS PrepararMedio RUNTIME DESTINATION "bin/64bit" COMPONENT Runtime)
add_dependencies(obs-studio PrepararMedio)

install(DIRECTORY tchurch-windows/data/ DESTINATION "data/tchurch" COMPONENT Runtime)
option(TCHURCH_VALIDATE "Compilar módulo de verificación independiente" OFF)
if(TCHURCH_VALIDATE)
  add_library(studio-validation MODULE tchurch-windows/StudioTest.cpp)
  target_include_directories(studio-validation PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_definitions(studio-validation PRIVATE NOMINMAX)
  target_compile_options(studio-validation PRIVATE /utf-8)
  target_link_libraries(studio-validation PRIVATE OBS::libobs OBS::frontend-api Qt::Widgets Qt::Core Qt::Gui Qt::Network)
endif()

if(TCHURCH_VALIDATE)
  add_executable(studio-commands tchurch-windows/Commands.cpp)
  target_include_directories(studio-commands PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_definitions(studio-commands PRIVATE NOMINMAX)
  target_compile_options(studio-commands PRIVATE /utf-8)
  target_link_libraries(studio-commands PRIVATE Qt::Core)
endif()

add_executable(Escucha tchurch-windows/Listen.cpp)
target_compile_definitions(Escucha PRIVATE NOMINMAX)
target_compile_options(Escucha PRIVATE /utf-8)
install(TARGETS Escucha RUNTIME DESTINATION "data/tchurch/speech" COMPONENT Runtime)
add_dependencies(obs-studio Escucha)
target_sources(obs-studio PRIVATE tchurch-windows/Voice.cpp)

target_sources(obs-studio PRIVATE tchurch-windows/Producer.cpp tchurch-windows/Account.cpp tchurch-windows/Secrets.cpp)
target_link_libraries(obs-studio PRIVATE advapi32)

# Windows.Data.Pdf needs standard coroutines with the Windows 11 SDK.
set_target_properties(PrepararMedio PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED YES)
target_compile_options(PrepararMedio PRIVATE /Zc:__cplusplus /Zc:char8_t- /permissive-)
target_sources(obs-studio PRIVATE tchurch-windows/Clips.cpp)

add_executable(ChatRelay tchurch-windows/Relay.cpp)
target_compile_definitions(ChatRelay PRIVATE NOMINMAX)
target_compile_options(ChatRelay PRIVATE /utf-8)
target_link_libraries(ChatRelay PRIVATE winhttp)
install(TARGETS ChatRelay RUNTIME DESTINATION "bin/64bit" COMPONENT Runtime)
add_dependencies(obs-studio ChatRelay)
target_sources(obs-studio PRIVATE tchurch-windows/Chat.cpp)
target_sources(obs-studio PRIVATE tchurch-windows/Audio.cpp tchurch-windows/ProgramOutput.cpp)
target_link_libraries(obs-studio PRIVATE ole32 uuid)
target_sources(obs-studio PRIVATE tchurch-windows/Outputs.cpp)
target_sources(obs-studio PRIVATE tchurch-windows/Guests.cpp)
target_sources(obs-studio PRIVATE tchurch-windows/Music.cpp)
target_sources(obs-studio PRIVATE tchurch-windows/Portal.cpp tchurch-windows/Prompter.cpp)
