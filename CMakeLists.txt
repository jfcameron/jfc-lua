# © Joseph Cameron - MIT License

cmake_minimum_required(VERSION 3.21 FATAL_ERROR)

project(jfclua
    VERSION 0.0
    DESCRIPTION "jfc lua: Lua embedded in c++ -- Luau, or Lua 5.1 on LuaJIT or the reference implementation -- with sandboxed environments, memory and time budgets, and values, functions and objects crossing both ways")

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/jfc-cmake/jfclib.cmake")

option(JFCLUA_BUILD_DEMO "Build the demo" OFF)
option(JFCLUA_BUILD_BENCH "Build the benchmark harness" OFF)
option(JFCLUA_BUILD_DOCS "Build documentation" OFF)
option(JFCLUA_BUILD_TESTS "Build unit tests" ${PROJECT_IS_TOP_LEVEL})

set(_jfc_lua_apple_device OFF)

if (CMAKE_SYSTEM_NAME MATCHES "^(iOS|tvOS|watchOS|visionOS)$")
    set(_jfc_lua_apple_device ON)
endif()

if (EMSCRIPTEN OR _jfc_lua_apple_device)
    set(_jfc_lua_default_backend "lua51")
else()
    set(_jfc_lua_default_backend "luajit")
endif()

set(JFC_LUA_BACKEND "${_jfc_lua_default_backend}" CACHE STRING
    "lua implementation to build against: luajit, lua51 or luau")
set_property(CACHE JFC_LUA_BACKEND PROPERTY STRINGS "luajit" "lua51" "luau")

if (NOT JFC_LUA_BACKEND MATCHES "^(luajit|lua51|luau)$")
    message(FATAL_ERROR
        "JFC_LUA_BACKEND is \"${JFC_LUA_BACKEND}\" but must be one of: luajit, lua51, luau")
endif()

if (EMSCRIPTEN AND JFC_LUA_BACKEND STREQUAL "luajit")
    message(FATAL_ERROR
        "JFC_LUA_BACKEND is \"luajit\", which has no WebAssembly target: LuaJIT's interpreter is "
        "machine code, and a page cannot write any to run. Under emscripten the backend is lua51.")
endif()

if (_jfc_lua_apple_device AND JFC_LUA_BACKEND STREQUAL "luajit")
    message(FATAL_ERROR
        "JFC_LUA_BACKEND is \"luajit\", which is unsafe on ${CMAKE_SYSTEM_NAME}: there LuaJIT has no JIT and unwinds "
        "its errors internally, so a lua error raised while jfc-lua's c++ frames hold objects skips their destructors. "
        "On ${CMAKE_SYSTEM_NAME} the backend is lua51, which is built as c++ and unwinds them.")
endif()

message(STATUS "jfc-lua: the lua backend is ${JFC_LUA_BACKEND}")

# the interface the backend speaks, whose half of the backend layer is built: Luau's, or Lua 5.1's, which LuaJIT and
# the reference implementation share
if (JFC_LUA_BACKEND STREQUAL "luau")
    set(_jfc_lua_dialect "luau")
else()
    set(_jfc_lua_dialect "lua51")
endif()

# given only to what tells the backends apart: the tests, the bench, and the one macro the dialects spell differently
if (JFC_LUA_BACKEND STREQUAL "luajit")
    set(_jfc_lua_backend_definition JFC_LUA_LUAJIT)
elseif (JFC_LUA_BACKEND STREQUAL "luau")
    set(_jfc_lua_backend_definition JFC_LUA_LUAU)
else()
    set(_jfc_lua_backend_definition "")
endif()

add_subdirectory(extern)

set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (MSVC)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/permissive->)
else()
    if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-pedantic>)
    endif()

    include(CheckCXXCompilerFlag)

    foreach (_strict_flag "-Werror=c++20-extensions" "-Werror=c++23-extensions")
        string(MAKE_C_IDENTIFIER "HAS${_strict_flag}" _strict_flag_symbol)

        check_cxx_compiler_flag("${_strict_flag}" ${_strict_flag_symbol})

        if (${_strict_flag_symbol})
            add_compile_options($<$<COMPILE_LANGUAGE:CXX>:${_strict_flag}>)
        endif()
    endforeach()
endif()

if (NOT TARGET jfclua)

    add_library(jfclua STATIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backend.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backend_${_jfc_lua_dialect}.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/coroutine.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/declarations.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/environment.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/exception.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/interpreter.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/path.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/reference.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/script.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/table_reader.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/table_view.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/typed_call.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/userdata_box.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/data_table.cpp)

    add_library(jfc::lua ALIAS jfclua)

    set_target_properties(jfclua PROPERTIES EXPORT_NAME lua)

    set_target_properties(jfclua PROPERTIES PREFIX "lib")

    jfc_generate_build_info()

    target_include_directories(jfclua
        PUBLIC
            "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
            "$<INSTALL_INTERFACE:include>"
        PRIVATE
            "${PROJECT_BINARY_DIR}/generated_include/"
            ${CMAKE_CURRENT_SOURCE_DIR}/src/include
        )

    target_compile_features(jfclua PUBLIC cxx_std_20)

    target_compile_definitions(jfclua PRIVATE ${_jfc_lua_backend_definition})

    if (MSVC)
        target_compile_options(jfclua PRIVATE /EHc-)
    endif()

    target_link_libraries(jfclua PUBLIC ${JFC_LUA_TARGET})

    # Luau's type checker, apart from the runtime: its analysis is large, and only what checks scripts needs it
    if (JFC_LUA_BACKEND STREQUAL "luau")
        add_library(jfclua_checker STATIC ${CMAKE_CURRENT_SOURCE_DIR}/src/checker.cpp)

        add_library(jfc::lua_checker ALIAS jfclua_checker)

        target_link_libraries(jfclua_checker PUBLIC jfclua PRIVATE Luau.Analysis)

        target_compile_features(jfclua_checker PUBLIC cxx_std_20)
    endif()

    # a prompt over an environment, apart from the runtime: only programs with a prompt need it
    add_library(jfclua_console STATIC ${CMAKE_CURRENT_SOURCE_DIR}/src/ext/console.cpp)

    add_library(jfc::lua_console ALIAS jfclua_console)

    set_target_properties(jfclua_console PROPERTIES EXPORT_NAME lua_console)

    target_link_libraries(jfclua_console PUBLIC jfclua)

    target_compile_features(jfclua_console PUBLIC cxx_std_20)

endif()

if (PROJECT_IS_TOP_LEVEL)
    include(GNUInstallDirs)
    include(CMakePackageConfigHelpers)

    install(TARGETS jfclua jfclua_console ${JFC_LUA_TARGET} ${JFC_LUA_PARTS}
        EXPORT jfclua-targets
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")

    install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
        FILES_MATCHING PATTERN "*.h")

    install(EXPORT jfclua-targets
        FILE jfclua-targets.cmake
        NAMESPACE jfc::
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/jfclua")

    write_basic_package_version_file(
        "${PROJECT_BINARY_DIR}/jfclua-config-version.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion)

    file(WRITE "${PROJECT_BINARY_DIR}/jfclua-config.cmake"
"include(\"\${CMAKE_CURRENT_LIST_DIR}/jfclua-targets.cmake\")
")

    install(FILES
        "${PROJECT_BINARY_DIR}/jfclua-config.cmake"
        "${PROJECT_BINARY_DIR}/jfclua-config-version.cmake"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/jfclua")
endif()

if (JFCLUA_BUILD_DEMO)
    add_subdirectory(demo)
endif()

if (JFCLUA_BUILD_BENCH)
    add_subdirectory(bench)
endif()

if (JFCLUA_BUILD_TESTS)
    add_subdirectory(test)
endif()

if (JFCLUA_BUILD_DOCS)
    jfc_generate_documentation_doxygen(
        README_PATH      README.md
        OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/docs

        INCLUDE_DIRECTORIES
            include/
    )
endif()

if (JFC_LUA_TARGET AND TARGET ${JFC_LUA_TARGET})
    add_dependencies(jfclua ${JFC_LUA_TARGET})
endif()
