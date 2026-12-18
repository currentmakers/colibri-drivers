# SPDX-License-Identifier: Apache-2.0
# Copyright CurrentMakers

cmake_minimum_required(VERSION 3.20.0)
set(EXTRA_CONF_FILE ${CMAKE_CURRENT_LIST_DIR}/../common/common.conf)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(colibri_pid1)

target_sources(app PRIVATE
	src/main.c
	src/rtd.c
	src/dac.c
	../common/pid.c)
include(${CMAKE_CURRENT_LIST_DIR}/../common/firmware.cmake)
