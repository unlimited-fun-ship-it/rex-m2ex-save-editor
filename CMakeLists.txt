cmake_minimum_required(VERSION 3.16)
project(save_editor LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(save_editor_gui
    main.cpp
    base64.cpp
    json_min.cpp
    web_ui.cpp
    save_format.cpp
    editions.cpp
    stream.cpp
    checksum.cpp
    data_hash.cpp
    lowlevel.cpp
    save_sections.cpp
    diplomacy.cpp
    diplomacy_rex.cpp
    messages.cpp
    campaign.cpp
    campaign_v2.cpp
    world_m2.cpp
    auto_data.cpp
    data_files.cpp
    lzo1x.cpp
    campaign_script.cpp
)

# The REX world parser/edit writer lands in separate files (world_rex.*).
# Include whichever exist so this list stays valid while the parser is being
# written in parallel and automatically becomes part of the binary once it
# exists. The edit adapter is only advertised when its .cpp is actually built,
# so main.cpp can never reference an undefined apply_rex_edit_json.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/world_rex.cpp)
    target_sources(save_editor_gui PRIVATE world_rex.cpp)
endif()
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/world_rex_edit.cpp)
    target_sources(save_editor_gui PRIVATE world_rex_edit.cpp)
    target_compile_definitions(save_editor_gui PRIVATE SAVEDIT_HAS_WORLD_REX_EDIT=1)
endif()

# Optional shared V3-metadata builder from the data workstream (offices + role
# overlay parsed from the game's data files). Only advertised when its .cpp is
# actually built, so main.cpp never references an undefined symbol.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/v3_metadata.cpp)
    target_sources(save_editor_gui PRIVATE v3_metadata.cpp)
    target_compile_definitions(save_editor_gui PRIVATE SAVEDIT_HAS_V3_METADATA_BUILDER=1)
endif()

if(WIN32)
    target_link_libraries(save_editor_gui PRIVATE ws2_32)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(save_editor_gui PRIVATE Threads::Threads)
endif()
