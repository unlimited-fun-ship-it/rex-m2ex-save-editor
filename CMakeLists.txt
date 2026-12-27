cmake_minimum_required(VERSION 3.16)
project(save_editor VERSION 0.2.2 LANGUAGES CXX)

set(SAVEDIT_VERSION "${PROJECT_VERSION}" CACHE STRING "Editor version shown by --version and the update check")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(SAVEDIT_SOURCES
    src/app/main.cpp
    src/app/base64.cpp
    src/app/json_min.cpp
    src/app/web_ui.cpp
    src/app/update.cpp
    src/core/save_format.cpp
    src/core/stream.cpp
    src/core/checksum.cpp
    src/core/auto_data.cpp
    src/campaign/campaign.cpp
    src/campaign/campaign_v2.cpp
    src/campaign/world_m2.cpp
    src/campaign/data_files.cpp
    src/campaign/editions.cpp
    src/read/data_hash.cpp
    src/read/campaign_script.cpp
    src/read/lzo1x.cpp
    src/inspect/lowlevel.cpp
    src/read/save_sections.cpp
    src/read/diplomacy.cpp
    src/read/diplomacy_rex.cpp
    src/read/messages.cpp
)

# The REX world parser/edit writer lives in src/rex. Include whichever files
# exist so the list stays valid when building subsets; the edit adapter is only
# advertised when its .cpp is actually built.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/rex/world_rex.cpp)
    list(APPEND SAVEDIT_SOURCES src/rex/world_rex.cpp)
endif()
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/rex/world_rex_edit.cpp)
    list(APPEND SAVEDIT_SOURCES src/rex/world_rex_edit.cpp)
    set(SAVEDIT_HAS_REX_EDIT TRUE)
endif()
# Optional V3-metadata builder parsed from game data files.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/campaign/v3_metadata.cpp)
    list(APPEND SAVEDIT_SOURCES src/campaign/v3_metadata.cpp)
    set(SAVEDIT_HAS_V3_METADATA TRUE)
endif()

add_executable(save_editor_gui ${SAVEDIT_SOURCES})

target_include_directories(save_editor_gui PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/app
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core
    ${CMAKE_CURRENT_SOURCE_DIR}/src/campaign
    ${CMAKE_CURRENT_SOURCE_DIR}/src/rex
    ${CMAKE_CURRENT_SOURCE_DIR}/src/read
    ${CMAKE_CURRENT_SOURCE_DIR}/src/inspect
)

target_compile_definitions(save_editor_gui PRIVATE SAVEDIT_VERSION="${SAVEDIT_VERSION}")

if(SAVEDIT_HAS_REX_EDIT)
    target_compile_definitions(save_editor_gui PRIVATE SAVEDIT_HAS_WORLD_REX_EDIT=1)
endif()
if(SAVEDIT_HAS_V3_METADATA)
    target_compile_definitions(save_editor_gui PRIVATE SAVEDIT_HAS_V3_METADATA_BUILDER=1)
endif()

if(WIN32)
    target_link_libraries(save_editor_gui PRIVATE ws2_32)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(save_editor_gui PRIVATE Threads::Threads)
endif()
