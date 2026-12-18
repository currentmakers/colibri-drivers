# SPDX-License-Identifier: Apache-2.0
# Copyright CurrentMakers

cmake_minimum_required(VERSION 3.20.0)
set(EXTRA_CONF_FILE
	${CMAKE_CURRENT_LIST_DIR}/../common/common.conf
	${CMAKE_CURRENT_LIST_DIR}/rs485u.conf)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(colibri_rs485u)

target_sources(app PRIVATE
	src/main.c
	src/segment.c
	src/scan.c
	src/proto.c)
include(${CMAKE_CURRENT_LIST_DIR}/../common/firmware.cmake)

# -DRS485U_BENCH=ON: a small built-in scan table on port 1, for bench tests
# without an MCU module.
option(RS485U_BENCH "Built-in bench scan table" OFF)
if(RS485U_BENCH)
	target_compile_definitions(app PRIVATE RS485U_BENCH=1)
endif()
