// © Joseph Cameron - MIT License

#include <jfc/lua/internal.h>
#include <jfc/lua/compiles_kept.h>

#include <cstring>

namespace {
    //! vm instructions between looks at the clock
    constexpr int INSTRUCTION_CHECK_INTERVAL = 1000;

    void _instruction_hook(lua_State *const L, lua_Debug *) { jfc::lua::detail::check_time_budget(L); }

    int _reject_standard_library_write(lua_State *const L) {
        return JFC_LUA_RAISE(L, "the standard library is shared by every environment and cannot be "
            "modified from within one");
    }

    //! rawset, refusing a proxy: its own fields would be every environment's
    int _guarded_rawset(lua_State *const L) {
        luaL_checktype(L, 1, LUA_TTABLE);
        luaL_checkany(L, 2);
        luaL_checkany(L, 3);

        if (lua_getmetatable(L, 1)) {
            lua_getfield(L, -1, "__newindex");

            const bool shared = lua_tocfunction(L, -1) == _reject_standard_library_write;

            lua_pop(L, 2);

            if (shared) return _reject_standard_library_write(L);
        }

        lua_settop(L, 3);
        lua_rawset(L, 1);

        return 1;
    }
}

namespace jfc::lua::backend {
    bool is_lua_error(const std::exception &) {
        return false;
    }

    kept_compiles compiles_kept() {
        return {};
    }

    std::string compile(const std::string &aSource) {
        return aSource;
    }

    int load_compiled(lua_State *const L, const std::string &aCompiled, const std::string &aChunkName) {
        return luaL_loadbuffer(L, aCompiled.c_str(), std::strlen(aCompiled.c_str()), aChunkName.c_str());
    }

    int load(lua_State *const L, const std::string &aSource, const std::string_view aName) {
        return load_compiled(L, aSource, chunk_name(aSource, aName));
    }

    bool describe_function(lua_State *const L, lua_Debug &aAbout) {
        lua_pushvalue(L, -1);

        return lua_getinfo(L, ">S", &aAbout) != 0;
    }

    lua_State *new_state(const lua_Alloc aAllocator, interpreter_limits &aLimits) {
        auto *const state = luaL_newstate();

        if (!state) return nullptr;

        aLimits.innerAlloc = lua_getallocf(state, &aLimits.innerData);
        aLimits.used = static_cast<std::size_t>(lua_gc(state, LUA_GCCOUNT, 0)) * 1024
            + static_cast<std::size_t>(lua_gc(state, LUA_GCCOUNTB, 0));

        lua_setallocf(state, aAllocator, &aLimits);

        return state;
    }

    void close_state(lua_State *const L, const interpreter_limits &aLimits) {
        lua_setallocf(L, aLimits.innerAlloc, aLimits.innerData);

        lua_close(L);
    }

    void open_libraries(lua_State *const L) {
        luaL_openlibs(L);
    }

    void watch_panics(lua_State *const L) {
        lua_atpanic(L, [](lua_State *pState) {
            detail::panicked(pState);

            return 0;
        });
    }

    void watch_time(lua_State *const L) {
        lua_sethook(L, _instruction_hook, LUA_MASKCOUNT, INSTRUCTION_CHECK_INTERVAL);
    }

    void make_readonly(lua_State *const L) {
        lua_newtable(L);

        lua_newtable(L);

        lua_pushvalue(L, -3);
        lua_setfield(L, -2, "__index");

        push_function(L, _reject_standard_library_write, "jfc.lua.readonly");
        lua_setfield(L, -2, "__newindex");

        lua_pushboolean(L, 0);
        lua_setfield(L, -2, "__metatable");

        lua_setmetatable(L, -2);

        lua_remove(L, -2);
    }

    void freeze(lua_State *) {}

    void guard_rawset(lua_State *const L) {
        push_function(L, _guarded_rawset, "rawset");
        lua_setfield(L, -2, "rawset");
    }

    void mark_safe(lua_State *) {}

    void push_fields(lua_State *const L, const int aBox) {
        lua_getfenv(L, aBox);
    }

    void give_fields(lua_State *const L, const int aBox) {
        const int box = aBox > 0 || aBox <= LUA_REGISTRYINDEX ? aBox : lua_gettop(L) + aBox + 1;

        lua_newtable(L);
        lua_setfenv(L, box);
    }
}
