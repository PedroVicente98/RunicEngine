#pragma once
/**************************************************************************/
/*  property_info.h                                                       */
/**************************************************************************/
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/object/property_info.h; rewritten in Runic types.
// Godot's PropertyInfo with its hints and usage flags: what the shading language and the material storage say of a
// shader parameter (its type, name, hint and usage) for an inspector. Its type is the shader value's (Godot's
// Variant::Type), its strings std::strings. Godot's Dictionary conversions, from_dict and the GDExtension constructor
// serve Godot's API and bindings, and are not taken. Contract: ARCHITECTURE.md.

#include "ShaderValue.hpp"

#include <cstdint>
#include <string>

namespace Runic::Renderer::Detail {

// See https://docs.godotengine.org/en/latest/classes/class_@globalscope.html#enum-globalscope-propertyhint.
enum PropertyHint {
    PROPERTY_HINT_NONE,
    PROPERTY_HINT_RANGE,
    PROPERTY_HINT_ENUM,
    PROPERTY_HINT_ENUM_SUGGESTION,
    PROPERTY_HINT_EXP_EASING,
    PROPERTY_HINT_LINK,
    PROPERTY_HINT_FLAGS,
    PROPERTY_HINT_LAYERS_2D_RENDER,
    PROPERTY_HINT_LAYERS_2D_PHYSICS,
    PROPERTY_HINT_LAYERS_2D_NAVIGATION,
    PROPERTY_HINT_LAYERS_3D_RENDER,
    PROPERTY_HINT_LAYERS_3D_PHYSICS,
    PROPERTY_HINT_LAYERS_3D_NAVIGATION,
    PROPERTY_HINT_FILE,
    PROPERTY_HINT_DIR,
    PROPERTY_HINT_GLOBAL_FILE,
    PROPERTY_HINT_GLOBAL_DIR,
    PROPERTY_HINT_RESOURCE_TYPE,
    PROPERTY_HINT_MULTILINE_TEXT,
    PROPERTY_HINT_EXPRESSION,
    PROPERTY_HINT_PLACEHOLDER_TEXT,
    PROPERTY_HINT_COLOR_NO_ALPHA,
    PROPERTY_HINT_OBJECT_ID,
    PROPERTY_HINT_TYPE_STRING,
    PROPERTY_HINT_NODE_PATH_TO_EDITED_NODE,
    PROPERTY_HINT_OBJECT_TOO_BIG,
    PROPERTY_HINT_NODE_PATH_VALID_TYPES,
    PROPERTY_HINT_SAVE_FILE,
    PROPERTY_HINT_GLOBAL_SAVE_FILE,
    PROPERTY_HINT_INT_IS_OBJECTID,
    PROPERTY_HINT_INT_IS_POINTER,
    PROPERTY_HINT_ARRAY_TYPE,
    PROPERTY_HINT_LOCALE_ID,
    PROPERTY_HINT_LOCALIZABLE_STRING,
    PROPERTY_HINT_NODE_TYPE,
    PROPERTY_HINT_HIDE_QUATERNION_EDIT,
    PROPERTY_HINT_PASSWORD,
    PROPERTY_HINT_LAYERS_AVOIDANCE,
    PROPERTY_HINT_DICTIONARY_TYPE,
    PROPERTY_HINT_TOOL_BUTTON,
    PROPERTY_HINT_ONESHOT,
    PROPERTY_HINT_NO_NODEPATH,
    PROPERTY_HINT_GROUP_ENABLE,
    PROPERTY_HINT_INPUT_NAME,
    PROPERTY_HINT_FILE_PATH,
    PROPERTY_HINT_AUDIO_BUS,
    PROPERTY_HINT_MAX,
};

// See https://docs.godotengine.org/en/latest/classes/class_@globalscope.html#enum-globalscope-propertyusageflags.
enum PropertyUsageFlags : std::uint32_t {
    PROPERTY_USAGE_NONE = 0,
    // 1 << 0
    PROPERTY_USAGE_STORAGE = 1 << 1,
    PROPERTY_USAGE_EDITOR = 1 << 2,
    PROPERTY_USAGE_INTERNAL = 1 << 3,
    PROPERTY_USAGE_CHECKABLE = 1 << 4,
    PROPERTY_USAGE_CHECKED = 1 << 5,
    PROPERTY_USAGE_GROUP = 1 << 6,
    PROPERTY_USAGE_CATEGORY = 1 << 7,
    PROPERTY_USAGE_SUBGROUP = 1 << 8,
    PROPERTY_USAGE_CLASS_IS_BITFIELD = 1 << 9,
    PROPERTY_USAGE_NO_INSTANCE_STATE = 1 << 10,
    PROPERTY_USAGE_RESTART_IF_CHANGED = 1 << 11,
    PROPERTY_USAGE_SCRIPT_VARIABLE = 1 << 12,
    PROPERTY_USAGE_STORE_IF_NULL = 1 << 13,
    PROPERTY_USAGE_UPDATE_ALL_IF_MODIFIED = 1 << 14,
    PROPERTY_USAGE_SCRIPT_DEFAULT_VALUE = 1 << 15,
    PROPERTY_USAGE_CLASS_IS_ENUM = 1 << 16,
    PROPERTY_USAGE_NIL_IS_VARIANT = 1 << 17,
    PROPERTY_USAGE_ARRAY = 1 << 18,
    PROPERTY_USAGE_ALWAYS_DUPLICATE = 1 << 19,
    PROPERTY_USAGE_NEVER_DUPLICATE = 1 << 20,
    PROPERTY_USAGE_HIGH_END_GFX = 1 << 21,
    PROPERTY_USAGE_NODE_PATH_FROM_SCENE_ROOT = 1 << 22,
    PROPERTY_USAGE_RESOURCE_NOT_PERSISTENT = 1 << 23,
    PROPERTY_USAGE_KEYING_INCREMENTS = 1 << 24,
    PROPERTY_USAGE_DEFERRED_SET_RESOURCE = 1 << 25,
    PROPERTY_USAGE_EDITOR_INSTANTIATE_OBJECT = 1 << 26,
    PROPERTY_USAGE_EDITOR_BASIC_SETTING = 1 << 27,
    PROPERTY_USAGE_READ_ONLY = 1 << 28,
    PROPERTY_USAGE_SECRET = 1 << 29,

    PROPERTY_USAGE_DEFAULT = PROPERTY_USAGE_STORAGE | PROPERTY_USAGE_EDITOR,
    PROPERTY_USAGE_NO_EDITOR = PROPERTY_USAGE_STORAGE,
};

struct PropertyInfo {
    ShaderValue::Type type = ShaderValue::NIL;
    std::string name;
    std::string className; // For classes
    PropertyHint hint = PROPERTY_HINT_NONE;
    std::string hintString;
    std::uint32_t usage = PROPERTY_USAGE_DEFAULT;

    PropertyInfo AddedUsage(std::uint32_t flags) const {
        PropertyInfo pi = *this;
        pi.usage |= flags;
        return pi;
    }

    PropertyInfo() = default;

    PropertyInfo(ShaderValue::Type propertyType, const std::string &propertyName,
                 PropertyHint propertyHint = PROPERTY_HINT_NONE, const std::string &propertyHintString = {},
                 std::uint32_t propertyUsage = PROPERTY_USAGE_DEFAULT, const std::string &propertyClassName = {})
        : type(propertyType), name(propertyName), hint(propertyHint), hintString(propertyHintString),
          usage(propertyUsage) {
        if (hint == PROPERTY_HINT_RESOURCE_TYPE) {
            className = hintString;
        } else {
            className = propertyClassName;
        }
    }

    explicit PropertyInfo(const std::string &propertyClassName)
        : type(ShaderValue::OBJECT), className(propertyClassName) {}

    bool operator==(const PropertyInfo &info) const {
        return ((type == info.type) && (name == info.name) && (className == info.className) && (hint == info.hint) &&
                (hintString == info.hintString) && (usage == info.usage));
    }

    bool operator<(const PropertyInfo &info) const { return name < info.name; }
};

} // namespace Runic::Renderer::Detail
