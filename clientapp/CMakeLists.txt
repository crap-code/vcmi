set(clientapp_SRCS
		StdInc.cpp
		EntryPoint.cpp
)

set(clientapp_HEADERS
		StdInc.h
)

if(IOS)
	set(clientapp_SRCS ${clientapp_SRCS}
		CFocusableHelper.cpp
		ios/GameChatKeyboardHandler.m
		ios/main.m
		ios/startSDL.mm
	)
	set(clientapp_HEADERS ${clientapp_HEADERS}
		CFocusableHelper.h
		ios/GameChatKeyboardHandler.h
		ios/startSDL.h
	)
endif()

assign_source_group(${clientapp_SRCS} ${clientapp_HEADERS})

if(ANDROID)
	add_library(vcmiclient OBJECT ${clientapp_SRCS} ${clientapp_HEADERS})
	# ffmpeg requires -Bsymbolic on 64-bit Android for assembler functions to compile
	if(ANDROID_ABI STREQUAL "arm64-v8a" OR ANDROID_ABI STREQUAL "x86_64")
		target_link_options(vcmiclient PUBLIC -Wl,-Bsymbolic)
	endif()
else()
	add_executable(vcmiclient ${clientapp_SRCS} ${clientapp_HEADERS})
	if(USING_CONAN)
		vcmi_copy_conan_runtime_deps(vcmiclient)
	endif()
endif()

target_link_libraries(vcmiclient PRIVATE vcmiclientcommon)

# this executable provides the entry point, so it talks to SDL directly. the lookup is
# repeated here because imported targets are scoped to the directory that creates them.
if(ENABLE_SDL3)
	find_package(SDL3 REQUIRED)
	target_link_libraries(vcmiclient PRIVATE ${SDL3_CORE_TARGET})
	target_compile_definitions(vcmiclient PRIVATE VCMI_SDL3)
else()
	find_package(SDL2 REQUIRED)
	target_link_libraries(vcmiclient PRIVATE SDL2::SDL2)
endif()

if(NOT ANDROID AND ENABLE_SINGLE_APP_BUILD AND ENABLE_LAUNCHER)
	target_link_libraries(vcmiclient PRIVATE vcmilauncher)
endif()

if(NOT ANDROID AND ENABLE_SINGLE_APP_BUILD AND ENABLE_EDITOR)
	target_link_libraries(vcmiclient PRIVATE vcmieditor)
endif()

target_include_directories(vcmiclient
	PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
)

if(WIN32)
	set(VCMI_FILE_DESCRIPTION "VCMI Client")
	set(VCMI_ORIGINAL_FILENAME "VCMI_client.exe")
	set(VCMI_ICON_RESOURCE "IDI_ICON1 ICON \"${CMAKE_CURRENT_SOURCE_DIR}/icons/vcmi.ico\"")
	set(client_VERSIONINFO_RC "${CMAKE_CURRENT_BINARY_DIR}/VCMI_client_versioninfo.rc")
	configure_file("${CMAKE_SOURCE_DIR}/win/WindowsFileInfo.rc.in" "${client_VERSIONINFO_RC}" @ONLY)
	target_sources(vcmiclient PRIVATE "${client_VERSIONINFO_RC}")
	set_target_properties(vcmiclient
		PROPERTIES
			OUTPUT_NAME "VCMI_client"
			PROJECT_LABEL "VCMI_client"
	)
	set_property(DIRECTORY ${CMAKE_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT vcmiclient)
	if(NOT ENABLE_DEBUG_CONSOLE)
		set_target_properties(vcmiclient PROPERTIES WIN32_EXECUTABLE)
		# SDL3 emits the WinMain entry point from SDL_main.h, so there is no
		# equivalent of SDL2main to link against
		if(NOT ENABLE_SDL3)
			target_link_libraries(vcmiclient SDL2::SDL2main)
		endif()
	endif()
	target_compile_definitions(vcmiclient PRIVATE WINDOWS_IGNORE_PACKING_MISMATCH)
elseif(IOS)
	set_target_properties(vcmiclient PROPERTIES
		MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_LIST_DIR}/ios/Info.plist"
		XCODE_ATTRIBUTE_LD_RUNPATH_SEARCH_PATHS "@executable_path/Frameworks"
		XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "$(CODE_SIGNING_ALLOWED_FOR_APPS)"
		XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon
	)

	foreach(XCODE_RESOURCE LaunchScreen.storyboard Images.xcassets Settings.bundle vcmi_logo.png)
		set(XCODE_RESOURCE_PATH ios/${XCODE_RESOURCE})
		target_sources(vcmiclient PRIVATE ${XCODE_RESOURCE_PATH})
		set_source_files_properties(${XCODE_RESOURCE_PATH} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)

		# workaround to prevent CMAKE_SKIP_PRECOMPILE_HEADERS being added as compile flag
		if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.22.0" AND CMAKE_VERSION VERSION_LESS "3.25.0")
			set_source_files_properties(${XCODE_RESOURCE_PATH} PROPERTIES LANGUAGE CXX)
		endif()
	endforeach()

	set(CMAKE_EXE_LINKER_FLAGS "-Wl,-e,_client_main")
endif()

vcmi_set_output_dir(vcmiclient "")
enable_pch(vcmiclient)

if(IOS)
	add_custom_command(TARGET vcmiclient POST_BUILD
		COMMAND ios/set_build_version.sh "$<TARGET_BUNDLE_CONTENT_DIR:vcmiclient>"
		COMMAND ${CMAKE_COMMAND} --install "${CMAKE_BINARY_DIR}" --component "${CMAKE_INSTALL_DEFAULT_COMPONENT_NAME}" --config "$<CONFIG>" --prefix "$<TARGET_BUNDLE_CONTENT_DIR:vcmiclient>"
		COMMAND ios/rpath_remove_symlinks.sh
		COMMAND ios/codesign.sh
		WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
	)
	install(TARGETS vcmiclient DESTINATION Payload COMPONENT app) # for ipa generation with cpack
elseif(SWITCH)
	# Threads get a 4 MiB stack instead of libnx's 128 KiB, see switch_threads.c. In the
	# executable, not in vcmiMain, so the wrapper is linked whatever the archive order.
	target_sources(vcmiclient PRIVATE "${CMAKE_SOURCE_DIR}/switch/compat/switch_threads.c")
	target_link_options(vcmiclient PRIVATE "-Wl,--wrap=pthread_create")
	# Records what makes the heap grow, for the log, see switch_heap.c
	target_sources(vcmiclient PRIVATE "${CMAKE_SOURCE_DIR}/switch/compat/switch_heap.c")
	target_link_options(vcmiclient PRIVATE "-Wl,--wrap=_sbrk_r")
	# Keeps large aligned blocks (GPU staging buffers, thread stacks) for reuse, see switch_large_blocks.c
	target_sources(vcmiclient PRIVATE "${CMAKE_SOURCE_DIR}/switch/compat/switch_large_blocks.c")
	target_link_options(vcmiclient PRIVATE "-Wl,--wrap=_memalign_r" "-Wl,--wrap=_free_r")
	# Reads emulated pipes with recv(), see switch_net_stubs.c
	target_link_options(vcmiclient PRIVATE "-Wl,--wrap=read")

	# Package the Switch homebrew NRO. The bundled engine data (config, the built-in
	# VCMI mod and scripts) is staged into a romfs directory, NACP metadata is generated
	# and elf2nro produces vcmiclient.nro next to the linked .elf.
	# (The player's Heroes III data lives on the SD card at sdmc:/switch/vcmi, not in romfs.)
	set(switchRomfsDir "${CMAKE_BINARY_DIR}/romfs")
	set(switchNacp "${CMAKE_BINARY_DIR}/vcmiclient.nacp")
	if(EXISTS "${CMAKE_SOURCE_DIR}/switch/icon.jpg")
		set(switchIcon "${CMAKE_SOURCE_DIR}/switch/icon.jpg")
	else()
		set(switchIcon "${NX_DEFAULT_ICON}")
	endif()

	add_custom_command(TARGET vcmiclient POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E rm -rf "${switchRomfsDir}"
		COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/config" "${switchRomfsDir}/config"
		COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/Mods"   "${switchRomfsDir}/Mods"
		COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/scripts" "${switchRomfsDir}/scripts"
		COMMAND ${NX_NACPTOOL_EXE} --create "VCMI" "VCMI Team, naga" "${VCMI_VERSION_STRING}" "${switchNacp}"
		COMMAND ${NX_ELF2NRO_EXE} "$<TARGET_FILE:vcmiclient>" "$<TARGET_FILE_DIR:vcmiclient>/vcmiclient.nro"
			"--icon=${switchIcon}" "--nacp=${switchNacp}" "--romfsdir=${switchRomfsDir}"
		WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
		COMMENT "Creating vcmiclient.nro (NACP + romfs + elf2nro)"
		VERBATIM
	)
elseif(NOT ANDROID)
	install(TARGETS vcmiclient DESTINATION ${BIN_DIR})
endif()

#install icons and desktop file on Linux
if(NOT WIN32 AND NOT APPLE AND NOT ANDROID AND NOT SWITCH)
	foreach(iconSize 16 22 32 48 64 128 256 512 1024 2048)
		install(FILES "icons/vcmiclient.${iconSize}x${iconSize}.png"
			DESTINATION "share/icons/hicolor/${iconSize}x${iconSize}/apps"
			RENAME vcmiclient.png
		)
	endforeach()

	install(FILES icons/vcmiclient.svg
		DESTINATION share/icons/hicolor/scalable/apps
		RENAME vcmiclient.svg
	)
	install(FILES icons/vcmiclient.desktop
		DESTINATION share/applications
	)
endif()
