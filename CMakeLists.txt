cmake_minimum_required(VERSION 3.21)
# Različica vtičnika: en sam vir za Info.plist (CFBundleShortVersionString in
# CFBundleVersion) in za oznako izdaje, ki jo preveri scripts/make_release.sh.
project(ColorGrade VERSION 1.0.0 LANGUAGES CXX)

if(NOT APPLE)
    message(FATAL_ERROR "ColorGrade currently only targets macOS (FFGL .bundle build).")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ColorGrade is its own repository: the FFGL SDK (vendor/ffgl submodule), the
# bundle Info.plist template and the install script all live inside it. It
# started as a folder of the Planet 6 Advanced Output plugins repo, which is why
# REPO_ROOT exists at all; it now simply names this directory.
set(REPO_ROOT "${CMAKE_SOURCE_DIR}")

# FFGL SDK example plugins are not built: FFGL_BUILD_EXAMPLE_PLUGINS defaults to OFF
# automatically here because we're including the SDK as a subdirectory of our own
# project (CMAKE_SOURCE_DIR != vendor/ffgl's CMAKE_CURRENT_SOURCE_DIR).
add_subdirectory("${REPO_ROOT}/vendor/ffgl" "${CMAKE_BINARY_DIR}/vendor-ffgl")

# No tinyxml2, no ScreenSetupParser, no SequenceFileParser: ColorGrade is the one
# plugin here that reads nothing off disk except its own shaders. It is a
# full-frame colour operator and knows nothing about slices.
add_library(ColorGrade MODULE
    src/ColorGradePlugin.h
    src/ColorGradePlugin.cpp
)

target_link_libraries(ColorGrade PRIVATE
    ffgl::sdk
    "-framework OpenGL"
    "-framework CoreFoundation"
)

target_include_directories(ColorGrade PRIVATE
    "${CMAKE_SOURCE_DIR}/src"
)

# Dev-loop shader loading: read straight from disk so edits show up on the
# next build without a re-embed step, same convention as Chaser/SliceEdge/Tiler.
#
# Za izdajo (scripts/make_release.sh) to ne gre: absolutna pot do izvorne mape
# na uporabnikovem računalniku ne obstaja. Z COLORGRADE_BUNDLE_SHADERS=ON se
# shaderji skopirajo v ColorGrade.bundle/Contents/Resources, vtičnik pa jih
# bere od tam (pot najde sam, glej LoadShaderFile). Privzeto OFF, da razvojna
# zanka ostane enaka.
option(COLORGRADE_BUNDLE_SHADERS "Copy the shaders into the bundle and load them from there (distributable build)" OFF)
if(COLORGRADE_BUNDLE_SHADERS)
    set(COLORGRADE_SHADER_FILES
        "${CMAKE_SOURCE_DIR}/shaders/colorgrade.vert"
        "${CMAKE_SOURCE_DIR}/shaders/colorgrade.frag"
    )
    target_sources(ColorGrade PRIVATE ${COLORGRADE_SHADER_FILES})
    set_source_files_properties(${COLORGRADE_SHADER_FILES} PROPERTIES
        MACOSX_PACKAGE_LOCATION "Resources"
    )
else()
    target_compile_definitions(ColorGrade PRIVATE
        COLORGRADE_SHADER_DIR="${CMAKE_SOURCE_DIR}/shaders"
    )
endif()

set_target_properties(ColorGrade PROPERTIES
    BUNDLE TRUE
    BUNDLE_EXTENSION "bundle"
    OUTPUT_NAME "ColorGrade"
    PREFIX ""
    MACOSX_BUNDLE_INFO_PLIST "${REPO_ROOT}/cmake/Info.plist.in"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.gregorkunc.colorgrade"
    MACOSX_BUNDLE_BUNDLE_NAME "ColorGrade"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
)

# Ad-hoc podpis celega bundla po vsakem buildu. Linker podpiše samo binarno datoteko, zato
# podpis bundla ni veljaven in novejši macOS tak bundle ob nalaganju v Areno zavrne.
add_custom_command(TARGET ColorGrade POST_BUILD
    COMMAND codesign --force --sign - "$<TARGET_BUNDLE_DIR:ColorGrade>"
    VERBATIM
)

# Dev-loop install target: symlinks the built .bundle into Resolume's
# "Extra Effects" folder so `cmake --build build --target install_dev`
# is all that's needed between edit/build/test cycles.
add_custom_target(install_dev
    COMMAND "${REPO_ROOT}/scripts/install_dev.sh" "$<TARGET_BUNDLE_DIR:ColorGrade>"
    DEPENDS ColorGrade
    COMMENT "Symlinking ColorGrade.bundle into ~/Documents/Resolume/Extra Effects"
)
