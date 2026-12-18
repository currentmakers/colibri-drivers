# SPDX-License-Identifier: Apache-2.0
# Copyright CurrentMakers
#
# Shared by the co-processor applications: the register file and the
# protocol headers in ../../include.
target_sources(app PRIVATE
	${CMAKE_CURRENT_LIST_DIR}/registers.c
	${CMAKE_CURRENT_LIST_DIR}/watchdog.c)
target_include_directories(app PRIVATE
	${CMAKE_CURRENT_LIST_DIR}
	${CMAKE_CURRENT_LIST_DIR}/../../include)
