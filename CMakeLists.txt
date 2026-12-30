cmake_minimum_required(VERSION 3.21)

if(POLICY CMP0219)
	cmake_policy(SET CMP0219 NEW)
	set(CMAKE_POLICY_DEFAULT_CMP0219 NEW)
endif()

set(GAME_COPYRIGHT			"© 1999 Pangea Software, Inc., © 2025 Iliyas Jorio.")

# Keep product metadata in a format that CMake, Gradle, release scripts and packaging
# tools can all read without configuring (or modifying) the source tree first.
set(GAME_VERSION_PROPERTIES "${CMAKE_CURRENT_SOURCE_DIR}/version.properties")
if(NOT EXISTS "${GAME_VERSION_PROPERTIES}")
	message(FATAL_ERROR "Missing canonical version file: ${GAME_VERSION_PROPERTIES}")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${GAME_VERSION_PROPERTIES}")

function(bugdom_read_property property_name output_variable)
	file(STRINGS "${GAME_VERSION_PROPERTIES}" _property_lines REGEX "^${property_name}=")
	list(LENGTH _property_lines _property_line_count)
	if(NOT _property_line_count EQUAL 1)
		message(FATAL_ERROR "version.properties must contain exactly one ${property_name} entry")
	endif()
	list(GET _property_lines 0 _property_line)
	string(REGEX REPLACE "^[^=]+=" "" _property_value "${_property_line}")
	if(_property_value STREQUAL "")
		message(FATAL_ERROR "${property_name} must not be empty in version.properties")
	endif()
	set(${output_variable} "${_property_value}" PARENT_SCOPE)
endfunction()

bugdom_read_property(GAME_NAME GAME_TARGET)
bugdom_read_property(GAME_FULL_NAME GAME_FULL_NAME)
bugdom_read_property(GAME_IDENTIFIER GAME_IDENTIFIER)
bugdom_read_property(GAME_VERSION GAME_VERSION)
bugdom_read_property(APPLE_BUILD_NUMBER APPLE_BUILD_NUMBER)
if(NOT GAME_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
	message(FATAL_ERROR "GAME_VERSION must be a three-part numeric version, got '${GAME_VERSION}'")
endif()
if(NOT APPLE_BUILD_NUMBER MATCHES "^[1-9][0-9]*$")
	message(FATAL_ERROR "APPLE_BUILD_NUMBER must be a positive integer, got '${APPLE_BUILD_NUMBER}'")
endif()

set(GAME_DATADIR			"${CMAKE_SOURCE_DIR}/Data")
set(GAME_SRCDIR				"${CMAKE_SOURCE_DIR}/src")

set(CMAKE_CXX_STANDARD		20)
set(CMAKE_C_STANDARD		17)

# Platform-specific deployment targets
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
	set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "Minimum iOS deployment version")
	set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "Target iOS architectures")
elseif(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "Minimum tvOS deployment version")
	set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "Target tvOS architectures")
else()
	set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum OS X deployment version")
	set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Target macOS architectures")
endif()

project(${GAME_TARGET}
	VERSION ${GAME_VERSION}
	LANGUAGES C CXX)

set(BUGDOM_IS_MOBILE OFF)
if(ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "iOS" OR CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	set(BUGDOM_IS_MOBILE ON)
endif()

option(BUILD_SDL_FROM_SOURCE "Build SDL from the extern/SDL3 submodule" ON)
set(BUGDOM_SDL_SOURCE_DIR "${CMAKE_SOURCE_DIR}/extern/SDL3" CACHE PATH
	"Path to the SDL source tree used when BUILD_SDL_FROM_SOURCE is enabled")

set(_sdl_static_default OFF)
if(APPLE AND BUILD_SDL_FROM_SOURCE)
	# Source-built SDL is easiest to package inside an Apple app bundle when linked
	# statically. Mobile builds require this, and it also removes the desktop build's
	# dependency on a separately downloaded SDL3.framework.
	set(_sdl_static_default ON)
endif()
option(SDL_STATIC "Static link SDL" ${_sdl_static_default})
unset(_sdl_static_default)

option(SANITIZE "Build with asan/ubsan" OFF)
option(BUGDOM_USE_GLES3 "Use OpenGL ES 3.0 instead of desktop OpenGL (Linux; for testing the mobile renderer path)" OFF)
option(BUGDOM_USE_IOS_ANGLE "Use ANGLE (Metal backend) instead of Apple OpenGLES on iOS" ON)
set(BUGDOM_ANGLE_IOS_DIR "" CACHE PATH "Path to an extracted angle-ios release (libEGL.xcframework, libGLESv2.xcframework, include/)")
set(BUGDOM_MACOS_CODE_SIGN_IDENTITY "${CODE_SIGN_IDENTITY}" CACHE STRING
	"Code-signing identity for macOS release builds; leave empty for unsigned local builds")

# Unit tests and headless smoke runs (ctest). Never built for phones, tablets or Apple TV.
if(BUGDOM_IS_MOBILE)
	set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
endif()
include(CTest)

if(WIN32 OR APPLE)
	# Don't warn
elseif(SANITIZE)
	message("Sanitizers enabled")
else()
	message("Sanitizers disabled (pass -DSANITIZE=1 to enable)")
endif()

#------------------------------------------------------------------------------
# GLOBAL OPTIONS (BEFORE ADDING SUBDIRECTORIES)
#------------------------------------------------------------------------------

if(MSVC)
	# This lets us detect that MSVC supports C++20 features via the __cplusplus macro
	# (See: https://docs.microsoft.com/en-us/cpp/build/reference/zc-cplusplus)
	add_compile_options(/Zc:__cplusplus)
	add_compile_definitions(UNICODE _UNICODE)

	set_property(DIRECTORY ${CMAKE_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT ${GAME_TARGET})
elseif(APPLE AND NOT BUILD_SDL_FROM_SOURCE)
	# Let the game (and Pomme) find headers in an explicitly requested prebuilt framework.
	set(CMAKE_XCODE_ATTRIBUTE_FRAMEWORK_SEARCH_PATHS extern)
	add_compile_options("-F${CMAKE_SOURCE_DIR}/extern")  # for non-xcode IDEs
endif()

set(POMME_NO_GRAPHICS	true)
set(POMME_NO_INPUT		true)
set(POMME_NO_MP3		true)
set(POMME_NO_QD3D		false)		# Bugdom needs this
set(POMME_NO_VIDEO		true)
add_compile_definitions(POMME_CASE_SENSITIVE_FSSPEC=1)

# Android 16 KB page-size support. Google Play requires API-35+ apps to support 16 KB
# memory pages, and devices already running in 16 KB page mode crash when loading a
# 4 KB-aligned shared object. Directory-scoped, so it also applies to the libSDL3.so
# built from the SDL subdirectory added below.
if(ANDROID)
	# Strip dead sections in both libBugdom.so and the from-source libSDL3.so.
	add_compile_options(-ffunction-sections -fdata-sections)
	add_link_options("-Wl,--gc-sections" "-Wl,-z,max-page-size=16384" "-Wl,-z,common-page-size=16384")
endif()

#------------------------------------------------------------------------------
# FIND SDL
#------------------------------------------------------------------------------

if(NOT BUILD_SDL_FROM_SOURCE)
	# A prebuilt SDL3.framework placed in extern/ (macOS) is still picked up automatically.
	if(APPLE AND NOT DEFINED SDL3_DIR AND EXISTS "${CMAKE_SOURCE_DIR}/extern/SDL3.framework/Resources/CMake")
		set(SDL3_DIR "${CMAKE_SOURCE_DIR}/extern/SDL3.framework/Resources/CMake")
	endif()
	find_package(SDL3 CONFIG REQUIRED)
	message("Found external SDL3 package")
else()
	# Build the same submodule checkout on every supported platform. Keep the binary
	# directory stable so packaging scripts never depend on an SDL release number.
	if(NOT EXISTS "${BUGDOM_SDL_SOURCE_DIR}/CMakeLists.txt")
		message(FATAL_ERROR
			"SDL3 source is missing at ${BUGDOM_SDL_SOURCE_DIR}. "
			"Run: git submodule update --init --recursive")
	endif()

	set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
	set(SDL_TESTS OFF CACHE BOOL "" FORCE)
	set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
	set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
	if(SDL_STATIC)
		set(SDL_SHARED OFF CACHE BOOL "" FORCE)
	else()
		set(SDL_SHARED ON CACHE BOOL "" FORCE)
	endif()

	if(BUGDOM_IS_MOBILE)
		# Trim unused SDL3 subsystems on mobile to reduce compile time and binary size.
		# Desktop keeps the offscreen/dummy drivers for headless CI smoke tests.
		set(SDL_GPU OFF CACHE BOOL "" FORCE)
		set(SDL_RENDER OFF CACHE BOOL "" FORCE)
		set(SDL_VULKAN OFF CACHE BOOL "" FORCE)
		set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
		set(SDL_SENSOR OFF CACHE BOOL "" FORCE)
		set(SDL_DIALOG OFF CACHE BOOL "" FORCE)
		set(SDL_TRAY OFF CACHE BOOL "" FORCE)
		set(SDL_POWER OFF CACHE BOOL "" FORCE)
		set(SDL_HAPTIC OFF CACHE BOOL "" FORCE)
		set(SDL_VIRTUAL_JOYSTICK OFF CACHE BOOL "" FORCE)
		set(SDL_DISKAUDIO OFF CACHE BOOL "" FORCE)
		set(SDL_DUMMYAUDIO OFF CACHE BOOL "" FORCE)
		set(SDL_DUMMYVIDEO OFF CACHE BOOL "" FORCE)
		set(SDL_OFFSCREEN OFF CACHE BOOL "" FORCE)
	endif()

	if(ANDROID)
		# AndroidBuild/ compiles the app-local SDL Java glue via Gradle; skip CMake's SDL3.jar.
		set(SDL_ANDROID_JAR OFF CACHE BOOL "" FORCE)
	endif()

	if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
		if(BUGDOM_USE_IOS_ANGLE)
			# Prevent SDL3 from transitively linking Apple's OpenGLES.framework, which
			# would shadow ANGLE's libGLESv2.framework gl* symbols at link time.
			set(SDL_OPENGLES OFF CACHE BOOL "" FORCE)
		else()
			set(SDL_OPENGLES ON CACHE BOOL "" FORCE)
		endif()
	endif()

	if(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
		# tvOS renders with Apple OpenGLES 3.0 directly, not Metal.
		set(SDL_METAL OFF CACHE BOOL "" FORCE)
	endif()

	message("Building SDL3 from source: " ${BUGDOM_SDL_SOURCE_DIR})
	add_subdirectory("${BUGDOM_SDL_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/extern/SDL3" EXCLUDE_FROM_ALL)

	if(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
		# SDL3's dep_option(SDL_OPENGLES ... "NOT TVOS") forces SDL_OPENGLES=OFF on
		# tvOS even when requested, leaving UIKit's EAGL OpenGL ES backend unbuilt.
		# Re-enable SDL_VIDEO_OPENGL_ES2 via a compile definition so
		# UIKit_GL_CreateContext works on Apple TV. The generated SDL_build_config.h
		# only carries a "/* #undef SDL_VIDEO_OPENGL_ES2 */" comment, so this
		# PRIVATE definition takes effect.
		foreach(_sdl_target SDL3-static SDL3-shared)
			if(TARGET ${_sdl_target})
				target_compile_definitions(${_sdl_target} PRIVATE SDL_VIDEO_OPENGL_ES2=1)
			endif()
		endforeach()
	endif()

	# SDL compiles every platform's backends; on Apple most of them preprocess to
	# empty objects, and libtool warns about each one.
	if(CMAKE_GENERATOR STREQUAL "Xcode" AND TARGET SDL3-static)
		set_property(TARGET SDL3-static PROPERTY XCODE_ATTRIBUTE_OTHER_LIBTOOLFLAGS "-no_warning_for_no_symbols")
	endif()
endif()

#------------------------------------------------------------------------------
# DEPENDENCIES
#------------------------------------------------------------------------------

list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")

if(NOT DEFINED POMME_BUILD_TESTING)
	set(POMME_BUILD_TESTING ${BUILD_TESTING})
endif()
add_subdirectory(extern/Pomme)
foreach(_pomme_test PommeFileTests PommeIEEEExtendedTests)
	if(TARGET ${_pomme_test} AND NOT MSVC)
		target_compile_options(${_pomme_test} PRIVATE -Wno-multichar)	# Pomme's four-char codes, as for the game
	endif()
endforeach()

if(CMAKE_SYSTEM_NAME STREQUAL "iOS" OR CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	# Emit DWARF debug info for statically linked SDL3 and Pomme in Apple Release
	# builds so the sibling Bugdom.app.dSYM resolves file/line frames inside them
	# too; the shipped binary remains stripped by DEPLOYMENT_POSTPROCESSING.
	foreach(_apple_dep SDL3-static Pomme)
		if(TARGET ${_apple_dep})
			target_compile_options(${_apple_dep} PRIVATE $<$<CONFIG:Release>:-g>)
			set_property(TARGET ${_apple_dep} PROPERTY
				XCODE_ATTRIBUTE_GCC_GENERATE_DEBUGGING_SYMBOLS[variant=Release] "YES")
		endif()
	endforeach()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
	add_compile_definitions(__IOS__)
elseif(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	add_compile_definitions(__TVOS__)
endif()

if(NOT BUGDOM_IS_MOBILE)
	if(BUGDOM_USE_GLES3)
		find_library(BUGDOM_GLESV2_LIBRARY NAMES GLESv2 REQUIRED)
	else()
		find_package(OpenGL REQUIRED)
	endif()
endif()

#------------------------------------------------------------------------------
# EXECUTABLE TARGET
#------------------------------------------------------------------------------

# Write version info into the build tree. Configuring must never dirty the source tree
# or leave build.py reading a header generated by an older configuration.
set(GAME_GENERATED_INCLUDE_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${GAME_GENERATED_INCLUDE_DIR}")
configure_file(
	${GAME_SRCDIR}/Headers/version.h.in
	${GAME_GENERATED_INCLUDE_DIR}/version.h
	@ONLY)

# Glob all source files
file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS ${GAME_SRCDIR}/*.c ${GAME_SRCDIR}/*.cpp ${GAME_SRCDIR}/*.h)

# Make source groups match file tree
source_group(TREE ${GAME_SRCDIR} PREFIX "" FILES ${GAME_SOURCES})

if(NOT ANDROID)
	# Android-only asset extraction (unit-tested on desktop below).
	list(REMOVE_ITEM GAME_SOURCES ${GAME_SRCDIR}/System/AssetExtract.cpp)
endif()

if(WIN32)
	# Windows resource file
	configure_file(${CMAKE_SOURCE_DIR}/packaging/win32.rc.in ${CMAKE_SOURCE_DIR}/packaging/${GAME_TARGET}.exe.rc)
	list(APPEND GAME_SOURCES ${CMAKE_SOURCE_DIR}/packaging/${GAME_TARGET}.exe.rc)
elseif(APPLE)
	if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS" AND NOT CMAKE_SYSTEM_NAME STREQUAL "tvOS")
		list(APPEND GAME_SOURCES ${CMAKE_SOURCE_DIR}/packaging/${GAME_TARGET}.icns)
		set_source_files_properties(${CMAKE_SOURCE_DIR}/packaging/${GAME_TARGET}.icns PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
	endif()
	if(CMAKE_SYSTEM_NAME STREQUAL "iOS" AND BUGDOM_USE_IOS_ANGLE)
		if(NOT BUGDOM_ANGLE_IOS_DIR)
			message(FATAL_ERROR "BUGDOM_USE_IOS_ANGLE=ON requires BUGDOM_ANGLE_IOS_DIR pointing to an extracted angle-ios release (run ./build_ios.sh or pass -DBUGDOM_ANGLE_IOS_DIR=...).")
		endif()
		get_filename_component(BUGDOM_ANGLE_IOS_DIR "${BUGDOM_ANGLE_IOS_DIR}" ABSOLUTE)
		if(NOT EXISTS "${BUGDOM_ANGLE_IOS_DIR}/include/EGL/egl.h"
		   OR NOT EXISTS "${BUGDOM_ANGLE_IOS_DIR}/libEGL.xcframework"
		   OR NOT EXISTS "${BUGDOM_ANGLE_IOS_DIR}/libGLESv2.xcframework")
			message(FATAL_ERROR "Invalid BUGDOM_ANGLE_IOS_DIR (${BUGDOM_ANGLE_IOS_DIR}): expected include/EGL/egl.h, libEGL.xcframework, and libGLESv2.xcframework.")
		endif()
		enable_language(OBJC)
		list(APPEND GAME_SOURCES ${GAME_SRCDIR}/QD3D/GLContextANGLE.m)
		set_source_files_properties(${GAME_SRCDIR}/QD3D/GLContextANGLE.m PROPERTIES COMPILE_FLAGS "-fobjc-arc")
	elseif(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
		# tvOS-only NSUserDefaults storage bridge (the Caches dir SDL_GetPrefPath returns is
		# purgeable). Objective-C, so it isn't matched by the .c/.cpp/.h glob above.
		enable_language(OBJC)
		list(APPEND GAME_SOURCES ${GAME_SRCDIR}/System/TVOSStorage.m)
	endif()
endif()

if(ANDROID)
	# SDLActivity loads the game as libmain.so; build_android.sh stages it under that name.
	add_library(${GAME_TARGET} SHARED ${GAME_SOURCES})
else()
	add_executable(${GAME_TARGET} ${GAME_SOURCES})
endif()

target_include_directories(${GAME_TARGET} PRIVATE
	${GAME_GENERATED_INCLUDE_DIR}
	${GAME_SRCDIR}/Headers)

#------------------------------------------------------------------------------
# COMPILER/LINKER OPTIONS
#------------------------------------------------------------------------------

add_compile_definitions(
	"$<$<CONFIG:DEBUG>:_DEBUG>"
)

target_compile_definitions(${GAME_TARGET} PRIVATE
	GL_SILENCE_DEPRECATION
	GLES_SILENCE_DEPRECATION)

if(NOT MSVC)
	target_compile_options(${GAME_TARGET} PRIVATE
		-fexceptions
		-Wall
		-Wextra
		-Wshadow
		-Werror=return-type
		$<$<COMPILE_LANGUAGE:C>:-Werror=incompatible-pointer-types>
		-Wno-multichar
		-Wno-unknown-pragmas
		-Wstrict-aliasing=2
	)

	# Sanitizers in debug mode (Linux only)
	# When using a debugger, you should export LSAN_OPTIONS=detect_leaks=0
	if(SANITIZE)
		target_compile_options(${GAME_TARGET} PRIVATE
			-fsanitize=alignment
			-fsanitize=address
			-fsanitize=leak
			-fsanitize=undefined
			-fno-omit-frame-pointer
		)
	endif()
else()
	target_compile_definitions(${GAME_TARGET} PRIVATE
		WIN32_LEAN_AND_MEAN
		NOGDI				# don't clash with Mac function names
		NOUSER				# don't clash with Mac function names
	)

	target_compile_options(${GAME_TARGET} PRIVATE
		/EHs	# synchronous exceptions; also, extern "C" functions may throw exceptions
		/W4
		/wd4068 # ignore unrecognized pragmas
		/wd4100 # unreferenced formal parameters
		/wd4200 # nonstandard extension (zero-sized array in struct/union)
		/wd4201 # nonstandard extension (nameless struct)
		/wd4244 # conversion from double to float
		/wd4305 # truncation from double to float
		/wd5105 # see https://developercommunity.visualstudio.com/t/1249671
		/MP		# multiprocessor build
		/Zi		# output info to PDB
	)

	# Let executable be debugged with PDB, even in Release builds
	target_link_options(${GAME_TARGET} PRIVATE /DEBUG)

	# Enable console for debug builds
	set_target_properties(${GAME_TARGET} PROPERTIES LINK_FLAGS_DEBUG "/SUBSYSTEM:CONSOLE")
	set_target_properties(${GAME_TARGET} PROPERTIES COMPILE_DEFINITIONS_DEBUG "_CONSOLE")
endif()

#------------------------------------------------------------------------------
# LINK LIBRARIES
#------------------------------------------------------------------------------

# Link sanitizers first. Pass -fsanitize to the linker (not raw "asan"/"ubsan" library
# names, which only exist for GCC) so the compiler links its own runtime.
if(SANITIZE)
	target_link_options(${GAME_TARGET} PRIVATE
		-fsanitize=alignment
		-fsanitize=address
		-fsanitize=leak
		-fsanitize=undefined
	)
endif()

# Explicitly link math lib on Linux
if(NOT APPLE AND NOT WIN32)
	target_link_libraries(${GAME_TARGET} PRIVATE m)
endif()

# Link SDL
if(NOT SDL_STATIC)
	target_link_libraries(${GAME_TARGET} PRIVATE SDL3::SDL3)
else()
	target_link_libraries(${GAME_TARGET} PRIVATE SDL3::SDL3-static)
endif()

# Link core dependencies
target_link_libraries(${GAME_TARGET} PRIVATE Pomme)
if(NOT BUGDOM_IS_MOBILE)
	if(BUGDOM_USE_GLES3)
		target_compile_definitions(${GAME_TARGET} PRIVATE BUGDOM_USE_GLES3=1)
		target_link_libraries(${GAME_TARGET} PRIVATE ${BUGDOM_GLESV2_LIBRARY})
	else()
		target_link_libraries(${GAME_TARGET} PRIVATE OpenGL::GL)
	endif()
endif()

# Add required frameworks for KillMacMouseAcceleration
if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS" AND NOT CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	target_link_libraries(${GAME_TARGET} PRIVATE "-framework Foundation" "-framework IOKit")
endif()

# iOS frameworks (SDL3-static links its own Apple frameworks)
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
	target_link_libraries(${GAME_TARGET} PRIVATE
		"-framework Foundation"
		"-framework UIKit"
		"-framework QuartzCore"
		"-framework GameController"
		"-framework AudioToolbox"
		"-framework AVFoundation"
		"-framework CoreAudio"
		"-framework CoreGraphics"
		"-framework Metal"
	)
	if(BUGDOM_USE_IOS_ANGLE)
		target_compile_definitions(${GAME_TARGET} PRIVATE BUGDOM_IOS_ANGLE=1)
		target_include_directories(${GAME_TARGET} PRIVATE "${BUGDOM_ANGLE_IOS_DIR}/include")
		if(CMAKE_GENERATOR STREQUAL "Xcode")
			if(CMAKE_VERSION VERSION_LESS "3.28")
				message(FATAL_ERROR
					"iOS ANGLE Xcode builds require CMake 3.28+ for XCFramework linking "
					"(found ${CMAKE_VERSION}). Upgrade CMake, use a non-Xcode generator, "
					"or pass -DBUGDOM_USE_IOS_ANGLE=OFF.")
			endif()
			target_link_libraries(${GAME_TARGET} PRIVATE
				"${BUGDOM_ANGLE_IOS_DIR}/libEGL.xcframework"
				"${BUGDOM_ANGLE_IOS_DIR}/libGLESv2.xcframework"
			)
		else()
			if(CMAKE_OSX_SYSROOT MATCHES "iphonesimulator|Simulator")
				set(_bugdom_angle_slice "ios-arm64_x86_64-simulator")
			else()
				set(_bugdom_angle_slice "ios-arm64")
			endif()
			set(_bugdom_angle_egl_fw "${BUGDOM_ANGLE_IOS_DIR}/libEGL.xcframework/${_bugdom_angle_slice}/libEGL.framework")
			set(_bugdom_angle_gles_fw "${BUGDOM_ANGLE_IOS_DIR}/libGLESv2.xcframework/${_bugdom_angle_slice}/libGLESv2.framework")
			target_link_libraries(${GAME_TARGET} PRIVATE
				"${_bugdom_angle_egl_fw}"
				"${_bugdom_angle_gles_fw}"
			)
			add_custom_command(TARGET ${GAME_TARGET} POST_BUILD
				COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_DIR:${GAME_TARGET}>/Frameworks"
				COMMAND ${CMAKE_COMMAND} -E copy_directory "${_bugdom_angle_egl_fw}" "$<TARGET_BUNDLE_DIR:${GAME_TARGET}>/Frameworks/libEGL.framework"
				COMMAND ${CMAKE_COMMAND} -E copy_directory "${_bugdom_angle_gles_fw}" "$<TARGET_BUNDLE_DIR:${GAME_TARGET}>/Frameworks/libGLESv2.framework"
			)
		endif()
	else()
		target_link_libraries(${GAME_TARGET} PRIVATE "-framework OpenGLES")
	endif()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	target_link_libraries(${GAME_TARGET} PRIVATE
		"-framework Foundation"
		"-framework UIKit"
		"-framework OpenGLES"
		"-framework QuartzCore"
		"-framework GameController"
		"-framework AudioToolbox"
		"-framework AVFoundation"
		"-framework CoreAudio"
		"-framework CoreGraphics"
	)
endif()

if(ANDROID)
	# libSDL3.so links OpenSLES and dl directly; the game only needs log, android and GLESv3.
	target_link_libraries(${GAME_TARGET} PRIVATE log android GLESv3)
endif()

#------------------------------------------------------------------------------
# PLATFORM-SPECIFIC PROPERTIES
#------------------------------------------------------------------------------

set_target_properties(${GAME_TARGET} PROPERTIES
	#--------------------------------------------------------------------------
	# MSVC/WIN32
	#--------------------------------------------------------------------------

	WIN32_EXECUTABLE					TRUE					# GUI application instead of console application
	VS_DEBUGGER_WORKING_DIRECTORY		"${CMAKE_SOURCE_DIR}"
	VS_DPI_AWARE						"PerMonitor"

	#--------------------------------------------------------------------------
	# APPLE
	#--------------------------------------------------------------------------

	# Build it as an .app bundle
	MACOSX_BUNDLE						TRUE

	# Set framework search path to (App bundle)/Contents/Frameworks for prebuilt-framework builds
	XCODE_ATTRIBUTE_LD_RUNPATH_SEARCH_PATHS "@executable_path/../Frameworks"

	# Default Apple targets to no identity. Desktop release signing is configured below.
	XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY ""

	# Set up Info.plist values
	MACOSX_BUNDLE_ICON_FILE				"${GAME_TARGET}.icns"	# CFBundleIconFile
	MACOSX_BUNDLE_EXECUTABLE_NAME		${GAME_TARGET}			# CFBundleExecutable - executable name inside the bundle
	MACOSX_BUNDLE_SHORT_VERSION_STRING	${GAME_VERSION}			# CFBundleShortVersionString
	MACOSX_BUNDLE_COPYRIGHT				${GAME_COPYRIGHT}		# NSHumanReadableCopyright (supersedes CFBundleGetInfoString (MACOSX_BUNDLE_INFO_STRING))
	MACOSX_BUNDLE_BUNDLE_NAME			${GAME_FULL_NAME}		# CFBundleName - user-visible short name for the bundle, up to 15 characters
	MACOSX_BUNDLE_GUI_IDENTIFIER		${GAME_IDENTIFIER}		# CFBundleIdentifier - unique bundle ID in reverse-DNS format

	# Bundle ID required for code signing - must match CFBundleIdentifier otherwise xcode will complain
	XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER ${GAME_IDENTIFIER}

	# Don't bother with universal builds when we're working on the debug version
	XCODE_ATTRIBUTE_ONLY_ACTIVE_ARCH[variant=Debug] "YES"

	XCODE_ATTRIBUTE_COPY_PHASE_STRIP[variant=Debug]	"NO"		# avoid "skipping copy phase strip" warning while working on Debug config
)

# Desktop macOS release signing is opt-in. Signed builds use the hardened runtime (needed
# for notarization); unsigned local builds avoid Xcode's implicit/ad-hoc signing, otherwise
# a downloaded app would be quarantined forever.
if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS" AND NOT CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	if(BUGDOM_MACOS_CODE_SIGN_IDENTITY)
		set_target_properties(${GAME_TARGET} PROPERTIES
			XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "${BUGDOM_MACOS_CODE_SIGN_IDENTITY}"
			XCODE_ATTRIBUTE_CODE_SIGN_STYLE "Manual"
			XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "YES"
			XCODE_ATTRIBUTE_ENABLE_HARDENED_RUNTIME "YES"
			XCODE_ATTRIBUTE_CODE_SIGN_INJECT_BASE_ENTITLEMENTS "NO"
			XCODE_ATTRIBUTE_OTHER_CODE_SIGN_FLAGS "--options=runtime --timestamp"
			XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY[variant=Debug] ""		# don't bother signing debug build
			XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED[variant=Debug] "NO"
			XCODE_ATTRIBUTE_ENABLE_HARDENED_RUNTIME[variant=Debug] "NO"
		)
	else()
		set_target_properties(${GAME_TARGET} PROPERTIES
			XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY ""
			XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO"
			XCODE_ATTRIBUTE_ENABLE_HARDENED_RUNTIME "NO"
		)
	endif()
endif()

# A prebuilt Apple framework must be embedded. Source builds are static on Apple.
if(APPLE AND NOT BUILD_SDL_FROM_SOURCE AND NOT SDL_STATIC)
	set_target_properties(${GAME_TARGET} PROPERTIES
		XCODE_EMBED_FRAMEWORKS "extern/SDL3.framework"
		XCODE_EMBED_FRAMEWORKS_CODE_SIGN_ON_COPY "YES"		# frameworks must be signed by the same developer as the binary
		XCODE_EMBED_FRAMEWORKS_REMOVE_HEADERS_ON_COPY "YES"
	)
endif()

# iOS/tvOS bundle properties. Both bundles carry the game data, LICENSE.md and the
# third-party notices as resources; CMake copies the Data folder as a folder reference.
foreach(_bugdom_apple_mobile iOS tvOS)
	if(NOT CMAKE_SYSTEM_NAME STREQUAL "${_bugdom_apple_mobile}")
		continue()
	endif()
	set(_bugdom_bundle_dir "${CMAKE_SOURCE_DIR}/${_bugdom_apple_mobile}Build/${GAME_TARGET}")
	set(_bugdom_info_plist "${_bugdom_bundle_dir}/Info.plist")
	if(NOT CMAKE_GENERATOR STREQUAL "Xcode")
		# The plist uses Xcode build settings like $(EXECUTABLE_NAME), which only Xcode
		# expands. Give other generators a copy with the real values.
		file(READ "${_bugdom_info_plist}" _bugdom_plist_text)
		foreach(_bugdom_setting
				"EXECUTABLE_NAME=${GAME_TARGET}"
				"PRODUCT_NAME=${GAME_TARGET}"
				"PRODUCT_BUNDLE_IDENTIFIER=${GAME_IDENTIFIER}"
				"MARKETING_VERSION=${GAME_VERSION}"
				"CURRENT_PROJECT_VERSION=${APPLE_BUILD_NUMBER}")
			string(REGEX MATCH "^[^=]+" _bugdom_setting_name "${_bugdom_setting}")
			string(REGEX REPLACE "^[^=]+=" "" _bugdom_setting_value "${_bugdom_setting}")
			string(REPLACE "$(${_bugdom_setting_name})" "${_bugdom_setting_value}" _bugdom_plist_text "${_bugdom_plist_text}")
		endforeach()
		if(_bugdom_plist_text MATCHES "\\$\\(([A-Za-z0-9_:]+)\\)")
			message(FATAL_ERROR "${_bugdom_info_plist} uses the Xcode build setting $(${CMAKE_MATCH_1}), "
				"which non-Xcode generators can't expand. Add it to the list above, or use -G Xcode.")
		endif()
		set(_bugdom_info_plist "${CMAKE_BINARY_DIR}/${_bugdom_apple_mobile}-Info.plist")
		file(CONFIGURE OUTPUT "${_bugdom_info_plist}" CONTENT "${_bugdom_plist_text}" @ONLY)
		set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_bugdom_bundle_dir}/Info.plist")
	endif()
	set_target_properties(${GAME_TARGET} PROPERTIES
		MACOSX_BUNDLE_INFO_PLIST "${_bugdom_info_plist}"
		XCODE_ATTRIBUTE_INFOPLIST_KEY_UILaunchStoryboardName "LaunchScreen"
		XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER ${GAME_IDENTIFIER}
		XCODE_ATTRIBUTE_MARKETING_VERSION ${GAME_VERSION}
		XCODE_ATTRIBUTE_CURRENT_PROJECT_VERSION ${APPLE_BUILD_NUMBER}
		XCODE_ATTRIBUTE_DEAD_CODE_STRIPPING "YES"
		XCODE_ATTRIBUTE_DEPLOYMENT_POSTPROCESSING[variant=Release] "YES"
		XCODE_ATTRIBUTE_STRIP_INSTALLED_PRODUCT[variant=Release] "YES"
		XCODE_ATTRIBUTE_STRIP_STYLE[variant=Release] "all"
		XCODE_ATTRIBUTE_GCC_GENERATE_DEBUGGING_SYMBOLS[variant=Release] "YES"
		XCODE_ATTRIBUTE_DEBUG_INFORMATION_FORMAT[variant=Release] "dwarf-with-dsym"
	)
	target_compile_options(${GAME_TARGET} PRIVATE $<$<CONFIG:Release>:-g>)
	set(_bugdom_bundle_resources
		"${_bugdom_bundle_dir}/LaunchScreen.storyboard"
		"${_bugdom_bundle_dir}/Assets.xcassets"
		"${CMAKE_SOURCE_DIR}/LICENSE.md"
		"${CMAKE_SOURCE_DIR}/THIRD-PARTY-LICENSES.md"
		"${GAME_DATADIR}"
	)
	target_sources(${GAME_TARGET} PRIVATE ${_bugdom_bundle_resources})
	set_source_files_properties(${_bugdom_bundle_resources} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
endforeach()

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
	set_target_properties(${GAME_TARGET} PROPERTIES
		XCODE_ATTRIBUTE_LD_RUNPATH_SEARCH_PATHS "@executable_path/Frameworks"
		BUILD_RPATH "@executable_path/Frameworks"
		XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"	# iPhone and iPad
		XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET "${CMAKE_OSX_DEPLOYMENT_TARGET}"
		XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon"
	)
	if(BUGDOM_USE_IOS_ANGLE AND CMAKE_GENERATOR STREQUAL "Xcode")
		set_target_properties(${GAME_TARGET} PROPERTIES
			XCODE_EMBED_FRAMEWORKS "${BUGDOM_ANGLE_IOS_DIR}/libEGL.xcframework;${BUGDOM_ANGLE_IOS_DIR}/libGLESv2.xcframework"
			XCODE_EMBED_FRAMEWORKS_CODE_SIGN_ON_COPY "YES"
			XCODE_EMBED_FRAMEWORKS_REMOVE_HEADERS_ON_COPY "YES"
		)
	endif()
elseif(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	set_target_properties(${GAME_TARGET} PROPERTIES
		XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "3"	# Apple TV
		XCODE_ATTRIBUTE_TVOS_DEPLOYMENT_TARGET "${CMAKE_OSX_DEPLOYMENT_TARGET}"
		XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "App Icon & Top Shelf Image"
	)
endif()

#------------------------------------------------------------------------------
# POST-BUILD (COPY ASSETS, ETC.)
#------------------------------------------------------------------------------

if(APPLE)
	set(GAME_DATA_TARGET_LOCATION "$<TARGET_FILE_DIR:${GAME_TARGET}>/../Resources")
else()
	set(GAME_DATA_TARGET_LOCATION "$<TARGET_FILE_DIR:${GAME_TARGET}>/Data")
endif()

# iOS/tvOS bundle the Data folder as a resource (above); Android stages it as APK assets
# (build_android.sh). Everything else runs from a Data folder next to the executable.
if(NOT BUGDOM_IS_MOBILE)
	add_custom_command(TARGET ${GAME_TARGET} POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_directory "${GAME_DATADIR}" "${GAME_DATA_TARGET_LOCATION}")
endif()

if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS" AND NOT CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	set(INFO_PLIST "${GAME_DATA_TARGET_LOCATION}/../Info.plist")

	add_custom_command(TARGET ${GAME_TARGET} POST_BUILD
		# Copy extra resources to app bundle
		COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/packaging/mainmenu.nib ${GAME_DATA_TARGET_LOCATION}/mainmenu.nib

		# Info.plist: high-DPI support, Game Mode, honor mainmenu.nib
		COMMAND plutil -replace NSHighResolutionCapable -bool true ${INFO_PLIST}
		COMMAND plutil -replace LSApplicationCategoryType -string "public.app-category.games" ${INFO_PLIST}
		COMMAND plutil -replace NSMainNibFile -string "mainmenu" ${INFO_PLIST}
	)
endif()

# Copies a target's runtime DLLs beside it. There may be none (static SDL, or a test
# that links no DLL), and "copy_if_different" rejects an empty file list ("copy -t"
# would accept one, but needs CMake 3.26), so do nothing in that case.
function(bugdom_copy_runtime_dlls target)
	add_custom_command(TARGET ${target} POST_BUILD
		COMMAND "$<IF:$<BOOL:$<TARGET_RUNTIME_DLLS:${target}>>,${CMAKE_COMMAND};-E;copy_if_different;$<TARGET_RUNTIME_DLLS:${target}>;$<TARGET_FILE_DIR:${target}>,${CMAKE_COMMAND};-E;true>"
		COMMAND_EXPAND_LISTS)
endfunction()

# Windows-specific libraries
if(WIN32)
	# Source-built SDL lives in a subdirectory. Put its runtime DLL beside the executable
	# so local runs, CTest and packaging all use the same layout.
	bugdom_copy_runtime_dlls(${GAME_TARGET})

	# When installing (cmake --install), copy Visual Studio redistributable DLLs to install location
	include(InstallRequiredSystemLibraries)
endif()

# Copy documentation to output folder
configure_file(${CMAKE_SOURCE_DIR}/packaging/ReadMe.txt.in ${CMAKE_CURRENT_BINARY_DIR}/ReadMe.txt)

#------------------------------------------------------------------------------
# TESTS (ctest)
#------------------------------------------------------------------------------

# Unit tests for GL-free game logic, plus headless smoke runs of the real game.
# BUILD_TESTING (from include(CTest)) is forced off for phones, tablets and Apple TV.
if(BUILD_TESTING)
	function(bugdom_add_test_executable name)
		add_executable(${name} ${ARGN})
		target_include_directories(${name} PRIVATE ${GAME_GENERATED_INCLUDE_DIR} ${GAME_SRCDIR}/Headers)
		if(NOT SDL_STATIC)
			target_link_libraries(${name} PRIVATE SDL3::SDL3)
		else()
			target_link_libraries(${name} PRIVATE SDL3::SDL3-static)
		endif()
		if(NOT APPLE AND NOT WIN32)
			target_link_libraries(${name} PRIVATE m)
		endif()
		if(NOT MSVC)
			target_compile_options(${name} PRIVATE -Wall -Wextra -Wno-unknown-pragmas
				$<$<COMPILE_LANGUAGE:C>:-Werror=implicit-function-declaration>)
			if(SANITIZE)
				target_compile_options(${name} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
				target_link_options(${name} PRIVATE -fsanitize=address,undefined)
			endif()
		endif()
		if(WIN32)
			bugdom_copy_runtime_dlls(${name})		# make SDL3.dll findable when ctest runs the test
		endif()
	endfunction()

	function(bugdom_add_unit_test name)
		bugdom_add_test_executable(${name} ${ARGN})
		add_test(NAME ${name} COMMAND ${name})
	endfunction()

	bugdom_add_unit_test(TouchControlsTests
		${CMAKE_SOURCE_DIR}/Tests/TouchControlsTests.c
		${GAME_SRCDIR}/System/TouchControls.c)

	bugdom_add_unit_test(RendererMathTests
		${CMAKE_SOURCE_DIR}/Tests/RendererMathTests.c
		${GAME_SRCDIR}/QD3D/RendererMath.c)

	bugdom_add_unit_test(TypedInputTests
		${CMAKE_SOURCE_DIR}/Tests/TypedInputTests.c
		${GAME_SRCDIR}/System/TypedInput.c)

	# Android asset extraction, exercised on desktop against a fixture Data folder in a
	# scratch directory that AndroidBuildTests.py provides.
	bugdom_add_test_executable(AssetExtractionTests
		${CMAKE_SOURCE_DIR}/Tests/AssetExtractionTests.cpp
		${GAME_SRCDIR}/System/AssetExtract.cpp)
	target_link_libraries(AssetExtractionTests PRIVATE Pomme)	# for its fs:: shim

	find_package(Python3 COMPONENTS Interpreter QUIET)
	if(Python3_FOUND)
		# Android extraction/manifest/wrapper tooling, version metadata, and the release publisher.
		add_test(NAME android_assets_and_wrapper
			COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/Tests/AndroidBuildTests.py ${CMAKE_SOURCE_DIR}
				$<TARGET_FILE:AssetExtractionTests> ${CMAKE_COMMAND})
		add_test(NAME version_metadata
			COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/Tests/VersionMetadataTests.py ${CMAKE_SOURCE_DIR})
		add_test(NAME release_workflow
			COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/Tests/ReleaseWorkflowTests.py ${CMAKE_SOURCE_DIR})
	endif()

	# Headless startup/level/menu smoke runs (needs Python 3 and a software GL driver)
	if(Python3_FOUND AND NOT WIN32 AND NOT APPLE)
		add_test(NAME StartupSmokeTests
			COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/Tests/StartupSmokeTests.py $<TARGET_FILE:${GAME_TARGET}>)
		add_test(NAME StartupSmokeTestsTouch
			COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/Tests/StartupSmokeTests.py $<TARGET_FILE:${GAME_TARGET}>
				--touch --levels 0,5 --screens settings,paused)
		set_tests_properties(StartupSmokeTests StartupSmokeTestsTouch PROPERTIES LABELS smoke TIMEOUT 900)
	endif()
endif()
