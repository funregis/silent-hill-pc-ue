# SPDX-License-Identifier: GPL-3.0-or-later
#
# sh_coop: the rules of a multiplayer session from gamedata/config/coop.json, the partner's body between the states
# his game sends and the camera of a watched player (docs/coop/architecture.md). The host that applies them to the
# running game is src/features/coop.
add_library(sh_coop STATIC coop_api.cpp coop_link.cpp coop_rules.cpp coop_pace.cpp remote_body.cpp comms_link.cpp
    shared_view.cpp split_screen.cpp)
target_compile_features(sh_coop PUBLIC cxx_std_20)
target_include_directories(sh_coop PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(sh_coop PUBLIC sh_common)
if(NOT MSVC)
    target_compile_options(sh_coop PRIVATE -Wall -Wextra -Wpedantic)
endif()
set_target_properties(sh_coop PROPERTIES POSITION_INDEPENDENT_CODE ON)
