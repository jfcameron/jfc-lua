// © Joseph Cameron - MIT License

#ifndef JFC_LUA_BACKEND_LUA51_H
#define JFC_LUA_BACKEND_LUA51_H

#include <jfc/lua/backend.h>

#define JFC_LUA_RAISE(...) luaL_error(__VA_ARGS__)

namespace jfc::lua::backend {
    inline void push_function(lua_State *const L, const lua_CFunction aFunction, const char *) {
        lua_pushcfunction(L, aFunction);
    }

    inline void push_closure(lua_State *const L, const lua_CFunction aFunction, const char *, const int aUpvalues) {
        lua_pushcclosure(L, aFunction, aUpvalues);
    }

    inline int ref(lua_State *const L) {
        return luaL_ref(L, LUA_REGISTRYINDEX);
    }

    inline void unref(lua_State *const L, const int aReference) {
        luaL_unref(L, LUA_REGISTRYINDEX, aReference);
    }

    inline bool check_stack(lua_State *const L, const int aSlots) {
        return lua_checkstack(L, aSlots) != 0;
    }

    inline int resume(lua_State *const aThread, lua_State *, const int aArguments) {
        return lua_resume(aThread, aArguments);
    }

    inline void *new_userdata_storage(lua_State *const L, const std::size_t aSize, destructor) {
        return lua_newuserdata(L, aSize);
    }
}

#endif
