// © Joseph Cameron - MIT License

#include <jfc/lua.h>
#include <jfc/lua/ext/console.h>

#include <string_view>

int main() {
    jfc::lua::interpreter lua;

    auto env = lua.make_environment();

    env->register_function("length", [](const std::string_view aText) { return aText.size(); });

    if (env->run("out = length('four')")) return 1;

    if (env->read_number("out") != 4.0) return 1;

    jfc::lua::ext::console prompt(*env);

    const auto shown = prompt.enter("length('four')");

    return shown && shown->result == "4" ? 0 : 1;
}
