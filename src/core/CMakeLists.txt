# Used by the CMakeLists.txt of the repository, for Windows, and by linux/CMakeLists.txt.
add_library(core STATIC geometry.cpp crop.cpp json.cpp identity.cpp feed_protocol.cpp bit_rate.cpp coarseness.cpp camera_format.cpp)
target_include_directories(core PUBLIC ..)
if(WIN32)
  target_sources(core PRIVATE frame_channel.cpp title_strip.cpp)
  target_link_libraries(core PUBLIC advapi32)
endif()
