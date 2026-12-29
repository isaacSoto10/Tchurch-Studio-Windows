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

find_package(FFmpeg REQUIRED COMPONENTS avformat avcodec avutil swscale)
add_executable(PrepararMedio
    tchurch-windows/PrepararMedio.cpp
    tchurch-windows/Slides.cpp
    tchurch-windows/Cut.cpp
)
target_compile_definitions(PrepararMedio PRIVATE NOMINMAX)
target_compile_options(PrepararMedio PRIVATE /utf-8)
target_link_libraries(PrepararMedio PRIVATE Qt::Core Qt::Gui FFmpeg::avformat FFmpeg::avcodec FFmpeg::avutil FFmpeg::swscale windowsapp)
install(TARGETS PrepararMedio RUNTIME DESTINATION "bin/64bit" COMPONENT Runtime)
add_dependencies(obs-studio PrepararMedio)

install(DIRECTORY tchurch-windows/data/ DESTINATION "data/tchurch" COMPONENT Runtime)
option(TCHURCH_VALIDATE "Compilar módulo de verificación independiente" OFF)
if(TCHURCH_VALIDATE)
  add_library(studio-validation MODULE tchurch-windows/StudioTest.cpp)
  target_include_directories(studio-validation PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_definitions(studio-validation PRIVATE NOMINMAX)
  target_compile_options(studio-validation PRIVATE /utf-8)
  target_link_libraries(studio-validation PRIVATE OBS::libobs OBS::frontend-api Qt::Widgets Qt::Core Qt::Gui)
endif()

if(TCHURCH_VALIDATE)
  add_executable(studio-commands tchurch-windows/Commands.cpp)
  target_include_directories(studio-commands PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_definitions(studio-commands PRIVATE NOMINMAX)
  target_compile_options(studio-commands PRIVATE /utf-8)
  target_link_libraries(studio-commands PRIVATE Qt::Core)
endif()
