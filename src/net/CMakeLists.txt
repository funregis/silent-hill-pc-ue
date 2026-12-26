# SPDX-License-Identifier: GPL-3.0-or-later
#
# sh_net: the multiplayer network (docs/coop/architecture.md). The protocol and LAN discovery are always built; the
# WebRTC transport, the signaling sockets, the room key and the session need libdatachannel and Mbed TLS
# (cmake/coop_net.cmake) and are stubs without them.
find_package(Threads REQUIRED)
add_library(sh_net STATIC
    protocol/wire.cpp
    protocol/messages.cpp
    protocol/mod_files.cpp
    discovery/lan_discovery.cpp
    discovery/stun_ping.cpp
    transport/peer_link.cpp
    signaling/signal_socket.cpp)
target_compile_features(sh_net PUBLIC cxx_std_20)
target_include_directories(sh_net PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(sh_net PUBLIC sh_common Threads::Threads)
if(WIN32)
    target_link_libraries(sh_net PRIVATE ws2_32 crypt32)
endif()
if(SH_HAVE_DATACHANNEL)
    target_sources(sh_net PRIVATE crypto/room_key.cpp session/net_session.cpp)
    target_compile_definitions(sh_net PUBLIC SH_HAVE_DATACHANNEL=1)
    target_link_libraries(sh_net PRIVATE LibDataChannel::LibDataChannelStatic PUBLIC MbedTLS::MbedTLS)
else()
    target_sources(sh_net PRIVATE session/net_session_none.cpp)
    target_compile_definitions(sh_net PUBLIC SH_HAVE_DATACHANNEL=0)
endif()
if(NOT MSVC)
    target_compile_options(sh_net PRIVATE -Wall -Wextra -Wpedantic)
endif()
set_target_properties(sh_net PROPERTIES POSITION_INDEPENDENT_CODE ON)
