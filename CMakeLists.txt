cmake_minimum_required(VERSION 3.20)
project(ViceASI VERSION 1.1.0 LANGUAGES CXX RC ASM_MASM)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "ViceASI is x64 only (configure with -A x64)")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
set(WARNINGS /W4 /WX /permissive- /EHsc /utf-8)
# One version source: project(VERSION) -> gen/version.h, read by proxy.rc and setup.rc.
configure_file(src/version.h.in "${CMAKE_CURRENT_BINARY_DIR}/gen/version.h" @ONLY)
include_directories("${CMAKE_CURRENT_BINARY_DIR}/gen")

# One DLL per exports/<name>.txt. The list drives the .def file, the assembly thunks
# and the name table the loader resolves against the real System32 DLL.
function(add_proxy name)
    set(gen "${CMAKE_CURRENT_BINARY_DIR}/gen/${name}")
    set(list "${CMAKE_CURRENT_SOURCE_DIR}/exports/${name}.txt")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${list}")
    file(STRINGS "${list}" lines REGEX "^[0-9]")

    set(def "LIBRARY ${name}\nEXPORTS\n")
    set(thunks "")
    set(names "")
    set(index 0)
    foreach(line IN LISTS lines)
        string(REGEX MATCH "^([0-9]+) (.+)$" _ "${line}")
        set(ordinal "${CMAKE_MATCH_1}")
        set(export "${CMAKE_MATCH_2}")
        if(export STREQUAL "-")
            string(APPEND def "    Thunk${index} @${ordinal} NONAME\n")
            string(APPEND names "MAKEINTRESOURCEA(${ordinal}),\n")
        else()
            # The linker wants the COM entry points PRIVATE and without an ordinal.
            if(export MATCHES "^Dll")
                string(APPEND def "    ${export}=Thunk${index} PRIVATE\n")
            else()
                string(APPEND def "    ${export}=Thunk${index} @${ordinal}\n")
            endif()
            string(APPEND names "\"${export}\",\n")
        endif()
        string(APPEND thunks "THUNK ${index}\n")
        math(EXPR index "${index} + 1")
    endforeach()

    file(CONFIGURE OUTPUT "${gen}/proxy.def" CONTENT "${def}")
    file(CONFIGURE OUTPUT "${gen}/exports.inc" CONTENT "${names}")
    file(CONFIGURE OUTPUT "${gen}/thunks.asm"
        CONTENT "EXPORT_COUNT EQU ${index}\ninclude thunk.inc\n${thunks}END\n")

    add_library(${name}_proxy SHARED src/loader.cpp src/proxy.rc "${gen}/thunks.asm" "${gen}/proxy.def")
    # Proxies go in their own folder so no build tool picks them up by accident.
    set_target_properties(${name}_proxy PROPERTIES
        OUTPUT_NAME ${name}
        RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_BINARY_DIR}/bin>"
        ARCHIVE_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_BINARY_DIR}/lib/${name}>")
    target_include_directories(${name}_proxy PRIVATE "${gen}")
    target_compile_definitions(${name}_proxy PRIVATE
        VICEASI_DLL=L"${name}.dll" VICEASI_VERSION="${PROJECT_VERSION}")
    target_compile_options(${name}_proxy PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${WARNINGS}>)
    set_source_files_properties("${gen}/thunks.asm" PROPERTIES
        INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/src"
        COMPILE_OPTIONS "/WX")
    target_link_options(${name}_proxy PRIVATE /WX)
endfunction()

add_proxy(dinput8)
add_proxy(winmm)
add_proxy(version)

# ---------------------------------------------------------------- setup
add_library(setup_core STATIC src/setup_core.cpp)
target_include_directories(setup_core PUBLIC src)
target_compile_options(setup_core PRIVATE ${WARNINGS})

add_executable(ViceASI-Setup WIN32 src/setup_gui.cpp src/setup.rc src/setup.manifest)
target_compile_options(ViceASI-Setup PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${WARNINGS}>)
target_compile_definitions(ViceASI-Setup PRIVATE VICEASI_VERSION="${PROJECT_VERSION}")
target_link_libraries(ViceASI-Setup PRIVATE setup_core user32 gdi32 gdiplus comdlg32 shell32 comctl32 ole32
    dwmapi uxtheme)
# setup.manifest states the UAC level itself. 0x800: the exe's own imports load from System32 only,
# so a winmm.dll or version.dll sitting next to it (a game folder, Downloads) is never picked up.
target_link_options(ViceASI-Setup PRIVATE /WX /MANIFESTUAC:NO /DEPENDENTLOADFLAG:0x800)

# ---------------------------------------------------------------- tests
enable_testing()

function(add_test_plugin name)
    add_library(${name} SHARED tests/test_plugin.cpp)
    set_target_properties(${name} PROPERTIES PREFIX "" SUFFIX ".asi")
    target_compile_options(${name} PRIVATE ${WARNINGS})
endfunction()

add_test_plugin(test_plugin)
add_test_plugin(plain_plugin)
target_compile_definitions(plain_plugin PRIVATE NO_INITIALIZE_ASI)

add_executable(viceasi_tests tests/viceasi_tests.cpp)
target_compile_options(viceasi_tests PRIVATE ${WARNINGS})
# Imports version.dll statically, so the version proxy is exercised the way a game loads it.
target_link_libraries(viceasi_tests PRIVATE version.lib dxguid.lib)

add_executable(setup_core_tests tests/setup_core_tests.cpp)
target_compile_options(setup_core_tests PRIVATE ${WARNINGS})
target_link_libraries(setup_core_tests PRIVATE setup_core)
target_compile_definitions(setup_core_tests PRIVATE VICEASI_FILE_VERSION=L"${PROJECT_VERSION}.0")
add_test(NAME setup_core_tests COMMAND setup_core_tests $<TARGET_FILE:dinput8_proxy>)
set_tests_properties(setup_core_tests PROPERTIES TIMEOUT 120)

foreach(scenario dinput8 winmm version ini nolog empty chainload)
    set(proxy ${scenario})
    if(scenario MATCHES "^(ini|nolog|empty|chainload)$")
        set(proxy dinput8)
    endif()
    # A second, different proxy is loaded too, to prove plugins still load only once.
    set(second dinput8)
    if(proxy STREQUAL "dinput8")
        set(second winmm)
    endif()
    add_test(NAME viceasi_tests_${scenario} COMMAND viceasi_tests ${scenario}
        $<TARGET_FILE:${proxy}_proxy> $<TARGET_FILE:${second}_proxy>
        $<TARGET_FILE:test_plugin> $<TARGET_FILE:plain_plugin>
        "${CMAKE_CURRENT_SOURCE_DIR}/exports/${proxy}.txt")
    set_tests_properties(viceasi_tests_${scenario} PROPERTIES TIMEOUT 60)
endforeach()
