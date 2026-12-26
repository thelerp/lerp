# Generates zero-MOC TypedSettingsSections.{h,cpp} (plain C++23 structs with Setting<T>
# members) from schema.json + defaults.json using CMake >= 3.19 JSON support.

if(NOT DEFINED SETTINGSCORE_SCHEMA_DIR OR SETTINGSCORE_SCHEMA_DIR STREQUAL "")
    message(FATAL_ERROR "GenerateTypedSettings.cmake: SETTINGSCORE_SCHEMA_DIR is not set")
endif()

set(_ts_schema_file "${SETTINGSCORE_SCHEMA_DIR}/schema.json")
set(_ts_defaults_file "${SETTINGSCORE_SCHEMA_DIR}/defaults.json")
foreach(_f IN ITEMS "${_ts_schema_file}" "${_ts_defaults_file}")
    if(NOT EXISTS "${_f}")
        message(FATAL_ERROR "GenerateTypedSettings.cmake: missing ${_f}")
    endif()
endforeach()

if(NOT DEFINED OUTPUT_HEADER OR OUTPUT_HEADER STREQUAL "")
    set(OUTPUT_HEADER "${CMAKE_CURRENT_BINARY_DIR}/TypedSettingsSections.h")
endif()
if(NOT DEFINED OUTPUT_SOURCE OR OUTPUT_SOURCE STREQUAL "")
    set(OUTPUT_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/TypedSettingsSections.cpp")
endif()

if(NOT CMAKE_SCRIPT_MODE_FILE)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${_ts_schema_file}" "${_ts_defaults_file}")
endif()

function(_typed_to_pascal_case input out_var)
    string(REGEX REPLACE "[^A-Za-z0-9]+" ";" _parts "${input}")
    set(_result "")
    foreach(_part IN LISTS _parts)
        if(_part STREQUAL "")
            continue()
        endif()
        string(SUBSTRING "${_part}" 0 1 _first)
        string(TOUPPER "${_first}" _first)
        string(SUBSTRING "${_part}" 1 -1 _rest)
        string(APPEND _result "${_first}${_rest}")
    endforeach()
    if(_result STREQUAL "")
        set(_result "Section")
    elseif(_result MATCHES "^[0-9]")
        set(_result "Section${_result}")
    endif()
    set(${out_var} "${_result}" PARENT_SCOPE)
endfunction()

function(_typed_escape_cpp input out_var)
    string(REPLACE "\\" "\\\\" _s "${input}")
    string(REPLACE "\"" "\\\"" _s "${_s}")
    string(REPLACE "\n" "\\n" _s "${_s}")
    string(REPLACE "\r" "\\r" _s "${_s}")
    string(REPLACE "\t" "\\t" _s "${_s}")
    set(${out_var} "${_s}" PARENT_SCOPE)
endfunction()

function(_typed_json_object_to_cpp json out_var)
    set(_path ${ARGN})
    set(_entries "")
    string(JSON _len ERROR_VARIABLE _err LENGTH "${json}" ${_path})
    if(NOT _err AND _len GREATER 0)
        math(EXPR _last "${_len} - 1")
        foreach(_i RANGE 0 ${_last})
            string(JSON _k ERROR_VARIABLE _err MEMBER "${json}" ${_path} ${_i})
            if(_err)
                continue()
            endif()
            _typed_escape_cpp("${_k}" _k_lit)
            string(JSON _vt ERROR_VARIABLE _err TYPE "${json}" ${_path} "${_k}")
            if(_err)
                continue()
            endif()
            set(_v_expr "QVariant{}")
            if(_vt STREQUAL "BOOLEAN")
                string(JSON _vv GET "${json}" ${_path} "${_k}")
                if(_vv MATCHES "^(ON|TRUE|true)$")
                    set(_v_expr "true")
                else()
                    set(_v_expr "false")
                endif()
            elseif(_vt STREQUAL "NUMBER")
                string(JSON _vv GET "${json}" ${_path} "${_k}")
                set(_v_expr "${_vv}")
            elseif(_vt STREQUAL "STRING")
                string(JSON _vv GET "${json}" ${_path} "${_k}")
                _typed_escape_cpp("${_vv}" _v_lit)
                set(_v_expr "QStringLiteral(\"${_v_lit}\")")
            elseif(_vt STREQUAL "OBJECT")
                _typed_json_object_to_cpp("${json}" _v_expr ${_path} "${_k}")
            endif()
            if(NOT _entries STREQUAL "")
                string(APPEND _entries ", ")
            endif()
            string(APPEND _entries "{QStringLiteral(\"${_k_lit}\"), ${_v_expr}}")
        endforeach()
    endif()
    set(${out_var} "QVariantMap{${_entries}}" PARENT_SCOPE)
endfunction()

function(_typed_write_if_changed path content)
    get_filename_component(_dir "${path}" DIRECTORY)
    if(NOT _dir STREQUAL "")
        file(MAKE_DIRECTORY "${_dir}")
    endif()
    if(EXISTS "${path}")
        file(READ "${path}" _existing)
        if(_existing STREQUAL content)
            return()
        endif()
    endif()
    file(WRITE "${path}" "${content}")
endfunction()

function(_collect_json_keys json skip_dotted out_list out_found)
    set(_path ${ARGN})
    set(_keys "${${out_list}}")
    set(_found FALSE)
    string(JSON _jtype ERROR_VARIABLE _err TYPE "${json}" ${_path})
    if(NOT _err AND _jtype STREQUAL "OBJECT")
        set(_found TRUE)
        string(JSON _len ERROR_VARIABLE _err LENGTH "${json}" ${_path})
        if(NOT _err AND _len GREATER 0)
            math(EXPR _last "${_len} - 1")
            foreach(_i RANGE 0 ${_last})
                string(JSON _k ERROR_VARIABLE _err MEMBER "${json}" ${_path} ${_i})
                if(NOT _err AND (NOT skip_dotted OR NOT _k MATCHES "\\."))
                    list(FIND _keys "${_k}" _pos)
                    if(_pos EQUAL -1)
                        list(APPEND _keys "${_k}")
                    endif()
                endif()
            endforeach()
        endif()
    endif()
    set(${out_list} "${_keys}" PARENT_SCOPE)
    set(${out_found} "${_found}" PARENT_SCOPE)
endfunction()

file(READ "${_ts_schema_file}" _ts_schema_json)
file(READ "${_ts_defaults_file}" _ts_defaults_json)

set(_ts_section_names "")
_collect_json_keys("${_ts_schema_json}" FALSE _ts_section_names _has_sections sections)
if(NOT _has_sections)
    message(FATAL_ERROR "GenerateTypedSettings.cmake: ${_ts_schema_file} missing top-level 'sections' object")
endif()

set(_ts_header_structs "")
set(_ts_source_impls "")
set(_ts_section_count 0)
set(_ts_key_count 0)

foreach(_sec_name IN LISTS _ts_section_names)
    math(EXPR _ts_section_count "${_ts_section_count} + 1")

    set(_keys "")
    _collect_json_keys("${_ts_defaults_json}" FALSE _keys _has_def_sec defaults "${_sec_name}")
    _collect_json_keys("${_ts_schema_json}" TRUE _keys _has_fields sections "${_sec_name}" fields)

    _typed_to_pascal_case("${_sec_name}" _sec_pascal)
    set(_struct_name "${_sec_pascal}SettingsSection")
    _typed_escape_cpp("${_sec_name}" _sec_lit)

    set(_members_decl "")
    set(_ctor_inits "")
    set(_stage_body "")
    set(_notify_body "")
    set(_key_idx 0)

    foreach(_key IN LISTS _keys)
        if(NOT _key MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
            continue()
        endif()
        math(EXPR _ts_key_count "${_ts_key_count} + 1")

        set(_schema_type "")
        set(_schema_items "")
        if(_has_fields)
            string(JSON _t ERROR_VARIABLE _e TYPE "${_ts_schema_json}" sections "${_sec_name}" fields "${_key}" type)
            if(NOT _e AND _t STREQUAL "STRING")
                string(JSON _schema_type ERROR_VARIABLE _e GET "${_ts_schema_json}" sections "${_sec_name}" fields "${_key}" type)
            endif()
            string(JSON _t ERROR_VARIABLE _e TYPE "${_ts_schema_json}" sections "${_sec_name}" fields "${_key}" items)
            if(NOT _e AND _t STREQUAL "STRING")
                string(JSON _schema_items ERROR_VARIABLE _e GET "${_ts_schema_json}" sections "${_sec_name}" fields "${_key}" items)
            endif()
        endif()

        set(_def_jtype "")
        set(_def_val "")
        if(_has_def_sec)
            string(JSON _dt ERROR_VARIABLE _e TYPE "${_ts_defaults_json}" defaults "${_sec_name}" "${_key}")
            if(NOT _e)
                set(_def_jtype "${_dt}")
                if(_def_jtype MATCHES "^(BOOLEAN|NUMBER|STRING)$")
                    string(JSON _def_val ERROR_VARIABLE _e GET "${_ts_defaults_json}" defaults "${_sec_name}" "${_key}")
                endif()
            endif()
        endif()

        set(_cpp_type "QVariant")
        set(_init_expr "QVariant{}")

        if(_schema_type MATCHES "^(bool|boolean)$" OR (_schema_type STREQUAL "" AND _def_jtype STREQUAL "BOOLEAN"))
            set(_cpp_type "bool")
            if(_def_jtype STREQUAL "BOOLEAN" AND _def_val MATCHES "^(ON|TRUE|true)$")
                set(_init_expr "true")
            else()
                set(_init_expr "false")
            endif()
        elseif(_schema_type STREQUAL "integer")
            set(_cpp_type "int")
            if(_def_jtype STREQUAL "NUMBER" AND NOT _def_val STREQUAL "")
                set(_init_expr "${_def_val}")
            else()
                set(_init_expr "0")
            endif()
        elseif(_schema_type STREQUAL "number" OR (_schema_type STREQUAL "" AND _def_jtype STREQUAL "NUMBER"))
            set(_cpp_type "double")
            if(_def_jtype STREQUAL "NUMBER" AND NOT _def_val STREQUAL "")
                set(_init_expr "${_def_val}")
            else()
                set(_init_expr "0.0")
            endif()
        elseif(_schema_type STREQUAL "string" OR (_schema_type STREQUAL "" AND _def_jtype STREQUAL "STRING"))
            set(_cpp_type "QString")
            if(_def_jtype STREQUAL "STRING" AND NOT _def_val STREQUAL "")
                _typed_escape_cpp("${_def_val}" _val_lit)
                set(_init_expr "QStringLiteral(\"${_val_lit}\")")
            else()
                set(_init_expr "QString{}")
            endif()
        elseif(_schema_type STREQUAL "array" OR (_schema_type STREQUAL "" AND _def_jtype STREQUAL "ARRAY"))
            set(_is_string_array FALSE)
            set(_str_elems "")
            if(_schema_items STREQUAL "string")
                set(_is_string_array TRUE)
            endif()
            if(_def_jtype STREQUAL "ARRAY")
                string(JSON _arr_len ERROR_VARIABLE _e LENGTH "${_ts_defaults_json}" defaults "${_sec_name}" "${_key}")
                if(NOT _e AND _arr_len GREATER 0)
                    set(_all_strings TRUE)
                    math(EXPR _arr_last "${_arr_len} - 1")
                    foreach(_aidx RANGE 0 ${_arr_last})
                        string(JSON _el_type ERROR_VARIABLE _e TYPE "${_ts_defaults_json}" defaults "${_sec_name}" "${_key}" ${_aidx})
                        if(_e OR NOT _el_type STREQUAL "STRING")
                            set(_all_strings FALSE)
                            break()
                        endif()
                        string(JSON _el_val ERROR_VARIABLE _e GET "${_ts_defaults_json}" defaults "${_sec_name}" "${_key}" ${_aidx})
                        _typed_escape_cpp("${_el_val}" _el_lit)
                        if(NOT _str_elems STREQUAL "")
                            string(APPEND _str_elems ", ")
                        endif()
                        string(APPEND _str_elems "QStringLiteral(\"${_el_lit}\")")
                    endforeach()
                    if(_all_strings)
                        set(_is_string_array TRUE)
                    elseif(NOT _schema_items STREQUAL "string")
                        set(_is_string_array FALSE)
                    endif()
                endif()
            endif()
            if(_is_string_array)
                set(_cpp_type "QStringList")
                set(_init_expr "QStringList{${_str_elems}}")
            else()
                set(_cpp_type "QVariantList")
                set(_init_expr "QVariantList{}")
            endif()
        elseif(_schema_type STREQUAL "object" OR (_schema_type STREQUAL "" AND _def_jtype STREQUAL "OBJECT"))
            set(_cpp_type "QVariantMap")
            if(_def_jtype STREQUAL "OBJECT")
                _typed_json_object_to_cpp("${_ts_defaults_json}" _init_expr defaults "${_sec_name}" "${_key}")
            else()
                set(_init_expr "QVariantMap{}")
            endif()
        endif()

        _typed_escape_cpp("${_key}" _key_lit)
        string(APPEND _members_decl "    Setting<${_cpp_type}> ${_key};\n")
        if(_ctor_inits STREQUAL "")
            string(APPEND _ctor_inits "    : ${_key}(owner, u\"${_sec_lit}\", u\"${_key_lit}\", ${_init_expr})\n")
        else()
            string(APPEND _ctor_inits "    , ${_key}(owner, u\"${_sec_lit}\", u\"${_key_lit}\", ${_init_expr})\n")
        endif()
        string(APPEND _stage_body
            "    if (const auto it = map.constFind(QStringLiteral(\"${_key_lit}\")); it != map.constEnd())\n"
            "        if (${_key}.stageFromVariant(it.value())) stagedRev[${_key_idx}] = ${_key}.revision();\n")
        string(APPEND _notify_body
            "        if (stagedRev[${_key_idx}] != 0 && ${_key}.revision() == stagedRev[${_key_idx}]) ${_key}.notifyObservers();\n")
        math(EXPR _key_idx "${_key_idx} + 1")
    endforeach()

    string(APPEND _ts_header_structs
"struct ${_struct_name}
{
${_members_decl}
    explicit ${_struct_name}(TypedSettings* owner = nullptr);
    void applyMap(const QVariantMap& map, bool notify = true);
};

")

    if(_key_idx GREATER 0)
        set(_apply_impl
"    std::uint64_t stagedRev[${_key_idx}]{};
${_stage_body}    if (notify) {
${_notify_body}    }
")
    else()
        set(_apply_impl "    Q_UNUSED(map);\n    Q_UNUSED(notify);\n")
    endif()

    string(APPEND _ts_source_impls
"${_struct_name}::${_struct_name}(TypedSettings* owner)
${_ctor_inits}{}

void ${_struct_name}::applyMap(const QVariantMap& map, bool notify)
{
${_apply_impl}}

")
endforeach()

set(_ts_header_content
"// Auto-generated from schema.json + defaults.json by GenerateTypedSettings.cmake. Do not edit.
#pragma once

#include \"Setting.hpp\"

namespace SettingsCore {

inline constexpr int kTypedSettingsSectionCount = ${_ts_section_count};
inline constexpr int kTypedSettingsKeyCount = ${_ts_key_count};

${_ts_header_structs}} // namespace SettingsCore
")

set(_ts_source_content
"// Auto-generated from schema.json + defaults.json by GenerateTypedSettings.cmake. Do not edit.
#include \"TypedSettingsSections.h\"

namespace SettingsCore {

${_ts_source_impls}} // namespace SettingsCore
")

_typed_write_if_changed("${OUTPUT_HEADER}" "${_ts_header_content}")
_typed_write_if_changed("${OUTPUT_SOURCE}" "${_ts_source_content}")
