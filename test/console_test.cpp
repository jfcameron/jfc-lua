// © Joseph Cameron - MIT License

#include <jfc/catch.hpp>

#include <jfc/lua.h>
#include <jfc/lua/ext/console.h>

#include <optional>
#include <string>
#include <vector>

using namespace jfc::lua;

namespace {
    struct prompt final {
        interpreter lua;
        environment_shared_ptr_type pScripts = lua.make_environment();
        ext::console console{*pScripts};

        //! the line, which must finish its chunk
        ext::console::output entered(const std::string &aLine) {
            auto out = console.enter(aLine);

            REQUIRE(out.has_value());

            return *out;
        }

        //! what the line shows, which must run
        std::string shown(const std::string &aLine) {
            const auto out = entered(aLine);

            INFO(out.error.value_or(""));
            REQUIRE_FALSE(out.error.has_value());

            return out.result.value_or("");
        }

        //! why the line failed
        std::string refused(const std::string &aLine) {
            const auto out = entered(aLine);

            REQUIRE(out.error.has_value());

            return *out.error;
        }
    };
}

TEST_CASE("a console shows an expression's values as lua literals", "[console]") {
    prompt at;

    REQUIRE(at.shown("1 + 2") == "3");
    REQUIRE(at.shown("'two\\nlines'") == "\"two\\nlines\"");
    REQUIRE(at.shown("1, 'one', true") == "1\t\"one\"\ttrue");
    REQUIRE(at.shown("nil") == "nil");
    REQUIRE(at.shown("{}") == "{}");
}

TEST_CASE("a console runs a statement and shows nothing for it", "[console]") {
    prompt at;

    const auto out = at.entered("x = 5");

    REQUIRE(out == ext::console::output{});
    REQUIRE(at.shown("x") == "5");
    REQUIRE(at.shown("(function() end)()").empty());
}

TEST_CASE("a console runs the functions its program registered", "[console]") {
    prompt at;

    at.pScripts->register_function("double", [](const double aValue) { return aValue * 2; });

    REQUIRE(at.shown("double(4)") == "8");
}

TEST_CASE("a console keeps what a line prints, a line per call", "[console]") {
    prompt at;

    const auto out = at.entered("for i = 1, 2 do print('at', i) end");

    REQUIRE(out.printed == std::vector<std::string>{"at\t1", "at\t2"});
    REQUIRE_FALSE(out.result.has_value());
}

TEST_CASE("a console keeps what a function loaded before it prints", "[console]") {
    interpreter lua;
    const auto pScripts = lua.make_environment();

    REQUIRE_FALSE(pScripts->run("function announce() print('early') end", "game.lua").has_value());

    ext::console console(*pScripts);

    const auto out = console.enter("announce()");

    REQUIRE(out.has_value());
    REQUIRE(out->printed == std::vector<std::string>{"early"});
}

TEST_CASE("a console lets print go once the line has run", "[console]") {
    prompt at;

    REQUIRE(at.shown("function say() print('later') end").empty());
    REQUIRE_FALSE(at.pScripts->call("say").has_value());

    REQUIRE(at.entered("1").printed.empty());
}

TEST_CASE("a console waits for the rest of an unfinished chunk", "[console]") {
    prompt at;

    REQUIRE_FALSE(at.console.enter("for i = 1, 2 do").has_value());
    REQUIRE(at.console.continuing());
    REQUIRE_FALSE(at.console.enter("print(i)").has_value());

    const auto out = at.entered("end");

    REQUIRE(out.printed == std::vector<std::string>{"1", "2"});
    REQUIRE_FALSE(at.console.continuing());

    REQUIRE_FALSE(at.console.enter("t = {").has_value());
    REQUIRE(at.shown("1, 2 }").empty());
    REQUIRE(at.shown("#t") == "2");
}

TEST_CASE("a console drops an unfinished chunk it is told to abandon", "[console]") {
    prompt at;

    REQUIRE_FALSE(at.console.enter("if true then").has_value());

    at.console.abandon();

    REQUIRE_FALSE(at.console.continuing());
    REQUIRE(at.shown("1") == "1");
}

TEST_CASE("a console calls a stray end an error, not unfinished", "[console]") {
    prompt at;

    REQUIRE_FALSE(at.refused("x = 1 end").empty());
    REQUIRE_FALSE(at.console.continuing());
}

TEST_CASE("a console keeps what a typed local names for later lines", "[console]") {
    prompt at;

    REQUIRE(at.shown("local y = 4").empty());
    REQUIRE(at.shown("y") == "4");

    REQUIRE(at.shown("local function twice(n) return n * 2 end").empty());
    REQUIRE(at.shown("twice(3)") == "6");

    REQUIRE(at.shown("local z").empty());
}

TEST_CASE("a console sees a global's latest value from a function typed earlier", "[console]") {
    prompt at;

    REQUIRE(at.shown("g = 1").empty());
    REQUIRE(at.shown("function read_g() return g end").empty());
    REQUIRE(at.shown("g = 2").empty());
    REQUIRE(at.shown("read_g()") == "2");
}

TEST_CASE("a console writes tables with their keys sorted", "[console]") {
    prompt at;

    REQUIRE(at.shown("{ 3, 2, b = true, a = 'x' }") == "{ 3, 2, a = \"x\", b = true }");
    REQUIRE(at.shown("{ [10] = 1, [2] = 2, z = 3 }") == "{ [2] = 2, [10] = 1, z = 3 }");
    REQUIRE(at.shown("{ ['end'] = 1, ['two words'] = 2 }") == "{ [\"end\"] = 1, [\"two words\"] = 2 }");
    REQUIRE(at.shown("{ inner = { 1 } }") == "{ inner = { 1 } }");
}

TEST_CASE("a console writes a table met again on its own path as {...}", "[console]") {
    prompt at;

    REQUIRE(at.shown("t = {}").empty());
    REQUIRE(at.shown("t.self = t").empty());
    REQUIRE(at.shown("t") == "{ self = {...} }");

    REQUIRE(at.shown("s = { 1 }").empty());
    REQUIRE(at.shown("{ s, s }") == "{ { 1 }, { 1 } }");
}

TEST_CASE("a console breaks a long table across lines", "[console]") {
    prompt at;

    REQUIRE(at.shown("t = {}").empty());
    REQUIRE(at.shown("for i = 1, 40 do t[i] = i end").empty());

    const auto text = at.shown("{ numbers = t }");

    REQUIRE(text.starts_with("{\n    numbers = {\n        1,\n        2,\n"));
    REQUIRE(text.ends_with("        40,\n    },\n}"));
}

TEST_CASE("a console writes a table that says what it is as it says", "[console]") {
    prompt at;

    REQUIRE(at.shown("setmetatable({}, { __tostring = function() return 'patch pad' end })") == "patch pad");
}

TEST_CASE("a console's typed errors leave out where a one-line chunk failed", "[console]") {
    prompt at;

    REQUIRE(at.refused("error('bad')") == "bad");
    REQUIRE_FALSE(at.refused("x = = 1").starts_with("prompt"));
    REQUIRE_FALSE(at.refused("nosuch()").starts_with("prompt"));
}

TEST_CASE("a console's typed errors say the line of a longer chunk", "[console]") {
    prompt at;

    REQUIRE_FALSE(at.console.enter("do").has_value());
    REQUIRE_FALSE(at.console.enter("error('deep')").has_value());

    REQUIRE(at.refused("end") == "prompt:2: deep");
}

TEST_CASE("a console does nothing for a blank line", "[console]") {
    prompt at;

    REQUIRE(at.entered("") == ext::console::output{});
    REQUIRE(at.entered("   ") == ext::console::output{});
    REQUIRE_FALSE(at.console.continuing());
}

TEST_CASE("a console leaves nothing of its own in the globals but print and exit", "[console]") {
    prompt at;

    REQUIRE(at.shown("_console") == "nil");
    REQUIRE(at.shown("rawget(_G, '_console')") == "nil");
}

TEST_CASE("a console runs a whole script, its errors naming it", "[console]") {
    prompt at;

    const auto out = at.console.run("x = 1\nprint(x)\nreturn x + 1", "make.lua");

    REQUIRE(out.printed == std::vector<std::string>{"1"});
    REQUIRE(out.result == "2");
    REQUIRE_FALSE(out.error.has_value());

    REQUIRE(at.console.run("x = 1\nerror('broke')", "make.lua").error == "make.lua:2: broke");
    REQUIRE(at.console.run("x = = 1", "make.lua").error.value_or("").starts_with("make.lua:1:"));
}

TEST_CASE("a console stops at exit and says it is leaving", "[console]") {
    prompt at;

    REQUIRE_FALSE(at.console.leaving());

    const auto out = at.console.run("print('a')\nexit()\nprint('b')", "leave.lua");

    REQUIRE(out.printed == std::vector<std::string>{"a"});
    REQUIRE_FALSE(out.error.has_value());
    REQUIRE(at.console.leaving());
}

TEST_CASE("a console's typed exit is no error", "[console]") {
    prompt at;

    REQUIRE(at.entered("exit()") == ext::console::output{});
    REQUIRE(at.console.leaving());
}
