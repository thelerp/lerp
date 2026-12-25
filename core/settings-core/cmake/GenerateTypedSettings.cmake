# Generates TypedSettingsSections.{h,cpp} (per-section Q_OBJECT proxies) from
# schema.json + defaults.json using CMake >= 3.19 JSON support.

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

function(_lerp_typed_to_pascal_case input out_var)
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

function(_lerp_typed_escape_cpp input out_var)
    string(REPLACE "\\" "\\\\" _s "${input}")
    string(REPLACE "\"" "\\\"" _s "${_s}")
    string(REPLACE "\n" "\\n" _s "${_s}")
    string(REPLACE "\r" "\\r" _s "${_s}")
    string(REPLACE "\t" "\\t" _s "${_s}")
    set(${out_var} "${_s}" PARENT_SCOPE)
endfunction()

function(_lerp_typed_write_if_changed path content)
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

function(_lerp_collect_json_keys json skip_dotted out_list out_found)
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
_lerp_collect_json_keys("${_ts_schema_json}" FALSE _ts_section_names _has_sections sections)
if(NOT _has_sections)
    message(FATAL_ERROR "GenerateTypedSettings.cmake: ${_ts_schema_file} missing top-level 'sections' object")
endif()

set(_ts_header_classes "")
set(_ts_source_impls "")
set(_ts_section_count 0)
set(_ts_key_count 0)

foreach(_sec_name IN LISTS _ts_section_names)
    math(EXPR _ts_section_count "${_ts_section_count} + 1")

    set(_keys "")
    _lerp_collect_json_keys("${_ts_defaults_json}" FALSE _keys _has_def_sec defaults "${_sec_name}")
    _lerp_collect_json_keys("${_ts_schema_json}" TRUE _keys _has_fields sections "${_sec_name}" fields)

    _lerp_typed_to_pascal_case("${_sec_name}" _sec_pascal)
    set(_class_name "${_sec_pascal}SettingsSection")
    _lerp_typed_escape_cpp("${_sec_name}" _sec_lit)

    set(_props_decl "")
    set(_getters_decl "")
    set(_signals_decl "")
    set(_members_decl "")
    set(_apply_body "")

    foreach(_key IN LISTS _keys)
        if(NOT _key MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
            continue()
        endif()
        math(EXPR _ts_key_count "${_ts_key_count} + 1")

        set(_schema_type "")
        set(_schema_min "")
        set(_schema_max "")
        if(_has_fields)
            string(JSON _t ERROR_VARIABLE _e TYPE "${_ts_schema_json}" sections "${_sec_name}" fields "${_key}" type)
            if(NOT _e AND _t STREQUAL "STRING")
                string(JSON _schema_type ERROR_VARIABLE _e GET "${_ts_schema_json}" sections "${_sec_name}" fields "${_key}" type)
            endif()
            string(JSON _t ERROR_VARIABLE _e TYPE "${_ts_schema_json}" sections "${_sec_name}" fields "${_key}" min)
            if(NOT _e AND _t STREQUAL "NUMBER")
                string(JSON _schema_min ERROR_VARIABLE _e GET "${_ts_schema_json}" sections "${_sec_name}" fields "${_key}" min)
            endif()
            string(JSON _t ERROR_VARIABLE _e TYPE "${_ts_schema_json}" sections "${_sec_name}" fields "${_key}" max)
            if(NOT _e AND _t STREQUAL "NUMBER")
                string(JSON _schema_max ERROR_VARIABLE _e GET "${_ts_schema_json}" sections "${_sec_name}" fields "${_key}" max)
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
        set(_member_init "")

        if(_schema_type MATCHES "^(bool|boolean)$" OR (_schema_type STREQUAL "" AND _def_jtype STREQUAL "BOOLEAN"))
            set(_cpp_type "bool")
            if(_def_jtype STREQUAL "BOOLEAN" AND _def_val MATCHES "^(ON|TRUE|true)$")
                set(_member_init " = true")
            else()
                set(_member_init " = false")
            endif()
        elseif(_schema_type STREQUAL "integer")
            set(_cpp_type "int")
            if(_def_jtype STREQUAL "NUMBER" AND NOT _def_val STREQUAL "")
                set(_member_init " = ${_def_val}")
            else()
                set(_member_init " = 0")
            endif()
        elseif(_schema_type STREQUAL "number" OR (_schema_type STREQUAL "" AND _def_jtype STREQUAL "NUMBER"))
            set(_is_double FALSE)
            if((_def_jtype STREQUAL "NUMBER" AND _def_val MATCHES "[.eE]")
               OR _schema_min MATCHES "[.eE]"
               OR _schema_max MATCHES "[.eE]"
               # Symmetric unit-interval ranges like [-1, 1] (e.g. mouseSens) are continuous doubles.
               OR (_schema_min MATCHES "^-" AND _schema_max MATCHES "^1(\\.0)?$"))
                set(_is_double TRUE)
            endif()
            if(_is_double)
                set(_cpp_type "double")
                if(_def_jtype STREQUAL "NUMBER" AND NOT _def_val STREQUAL "")
                    set(_member_init " = ${_def_val}")
                else()
                    set(_member_init " = 0.0")
                endif()
            else()
                set(_cpp_type "int")
                if(_def_jtype STREQUAL "NUMBER" AND NOT _def_val STREQUAL "")
                    set(_member_init " = ${_def_val}")
                else()
                    set(_member_init " = 0")
                endif()
            endif()
        elseif(_schema_type STREQUAL "string" OR (_schema_type STREQUAL "" AND _def_jtype STREQUAL "STRING"))
            set(_cpp_type "QString")
            if(_def_jtype STREQUAL "STRING" AND NOT _def_val STREQUAL "")
                _lerp_typed_escape_cpp("${_def_val}" _val_lit)
                set(_member_init " = QStringLiteral(\"${_val_lit}\")")
            endif()
        elseif(_schema_type STREQUAL "array" OR (_schema_type STREQUAL "" AND _def_jtype STREQUAL "ARRAY"))
            set(_is_string_array FALSE)
            set(_str_elems "")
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
                        _lerp_typed_escape_cpp("${_el_val}" _el_lit)
                        if(NOT _str_elems STREQUAL "")
                            string(APPEND _str_elems ", ")
                        endif()
                        string(APPEND _str_elems "QStringLiteral(\"${_el_lit}\")")
                    endforeach()
                    if(_all_strings)
                        set(_is_string_array TRUE)
                    endif()
                endif()
            endif()
            if(_is_string_array)
                set(_cpp_type "QStringList")
                set(_member_init "{${_str_elems}}")
            else()
                set(_cpp_type "QVariantList")
            endif()
        elseif(_schema_type STREQUAL "object" OR (_schema_type STREQUAL "" AND _def_jtype STREQUAL "OBJECT"))
            set(_cpp_type "QVariantMap")
        endif()

        _lerp_typed_escape_cpp("${_key}" _key_lit)
        string(APPEND _props_decl   "    Q_PROPERTY(${_cpp_type} ${_key} READ ${_key} NOTIFY ${_key}Changed)\n")
        string(APPEND _getters_decl "    ${_cpp_type} ${_key}() const { return m_${_key}; }\n")
        string(APPEND _signals_decl "    void ${_key}Changed();\n")
        string(APPEND _members_decl "    ${_cpp_type} m_${_key}${_member_init};\n")
        string(APPEND _apply_body
            "    syncField(map, QStringLiteral(\"${_key_lit}\"), m_${_key}, emitSignals, this, &${_class_name}::${_key}Changed);\n")
    endforeach()

    string(APPEND _ts_header_classes
"class ${_class_name} : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE(\"Owned by SettingsStore\")

${_props_decl}
public:
    explicit ${_class_name}(QObject *parent = nullptr);
    ~${_class_name}() override = default;

${_getters_decl}
    void applyMap(const QVariantMap &map, bool emitSignals = true);

signals:
${_signals_decl}
private:
${_members_decl}};

")

    string(APPEND _ts_source_impls
"${_class_name}::${_class_name}(QObject *parent)
    : QObject(parent)
{
    applyMap(Defaults::instance().section(QStringLiteral(\"${_sec_lit}\")), false);
}

void ${_class_name}::applyMap(const QVariantMap &map, bool emitSignals)
{
${_apply_body}}

")
endforeach()

set(_ts_header_content
"// Auto-generated from schema.json + defaults.json by GenerateTypedSettings.cmake. Do not edit.
#pragma once

#include \"LerpQmlCompat.h\"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

namespace SettingsCore {

inline constexpr int kTypedSettingsSectionCount = ${_ts_section_count};
inline constexpr int kTypedSettingsKeyCount = ${_ts_key_count};

${_ts_header_classes}} // namespace SettingsCore
")

set(_ts_source_content
"// Auto-generated from schema.json + defaults.json by GenerateTypedSettings.cmake. Do not edit.
#include \"TypedSettingsSections.h\"

#include \"Defaults.h\"

#include <QJsonValue>

#include <cmath>
#include <type_traits>
#include <utility>

namespace SettingsCore {
namespace {

template <typename T>
T fromVariant(const QVariant &v)
{
    if constexpr (std::is_same_v<T, bool>)
        return v.toBool();
    else if constexpr (std::is_same_v<T, int>)
        return static_cast<int>(std::llround(v.toDouble()));
    else if constexpr (std::is_same_v<T, double>)
        return v.toDouble();
    else if constexpr (std::is_same_v<T, QString>)
        return v.toString();
    else if constexpr (std::is_same_v<T, QStringList>) {
        if (v.typeId() == QMetaType::QStringList)
            return v.toStringList();
        const QVariantList list = v.toList();
        QStringList out;
        out.reserve(list.size());
        for (const QVariant &item : list)
            out.append(item.toString());
        return out;
    } else if constexpr (std::is_same_v<T, QVariantList>)
        return v.toList();
    else if constexpr (std::is_same_v<T, QVariantMap>)
        return v.toMap();
    else
        return v;
}

template <typename T>
bool valuesEqual(const T &a, const T &b)
{
    if constexpr (std::is_same_v<T, double>)
        return (std::isnan(a) && std::isnan(b)) || a == b;
    else if constexpr (std::is_same_v<T, QVariantList> || std::is_same_v<T, QVariantMap>
                       || std::is_same_v<T, QVariant>)
        return QJsonValue::fromVariant(a) == QJsonValue::fromVariant(b);
    else
        return a == b;
}

template <typename T, typename Obj>
void syncField(const QVariantMap &map, const QString &key, T &field,
               bool emitSignals, Obj *self, void (Obj::*sig)())
{
    const auto it = map.constFind(key);
    if (it == map.constEnd())
        return;
    T next = fromVariant<T>(it.value());
    if (!valuesEqual(field, next)) {
        field = std::move(next);
        if (emitSignals)
            (self->*sig)();
    }
}

} // namespace

${_ts_source_impls}} // namespace SettingsCore
")

_lerp_typed_write_if_changed("${OUTPUT_HEADER}" "${_ts_header_content}")
_lerp_typed_write_if_changed("${OUTPUT_SOURCE}" "${_ts_source_content}")
