#
# FindSDL3.cmake
#
# Pomme calls find_package(SDL3). When SDL3 is built from the extern/SDL3
# submodule (add_subdirectory), the SDL3::SDL3 target already exists and no
# package config is installed, so report it as found. Otherwise fall back to
# the standard config-mode search (system or prebuilt SDL3 package).
#

if(TARGET SDL3::SDL3)
	set(SDL3_FOUND TRUE)
	return()
endif()

find_package(SDL3 CONFIG)
