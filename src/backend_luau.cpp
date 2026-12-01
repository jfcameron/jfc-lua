// © Joseph Cameron - MIT License

#include <jfc/lua/internal.h>
#include <jfc/lua/compiles_kept.h>

#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <typeindex>
#include <typeinfo>
#include <unordered_map>

using jfc::lua::interpreter_limits;

namespace {
    //! interrupts between looks at the clock
    constexpr unsigned INTERRUPT_CHECK_INTERVAL = 64;

    const char FIELDS = 0; //!< in a box's own metatable: the table of its own fields

    struct kept_store_type final {
        std::mutex lock;

        std::unordered_map<std::string, std::string> compiled;

        std::size_t bytes = 0;

        std::size_t compiles = 0;
    };

    //! never destroyed, so a script compiled as the program ends finds it there
    kept_store_type &kept_store() {
        static auto *const pStore = new kept_store_type;

        return *pStore;
    }

    //! the allocator a state is made with, there being no default to take
    void *_plain_alloc(void *, void *aBlock, std::size_t, std::size_t aNewSize) {
        if (aNewSize == 0) {
            std::free(aBlock);

            return nullptr;
        }

        return std::realloc(aBlock, aNewSize);
    }

    void _interrupt(lua_State *const L, const int aCollecting) {
        if (aCollecting >= 0) return;

        void *ud = nullptr;

        lua_getallocf(L, &ud);

        auto *const limits = static_cast<interpreter_limits *>(ud);

        if (limits && ++limits->interrupts % INTERRUPT_CHECK_INTERVAL == 0) jfc::lua::detail::check_time_budget(L);
    }

    void _push_fields_key(lua_State *const L) {
        lua_pushlightuserdata(L, const_cast<char *>(&FIELDS));
    }
}

namespace jfc::lua::backend {
    bool is_lua_error(const std::exception &aError) {
        static const std::type_index ERROR_TYPE = [] {
            std::optional<std::type_index> learnt;

            lua_State *const L = luaL_newstate();

            static_cast<void>(lua_cpcall(L, [](lua_State *const pState) -> int {
                auto *const pLearnt = static_cast<std::optional<std::type_index> *>(lua_touserdata(pState, 1));

                try { luaL_error(pState, "an error raised to learn its type"); }
                catch (const std::exception &e) {
                    pLearnt->emplace(typeid(e));

                    throw;
                }
            }, &learnt));

            lua_close(L);

            return learnt.value_or(std::type_index(typeid(void)));
        }();

        return std::type_index(typeid(aError)) == ERROR_TYPE;
    }

    kept_compiles compiles_kept() {
        auto &kept = kept_store();

        const std::scoped_lock held(kept.lock);

        return {kept.compiled.size(), kept.bytes, kept.compiles};
    }

    std::string compile(const std::string &aSource) {
        auto &kept = kept_store();

        {
            const std::scoped_lock held(kept.lock);

            if (const auto found = kept.compiled.find(aSource); found != kept.compiled.end()) return found->second;
        }

        lua_CompileOptions options{};

        options.optimizationLevel = 1;
        options.debugLevel = 1;

        std::size_t size = 0;

        const std::unique_ptr<char, decltype(&std::free)> bytecode(
            luau_compile(aSource.c_str(), std::strlen(aSource.c_str()), &options, &size), &std::free);

        auto out = bytecode ? std::string(bytecode.get(), size) : std::string();

        const auto bytes = aSource.size() + out.size();

        const std::scoped_lock held(kept.lock);

        ++kept.compiles;

        if (bytes > MOST_KEPT_BYTES) return out;

        if (kept.bytes + bytes > MOST_KEPT_BYTES) {
            kept.compiled.clear();
            kept.bytes = 0;
        }

        if (kept.compiled.emplace(aSource, out).second) kept.bytes += bytes;

        return out;
    }

    int load_compiled(lua_State *const L, const std::string &aCompiled, const std::string &aChunkName) {
        lua_pushvalue(L, LUA_GLOBALSINDEX);
        lua_newtable(L);
        lua_replace(L, LUA_GLOBALSINDEX);

        const int status = luau_load(L, aChunkName.c_str(), aCompiled.data(), aCompiled.size(), -1);

        lua_pushvalue(L, -2);
        lua_replace(L, LUA_GLOBALSINDEX);
        lua_remove(L, -2);

        return status;
    }

    int load(lua_State *const L, const std::string &aSource, const std::string_view aName) {
        return load_compiled(L, compile(aSource), chunk_name(aSource, aName));
    }

    bool describe_function(lua_State *const L, lua_Debug &aAbout) {
        return lua_getinfo(L, -1, "s", &aAbout) != 0;
    }

    lua_State *new_state(const lua_Alloc aAllocator, interpreter_limits &aLimits) {
        aLimits.innerAlloc = _plain_alloc;

        return lua_newstate(aAllocator, &aLimits);
    }

    void close_state(lua_State *const L, const interpreter_limits &) {
        lua_close(L);
    }

    void open_libraries(lua_State *const L) {
        luaL_openlibs(L);

        lua_getglobal(L, "math");
        lua_getfield(L, -1, "randomseed");
        lua_pushinteger(L, 0);
        lua_call(L, 1, 0);
        lua_pop(L, 1);
    }

    void watch_panics(lua_State *const L) {
        lua_callbacks(L)->panic = [](lua_State *pState, int) { detail::panicked(pState); };
    }

    void watch_time(lua_State *const L) {
        lua_callbacks(L)->interrupt = _interrupt;
    }

    void make_readonly(lua_State *const L) {
        lua_newtable(L);

        lua_newtable(L);

        lua_pushvalue(L, -3);
        lua_setfield(L, -2, "__index");

        lua_pushboolean(L, 0);
        lua_setfield(L, -2, "__metatable");

        lua_setreadonly(L, -1, true);
        lua_setmetatable(L, -2);

        lua_setreadonly(L, -1, true);
        lua_remove(L, -2);
    }

    void freeze(lua_State *const L) {
        lua_setreadonly(L, -1, true);
    }

    void guard_rawset(lua_State *) {}

    void mark_safe(lua_State *const L) {
        lua_setsafeenv(L, -1, true);
    }

    void push_fields(lua_State *const L, const int aBox) {
        if (!lua_getmetatable(L, aBox)) {
            lua_pushnil(L);

            return;
        }

        _push_fields_key(L);
        lua_rawget(L, -2);
        lua_remove(L, -2);
    }

    void give_fields(lua_State *const L, const int aBox) {
        const int box = lua_absindex(L, aBox);

        lua_getmetatable(L, box);

        const int shared = lua_gettop(L);

        lua_newtable(L);
        lua_pushnil(L);

        while (lua_next(L, shared)) {
            lua_pushvalue(L, -2);
            lua_insert(L, -2);
            lua_rawset(L, -4);
        }

        _push_fields_key(L);
        lua_newtable(L);
        lua_rawset(L, -3);

        lua_setmetatable(L, box);
        lua_pop(L, 1);
    }
}
