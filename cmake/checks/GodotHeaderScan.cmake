# Godot header scan (RunicDocs › Godot-derived code: every derived file carries Godot's MIT header and its line of
# origin).
#
#   cmake -DROOT=<repository> -P GodotHeaderScan.cmake
#
# Fails when a file that says it derives from Godot (a line "// Runic: derived from Godot Engine") has no Godot license
# header, when a file with Godot's header has no line of origin, or when the header is not Godot's word for word: a
# border line, the Godot file's name padded to the border's width, Godot's notice, then the line of origin right after
# it. Only "#pragma once" (and a blank line) may come before the header.
cmake_minimum_required(VERSION 3.24)
if(NOT DEFINED ROOT)
    message(FATAL_ERROR "GodotHeaderScan: -DROOT=... is required")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/ScanCommon.cmake")

set(_header_border "/**************************************************************************/")
set(_header_name_width 76)
set(_header_read_limit 8192)
set(_header_origin "// Runic: derived from Godot Engine 4.8-stable (6b1d992),")
set(_header_marks "^// Runic: derived from Godot Engine|This file is part of:")
# Godot's notice after the file's name, as every Godot 4.8 file has it.
set(_header_notice [=[
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/
]=])
string(REPEAT "\\*" 74 _header_stars)
set(_header_prefix_regex "^(#pragma once\n\n?)?/${_header_stars}/\n(/\\*  [A-Za-z0-9_.]+ +\\*/)$")
set(_header_rule "RunicDocs › Godot-derived code: Godot's MIT header word for word, then the line of origin")

get_filename_component(ROOT "${ROOT}" ABSOLUTE)
runic_scan_files("${ROOT}" files "*.glsl")
set(errors "")
set(derived 0)
foreach(file IN LISTS files)
    file(STRINGS "${ROOT}/${file}" marks REGEX "${_header_marks}")
    if(NOT marks)
        continue()
    endif()
    math(EXPR derived "${derived} + 1")
    set(has_origin FALSE)
    set(has_notice FALSE)
    foreach(mark IN LISTS marks)
        if(mark MATCHES "^// Runic: derived from Godot Engine")
            set(has_origin TRUE)
        else()
            set(has_notice TRUE)
        endif()
    endforeach()
    if(NOT has_notice)
        list(APPEND errors "RUNIC: ${file}: derives from Godot but has no Godot license header (${_header_rule})")
        continue()
    endif()
    if(NOT has_origin)
        list(APPEND errors "RUNIC: ${file}: has Godot's license header but no line of origin (${_header_rule})")
        continue()
    endif()
    file(READ "${ROOT}/${file}" head LIMIT ${_header_read_limit})
    string(FIND "${head}" "\n${_header_border}\n${_header_notice}${_header_origin}" at)
    if(at EQUAL -1)
        list(APPEND errors
            "RUNIC: ${file}: Godot's license header is not whole, or the line of origin does not follow it (${_header_rule})")
        continue()
    endif()
    string(SUBSTRING "${head}" 0 ${at} before)
    if(NOT before MATCHES "${_header_prefix_regex}")
        list(APPEND errors
            "RUNIC: ${file}: the license header does not open with a border line and the Godot file's name (${_header_rule})")
        continue()
    endif()
    string(LENGTH "${CMAKE_MATCH_2}" name_width)
    if(NOT name_width EQUAL _header_name_width)
        list(APPEND errors
            "RUNIC: ${file}: the license header's name line is not padded to the border's width (${_header_rule})")
    endif()
endforeach()

if(errors)
    runic_scan_fail("${errors}")
endif()
message(STATUS "RUNIC: Godot header scan passed (${derived} derived files)")
