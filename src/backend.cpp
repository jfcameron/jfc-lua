// © Joseph Cameron - MIT License

#include <jfc/lua/backend.h>

#include <cstring>

namespace jfc::lua::backend {
    std::string chunk_name(const std::string &aSource, const std::string_view aName) {
        return aName.empty() ? aSource : "@" + std::string(aName);
    }

    bool defined_at(lua_State *const L, std::string &aSource, int &aLine) {
        lua_Debug about{};

        if (!describe_function(L, about)) return false;

        if (!about.what || std::strcmp(about.what, "C") == 0) return false;

        aSource = about.source ? about.source : "";
        aLine = about.linedefined;

        return true;
    }
}
