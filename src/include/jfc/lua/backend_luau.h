// © Joseph Cameron - MIT License

#ifndef JFC_LUA_BACKEND_LUAU_H
#define JFC_LUA_BACKEND_LUAU_H

#include <jfc/lua/backend.h>

//! Luau's luaL_error is a macro, which MSVC's preprocessor cannot be handed __VA_ARGS__ through, so its function is
//! called; it gives nothing, so the expression is given an int
#define JFC_LUA_RAISE(...) (luaL_errorL(__VA_ARGS__), 0)

namespace jfc::lua::backend {
    inline void push_function(lua_State *const L, const lua_CFunction aFunction, const char *const aName) {
        lua_pushcfunction(L, aFunction, aName);
    }

    inline void push_closure(lua_State *const L, const lua_CFunction aFunction, const char *const aName,
        const int aUpvalues) {
        lua_pushcclosure(L, aFunction, aName, aUpvalues);
    }

    inline int ref(lua_State *const L) {
        const int out = lua_ref(L, -1);

        lua_pop(L, 1);

        return out;
    }

    inline void unref(lua_State *const L, const int aReference) {
        lua_unref(L, aReference);
    }

    inline bool check_stack(lua_State *const L, const int aSlots) {
        if (aSlots > LUAI_MAXCSTACK || lua_gettop(L) + aSlots > LUAI_MAXCSTACK) return false;

        lua_rawcheckstack(L, aSlots);

        return true;
    }

    inline int resume(lua_State *const aThread, lua_State *const aFrom, const int aArguments) {
        return lua_resume(aThread, aFrom, aArguments);
    }

    inline void *new_userdata_storage(lua_State *const L, const std::size_t aSize, const destructor aDestroy) {
        return lua_newuserdatadtor(L, aSize, aDestroy);
    }
}

#endif
