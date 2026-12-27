cmake_minimum_required(VERSION 3.21)

# DYNAMIC OS SYSTEM
# Must occur before project() to intercept compiler setup
if(CMAKE_HOST_WIN32 AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    if(DEFINED ENV{VCPKG_ROOT})
        set(CMAKE_TOOLCHAIN_FILE "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake" CACHE FILEPATH "Vcpkg Toolchain")
    elseif(EXISTS "C:/vcpkg/scripts/buildsystems/vcpkg.cmake")
        set(CMAKE_TOOLCHAIN_FILE "C:/vcpkg/scripts/buildsystems/vcpkg.cmake" CACHE FILEPATH "Vcpkg Toolchain")
    else()
        message(WARNING "Windows detected but VCPKG_ROOT environment variable is not set. Compilation may fail.")
    endif()
endif()

project(Kenoporos VERSION 0.1.0 LANGUAGES C)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

#find_package(SDL2 REQUIRED)
find_package(Lua 5.3 REQUIRED)

#if(WIN32)
#    find_package(SDL2_image CONFIG REQUIRED)
#    find_package(SDL2_ttf CONFIG REQUIRED)
#    find_package(SDL2_mixer CONFIG REQUIRED)
#endif()

option(ENABLE_AUDIO "Compile with sound and music support" ON)

set(SRC_CORE
    ecs_globals.c
    ecs_loaders.c
    cJSON.c
    lua_bindings.c
    state_combat.c
    state_nav.c
    state_hq.c
    main.c
    esc_menu.c
    keybinds.c
)

if(ENABLE_AUDIO)
    list(APPEND SRC_CORE audio_engine.c)
endif()



# Graphical Build

#add_executable(Kenoporos_Graphical WIN32 ${SRC_CORE} ui_sdl2.c)
#
#if(WIN32)
#    target_link_libraries(Kenoporos_Graphical PRIVATE
#        ${SDL2_LIBRARIES}
#        SDL2_image::SDL2_image
#        SDL2_ttf::SDL2_ttf
#        SDL2_mixer::SDL2_mixer
#        ${LUA_LIBRARIES}
#    )
#else()
#    target_link_libraries(Kenoporos_Graphical PRIVATE
#        ${SDL2_LIBRARIES}
#        SDL2_image
#        SDL2_ttf
#        SDL2_mixer
#        ${LUA_LIBRARIES}
#    )
#endif()

#target_include_directories(Kenoporos_Graphical PRIVATE ${SDL2_INCLUDE_DIRS} ${LUA_INCLUDE_DIR})
#target_compile_definitions(Kenoporos_Graphical PRIVATE USE_SDL)

# Terminal Build
add_executable(Kenoporos_Terminal ${SRC_CORE})
target_link_libraries(Kenoporos_Terminal PRIVATE ${LUA_LIBRARIES})
if(UNIX AND NOT WIN32 AND NOT CMAKE_C_COMPILER MATCHES "mingw")
    target_link_libraries(Kenoporos_Terminal PRIVATE pthread m dl)
endif()
target_include_directories(Kenoporos_Terminal PRIVATE ${LUA_INCLUDE_DIR})
target_compile_definitions(Kenoporos_Terminal PRIVATE USE_TERMINAL)

if(NOT ENABLE_AUDIO)
    target_compile_definitions(Kenoporos_Terminal PRIVATE NO_AUDIO)
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Release")
    target_compile_options(Kenoporos_Terminal PRIVATE
        -Os
        -ffunction-sections
        -fdata-sections
        "-ffile-prefix-map=$ENV{HOME}=."
        "-ffile-prefix-map=${CMAKE_SOURCE_DIR}=."
        "-ffile-prefix-map=${CMAKE_BINARY_DIR}=."
    )
    target_link_options(Kenoporos_Terminal PRIVATE
        -s
        -Wl,--gc-sections
        -Wl,--no-insert-timestamp
    )
endif()

if(WIN32 OR MINGW OR CMAKE_C_COMPILER MATCHES "mingw")
    target_link_libraries(Kenoporos_Terminal PRIVATE shell32)
    target_link_options(Kenoporos_Terminal PRIVATE -static-libgcc)
endif()

# Asset Management & DLL Bundling
if(WIN32)
    add_custom_command(TARGET Kenoporos_Terminal POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E $<IF:$<BOOL:$<TARGET_RUNTIME_DLLS:Kenoporos_Terminal>>,copy_if_different,true>
            $<TARGET_RUNTIME_DLLS:Kenoporos_Terminal>
            $<$<BOOL:$<TARGET_RUNTIME_DLLS:Kenoporos_Terminal>>:$<TARGET_FILE_DIR:Kenoporos_Terminal>>
        COMMAND_EXPAND_LISTS
    )
endif()

macro(copy_assets target_name)
    add_custom_command(TARGET ${target_name} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/data $<TARGET_FILE_DIR:${target_name}>/data
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/mods $<TARGET_FILE_DIR:${target_name}>/mods
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/config.json $<TARGET_FILE_DIR:${target_name}>/config.json
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/user_load_order.json $<TARGET_FILE_DIR:${target_name}>/user_load_order.json
    )
endmacro()

#copy_assets(Kenoporos_Graphical)
copy_assets(Kenoporos_Terminal)

# Release Packaging (`make release`)

if(WIN32 OR MINGW OR CMAKE_C_COMPILER MATCHES "mingw")
    set(RELEASE_PLATFORM "win64")
elseif(APPLE)
    set(RELEASE_PLATFORM "macos")
else()
    set(RELEASE_PLATFORM "linux")
endif()

if(ENABLE_AUDIO)
    set(RELEASE_NAME "Kenoporos-v${PROJECT_VERSION}-${RELEASE_PLATFORM}")
else()
    set(RELEASE_NAME "Kenoporos-v${PROJECT_VERSION}-${RELEASE_PLATFORM}-noaudio")
endif()
set(STAGE_ROOT "${CMAKE_BINARY_DIR}/release_staging")
set(STAGE_DIR "${STAGE_ROOT}/${RELEASE_NAME}")
set(RELEASE_ZIP "${CMAKE_BINARY_DIR}/${RELEASE_NAME}.zip")

set(RELEASE_CMDS
    COMMAND ${CMAKE_COMMAND} -E rm -rf "${STAGE_ROOT}" "${RELEASE_ZIP}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${STAGE_DIR}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${STAGE_DIR}/mods"
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:Kenoporos_Terminal>" "${STAGE_DIR}/"
)

if(WIN32)
    list(APPEND RELEASE_CMDS
        COMMAND ${CMAKE_COMMAND} -E $<IF:$<BOOL:$<TARGET_RUNTIME_DLLS:Kenoporos_Terminal>>,copy_if_different,true>
            $<TARGET_RUNTIME_DLLS:Kenoporos_Terminal>
            $<$<BOOL:$<TARGET_RUNTIME_DLLS:Kenoporos_Terminal>>:${STAGE_DIR}>
    )
endif()

set(RELEASE_STRIP "${CMAKE_STRIP}")
if(CMAKE_HOST_UNIX AND (WIN32 OR MINGW OR CMAKE_C_COMPILER MATCHES "mingw"))
    find_program(MINGW_STRIP x86_64-w64-mingw32-strip)
    set(RELEASE_STRIP "${MINGW_STRIP}")
endif()
if(RELEASE_STRIP AND NOT CMAKE_BUILD_TYPE STREQUAL "Release")
    list(APPEND RELEASE_CMDS
        COMMAND "${RELEASE_STRIP}" --strip-all "${STAGE_DIR}/$<TARGET_FILE_NAME:Kenoporos_Terminal>"
    )
endif()

foreach(ASSET_FILE config.json README.md CREDITS.md LICENSE Play_Kenoporos.bat)
    if(EXISTS "${CMAKE_SOURCE_DIR}/${ASSET_FILE}")
        list(APPEND RELEASE_CMDS
            COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_SOURCE_DIR}/${ASSET_FILE}" "${STAGE_DIR}/"
        )
    endif()
endforeach()

foreach(ASSET_DIR data scripts)
    if(EXISTS "${CMAKE_SOURCE_DIR}/${ASSET_DIR}")
        list(APPEND RELEASE_CMDS
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/${ASSET_DIR}" "${STAGE_DIR}/${ASSET_DIR}"
        )
    endif()
endforeach()

if(NOT ENABLE_AUDIO)
    list(APPEND RELEASE_CMDS
        COMMAND ${CMAKE_COMMAND} -E rm -rf "${STAGE_DIR}/data/audio"
    )
endif()

list(APPEND RELEASE_CMDS
    COMMAND ${CMAKE_COMMAND} -E chdir "${STAGE_ROOT}"
        ${CMAKE_COMMAND} -E tar cf "${RELEASE_ZIP}" --format=zip "${RELEASE_NAME}"
)

add_custom_target(release
    ${RELEASE_CMDS}
    DEPENDS Kenoporos_Terminal
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
    COMMENT "Packaging release archive: ${RELEASE_ZIP}"
    COMMAND_EXPAND_LISTS
    VERBATIM
)