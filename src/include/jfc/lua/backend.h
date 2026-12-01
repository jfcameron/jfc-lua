// © Joseph Cameron - MIT License

#ifndef JFC_LUA_BACKEND_H
#define JFC_LUA_BACKEND_H

#include <lua.hpp>

#ifndef LUA_OK
    #define LUA_OK 0
#endif

#include <cstddef>
#include <exception>
#include <new>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace jfc::lua {
    struct interpreter_limits;
}

/// \brief what differs between the backends, each in one place: Lua 5.1's interface, on LuaJIT and the reference
/// implementation, in backend_lua51.h and .cpp, and Luau's in backend_luau.h and .cpp. The header defines what is
/// inline, being on every call's way; the build compiles the source its backend speaks
namespace jfc::lua::backend {
    /// \brief a c function pushed, called aName where a traceback names it. Luau keeps the pointer, so aName lives as
    /// long as the program does
    inline void push_function(lua_State *L, lua_CFunction aFunction, const char *aName);

    /// \brief a c function pushed with the aUpvalues values on top of the stack as its upvalues
    inline void push_closure(lua_State *L, lua_CFunction aFunction, const char *aName, int aUpvalues);

    /// \brief the value on top of the stack popped into the registry: its reference there
    inline int ref(lua_State *L);

    /// \brief a reference given back
    inline void unref(lua_State *L, int aReference);

    /// \brief room for aSlots more values on the stack, as Lua 5.1's lua_checkstack makes it: false where the stack may
    /// not grow so far, and a lua error where there is no memory for it. Luau's says false for both
    [[nodiscard]] inline bool check_stack(lua_State *L, int aSlots);

    /// \brief resumes aThread with the aArguments values on its stack, from aFrom
    inline int resume(lua_State *aThread, lua_State *aFrom, int aArguments);

    /// \brief what destroys the object a userdata holds
    using destructor = void (*)(lua_State *, void *);

    /// \brief room for aSize bytes in a new full userdata on top of the stack. Luau gives it to aDestroy when it is
    /// collected; under Lua 5.1 aDestroy is not called, and a `__gc` the caller puts in its metatable destroys it
    [[nodiscard]] inline void *new_userdata_storage(lua_State *L, std::size_t aSize, destructor aDestroy);

    /// \brief aObject moved into a new full userdata on top of the stack, destroyed when it is collected: by Luau itself,
    /// or under Lua 5.1 by a `__gc` the caller puts in its metatable. Made before the userdata is, since Luau's
    /// destructor is armed from the start: a constructor that threw would leave it nothing made to destroy
    template <typename object_type>
    void new_userdata(lua_State *const L, object_type aObject) {
        static_assert(std::is_nothrow_move_constructible_v<object_type>, "a move that throws leaves nothing made");

        void *const pStorage = new_userdata_storage(L, sizeof(object_type), [](lua_State *, void *const pObject) {
            static_cast<object_type *>(pObject)->~object_type();
        });

        new (pStorage) object_type(std::move(aObject));
    }

    /// \brief whether aError is lua's own, raised by the vm on its way to the call protecting it, to be let through:
    /// Luau's errors are std::exceptions, Lua 5.1's never are
    [[nodiscard]] bool is_lua_error(const std::exception &aError);

    /// \brief the name aSource is loaded under, which errors quote: "@" and aName, or where it has none the source
    /// itself, as luaL_loadstring names it
    [[nodiscard]] std::string chunk_name(const std::string &aSource, std::string_view aName);

    /// \brief compiled to what `load_compiled` loads: Luau's bytecode, or under Lua 5.1 the source as it was. A source
    /// compiled before is given what it compiled to then, by any thread. \see compiles_kept.h
    [[nodiscard]] std::string compile(const std::string &aSource);

    /// \brief what `compile` made, loaded under aChunkName as a function of the globals it is loaded among, on top of the
    /// stack: LUA_OK, or another status with the error on top. Luau resolves none of its globals as it loads, though the
    /// environment is safe: each is read when it is read, as under Lua 5.1, and only builtins are called directly
    [[nodiscard]] int load_compiled(lua_State *L, const std::string &aCompiled, const std::string &aChunkName);

    /// \brief aSource compiled and loaded, under aName where it has one. \see load_compiled
    [[nodiscard]] int load(lua_State *L, const std::string &aSource, std::string_view aName);

    /// \brief aAbout told what the function on top of the stack is and where it was written, which is left there
    [[nodiscard]] bool describe_function(lua_State *L, lua_Debug &aAbout);

    /// \brief where the function on top of the stack was written, which is left there: its script's name as the chunk
    /// carries it, and its first line. False for a function not written in lua
    [[nodiscard]] bool defined_at(lua_State *L, std::string &aSource, int &aLine);

    /// \brief a state whose every allocation goes through aAllocator, given aLimits, which is told the allocator to pass
    /// them on to and what the state holds already. Null where there was no memory for one
    [[nodiscard]] lua_State *new_state(lua_Alloc aAllocator, interpreter_limits &aLimits);

    /// \brief a state `new_state` made, closed
    void close_state(lua_State *L, const interpreter_limits &aLimits);

    /// \brief the standard libraries opened, `math.random` starting from the same seed in every state, as Lua 5.1's does
    void open_libraries(lua_State *L);

    /// \brief detail::panicked told of each error nothing protects against
    void watch_panics(lua_State *L);

    /// \brief detail::check_time_budget called now and then while lua code runs: under Lua 5.1 every so many
    /// instructions, under Luau every so many interrupts
    void watch_time(lua_State *L);

    /// \brief the table on top replaced by a proxy of it that refuses a write, what the host adds to the table seen
    /// through it. Luau refuses a write to the proxy or its metatable, rawset's too; under Lua 5.1 the proxy's
    /// `__newindex` raises an error, and only `guard_rawset`'s rawset refuses one
    void make_readonly(lua_State *L);

    /// \brief the table on top made read-only under Luau, rawset kept from it too. Lua 5.1 cannot, and leaves it be
    void freeze(lua_State *L);

    /// \brief the library table on top given a rawset that refuses `make_readonly`'s proxies, whose own fields would be
    /// every environment's, under Lua 5.1. Luau's own rawset refuses them already
    void guard_rawset(lua_State *L);

    /// \brief the environment on top marked safe under Luau: its builtins are the library's own, so the vm may call them
    /// directly. Lua 5.1 has no such mark
    void mark_safe(lua_State *L);

    /// \brief push the table the box at aBox keeps its own fields in, nil where it has none: its environment under Lua
    /// 5.1, and under Luau, whose userdata have none, its own metatable's
    void push_fields(lua_State *L, int aBox);

    /// \brief a new, empty table of its own fields for the box at aBox. Under Luau the box is given a copy of its
    /// metatable to keep it in: there a weak-keyed table would keep a box alive through a field holding the box itself
    void give_fields(lua_State *L, int aBox);
}

/// \brief JFC_LUA_RAISE(L, format, ...) raises a lua error as luaL_error does, as an expression a c function returns
/// under either dialect: Luau's gives nothing, Lua 5.1's an int. Neither returns. A macro, so the format is checked
/// against what it is given
#if defined(JFC_LUA_LUAU)
    #include <jfc/lua/backend_luau.h>
#else
    #include <jfc/lua/backend_lua51.h>
#endif

#endif
