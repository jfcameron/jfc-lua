// © Joseph Cameron - MIT License

#ifndef JFC_LUA_INTERNAL_H
#define JFC_LUA_INTERNAL_H

#include <jfc/lua/exception.h>
#include <jfc/lua/key.h>
#include <jfc/lua/reference.h>
#include <jfc/lua/typed_call.h>
#include <jfc/lua/userdata.h>
#include <jfc/lua/types.h>

#include <jfc/lua/backend.h>

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <functional>
#include <iosfwd>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace jfc::lua {
    /// \brief what the allocator and the budget's check share
    struct interpreter_limits final {
        //! the allocator the state was made with
        lua_Alloc innerAlloc{nullptr};

        void *innerData{nullptr};

        //! bytes currently held by this state
        std::size_t used{0};

        //! ceiling on `used`, or zero for unbounded
        std::size_t cap{0};

        //! how long one outermost run may take, or zero for unbounded
        std::chrono::nanoseconds timeBudget{0};

        //! when the current outermost run began, or last was let carry on, moved on by the time c++ took for it
        std::chrono::steady_clock::time_point runStarted{};

        //! since when a registered function has been running, the clock stopped: a run's budget is its script's time
        std::optional<std::chrono::steady_clock::time_point> pausedSince{};

        //! under Luau, interrupts since the clock was last looked at
        unsigned interrupts{0};

        //! bytes one outermost run may add to the heap, or zero for unbounded
        std::size_t growthCap{0};

        //! what `used` stood at when the outermost run began
        std::size_t usedAtRunStart{0};

        //! how many runs are on the stack, so only the outermost resets the count
        int depth{0};

        //! registry reference to luajit's jit.off, or LUA_NOREF where there is no jit
        int jitOffReference{-2};   // LUA_NOREF

        //! whether the budget's check -- Lua 5.1's count hook, Luau's interrupt -- has been installed yet
        bool hookInstalled{false};

        //! whether allocations ignore the caps, for those nothing could catch a refusal of
        bool unbudgeted{false};

        //! whether this run has already been told to stop
        bool aborted{false};

        //! what to do when the budget is reached, told how long the run has taken; empty means stop
        std::function<bool(const std::chrono::nanoseconds)> onExhausted;

        //! told of an error nothing was protecting against
        std::function<void(std::string_view)> onPanic;

        //! told of every call a script makes into a registered function
        std::function<void(std::string_view, std::chrono::nanoseconds)> callTimer;

        //! every function registered in a named environment, by the environment's name and the function's path: how to
        //! say its signature, and whether it yields
        std::map<std::string, std::map<std::string, std::pair<detail::signature_maker, bool>>> registered;

        //! every bound type's methods, by the type's name and the method's: how to say each one's signature
        std::map<std::string, std::map<std::string, detail::signature_maker>> methods;

        //! the latest environment made with each name
        std::map<std::string, std::weak_ptr<environment>> latest;

        //! the state these limits govern, for what is handed out from inside a call
        std::weak_ptr<lua_State> state;
    };
}

namespace jfc::lua::detail {
    /// \brief stops the run where it has taken longer than its budget, unless whoever set it lets it carry on.
    /// \see backend::watch_time
    void check_time_budget(lua_State *L);

    /// \brief told of a lua error nothing was protecting against. \see backend::watch_panics
    void panicked(lua_State *L);

    /// \brief the value at aIndex, appended to aOut; false for a value that cannot cross into c++
    bool to_param(lua_State *L, int aIndex, value_list_type &aOut);

    //! push a key
    void push_key(lua_State *L, const key &aKey);

    //! push a value that crossed from c++
    void push_param(lua_State *L, const value_list_type::value_type &aValue);

    /// \brief push the lua value an object is: the one it already is, if anything still holds that
    /// one, or a new one. \see interpreter::register_type
    void push_userdata(lua_State *L, const userdata &aValue);

    /// \brief the name a type was registered under, if it was
    [[nodiscard]] std::optional<std::string> type_name(lua_State *L, const void *aTypeKey);

    /// \brief the object a value at aIndex boxes, or null if it is not a box this library made
    [[nodiscard]] const userdata *to_userdata(lua_State *L, int aIndex);

    /// \brief whether the value at aIndex is a box whose type has methods and fields to index
    [[nodiscard]] bool indexable_userdata(lua_State *L, int aIndex);

    /// \brief push the table a box's own fields are kept in, to write the key at aKey into
    [[nodiscard]] bool push_field_table(lua_State *L, int aBox, int aKey);

    //! aValue as text lua reads back as the same double: the shortest that does, 0/0 and 1/0 for NaN and infinity
    void write_number(std::ostream &aOut, double aValue);

    /// \brief the number aText begins with, spelt as lua spells one, and how many characters it took; the c locale's
    /// decimal point plays no part
    [[nodiscard]] std::optional<std::pair<double, std::size_t>> read_number(std::string_view aText);

    /// \brief runs aWork so that a lua error raised in it -- a metamethod's, running out of memory -- comes back as its
    /// message instead of ending the program. A std::exception aWork throws is thrown again once the call is over.
    ///
    /// Lua's errors are c++ exceptions on every backend, so they unwind aWork's objects on their way here.
    template <typename work_type>
    [[nodiscard]] std::optional<std::string> protect(lua_State *const L, work_type &&aWork) {
        struct context final {
            std::remove_reference_t<work_type> *pWork;
            std::exception_ptr thrown;
        } held{&aWork, {}};

        const int status = lua_cpcall(L, [](lua_State *const pState) -> int {
            auto *const pHeld = static_cast<context *>(lua_touserdata(pState, 1));

            lua_pop(pState, 1);

            // a c++ exception unwinding through PUC Lua's C frames would leave the state in pieces
            try { (*pHeld->pWork)(pState); }
            catch (const std::exception &e) {
                if (backend::is_lua_error(e)) throw;

                pHeld->thrown = std::current_exception();
            }

            return 0;
        }, &held);

        std::optional<std::string> error;

        if (status != LUA_OK) {
            error = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "lua reported an error it could not describe";

            lua_pop(L, 1);
        }

        if (held.thrown) std::rethrow_exception(held.thrown);

        return error;
    }

    /// \brief the clock of a run's time budget stopped for as long as it lives, while a registered function runs: what
    /// c++ does for a script is not the script's time. A script run inside starts it again (budget_scope)
    class budget_pause final {
        jfc::lua::interpreter_limits *m_pLimits;

    public:
        budget_pause(const budget_pause &) = delete;
        budget_pause &operator=(const budget_pause &) = delete;

        explicit budget_pause(jfc::lua::interpreter_limits *const pLimits)
        : m_pLimits(pLimits && pLimits->depth > 0 && pLimits->timeBudget.count() > 0 && !pLimits->pausedSince
            ? pLimits : nullptr) {
            if (m_pLimits) m_pLimits->pausedSince = std::chrono::steady_clock::now();
        }

        ~budget_pause() {
            if (!m_pLimits || !m_pLimits->pausedSince) return;

            m_pLimits->runStarted += std::chrono::steady_clock::now() - *m_pLimits->pausedSince;
            m_pLimits->pausedSince.reset();
        }
    };

    /// \brief a script's call into c++: aWork runs, and the call timer hears of it under aName. Returns what aWork does,
    /// how many results it pushed.
    ///
    /// A failure is raised as a lua error after its catch has finished, so its message is copied out first.
    template <typename work_type>
    [[nodiscard]] int guarded_call(lua_State *const L, const std::string_view aName, work_type &&aWork) {
        char failure[256] = {};

        bool failed = false;

        int results = 0;

        try {
            void *ud = nullptr;

            lua_getallocf(L, &ud);

            auto *const pLimits = static_cast<interpreter_limits *>(ud);

            const budget_pause pause(pLimits);

            const bool timed = pLimits && pLimits->callTimer;
            const auto began = timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};

            results = aWork();

            if (timed) pLimits->callTimer(aName, std::chrono::steady_clock::now() - began);
        }
        catch (const std::exception &e) {
            if (backend::is_lua_error(e)) throw;

            std::snprintf(failure, sizeof failure, "%s", e.what());

            failed = true;
        }

        if (failed) return JFC_LUA_RAISE(L, "%s", failure);

        return results;
    }
}

namespace {
    /// \brief restores the lua stack to the depth it was at on construction
    class stack_guard final {
        lua_State *m_pState;
        int m_Depth;

    public:
        stack_guard(const stack_guard &) = delete;
        stack_guard &operator=(const stack_guard &) = delete;

        stack_guard(lua_State *const aState)
        : m_pState(aState)
        , m_Depth(lua_gettop(aState))
        {}

        ~stack_guard() { lua_settop(m_pState, m_Depth); }
    };

    /// \brief makes an environment's table the globals for as long as it lives
    class root_scope final {
        lua_State *m_pState;
        int m_SavedIndex;

    public:
        root_scope(const root_scope &) = delete;
        root_scope &operator=(const root_scope &) = delete;

        root_scope(lua_State *const aState, const int aRootReference)
        : m_pState(aState) {
            lua_pushvalue(aState, LUA_GLOBALSINDEX);

            m_SavedIndex = lua_gettop(aState);

            lua_rawgeti(aState, LUA_REGISTRYINDEX, aRootReference);
            lua_replace(aState, LUA_GLOBALSINDEX);
        }

        ~root_scope() {
            lua_pushvalue(m_pState, m_SavedIndex);
            lua_replace(m_pState, LUA_GLOBALSINDEX);
        }
    };


    /// \brief allocations here ignore the caps: for those nothing could catch a refusal of
    class unbudgeted_scope final {
        jfc::lua::interpreter_limits *m_pLimits;
        bool m_Outer;

    public:
        unbudgeted_scope(const unbudgeted_scope &) = delete;
        unbudgeted_scope &operator=(const unbudgeted_scope &) = delete;

        unbudgeted_scope(lua_State *const aState)
        : m_pLimits(nullptr)
        , m_Outer(false) {
            void *ud = nullptr;

            lua_getallocf(aState, &ud);

            m_pLimits = static_cast<jfc::lua::interpreter_limits *>(ud);

            if (m_pLimits) m_Outer = std::exchange(m_pLimits->unbudgeted, true);
        }

        ~unbudgeted_scope() { if (m_pLimits) m_pLimits->unbudgeted = m_Outer; }
    };

    /// \brief one outermost run's share of the time and memory budgets. One inside a registered function starts the
    /// clock that function stopped again, until it ends
    class budget_scope final {
        jfc::lua::interpreter_limits *m_pLimits;
        std::chrono::nanoseconds m_OutermostBudget;
        bool m_Outermost;
        bool m_Restarted;

    public:
        budget_scope(const budget_scope &) = delete;
        budget_scope &operator=(const budget_scope &) = delete;

        budget_scope(lua_State *const aState, const std::optional<std::chrono::nanoseconds> aBudgetOverride)
        : m_pLimits(nullptr)
        , m_OutermostBudget(0)
        , m_Outermost(false)
        , m_Restarted(false) {
            void *ud = nullptr;

            lua_getallocf(aState, &ud);

            m_pLimits = static_cast<jfc::lua::interpreter_limits *>(ud);

            if (!m_pLimits) return;

            m_Outermost = m_pLimits->depth++ == 0;

            if (!m_Outermost) {
                if (!m_pLimits->pausedSince) return;

                m_pLimits->runStarted += std::chrono::steady_clock::now() - *m_pLimits->pausedSince;
                m_pLimits->pausedSince.reset();

                m_Restarted = true;

                return;
            }

            m_pLimits->pausedSince.reset();
            m_pLimits->runStarted = std::chrono::steady_clock::now();
            m_pLimits->aborted = false;
            m_pLimits->usedAtRunStart = m_pLimits->used;

            m_OutermostBudget = m_pLimits->timeBudget;

            if (aBudgetOverride) m_pLimits->timeBudget = *aBudgetOverride;
        }

        ~budget_scope() {
            if (!m_pLimits) return;

            --m_pLimits->depth;

            if (m_Restarted) m_pLimits->pausedSince = std::chrono::steady_clock::now();

            if (m_Outermost) m_pLimits->timeBudget = m_OutermostBudget;
        }

        [[nodiscard]] bool aborted() const { return m_pLimits && m_pLimits->aborted; }

        [[nodiscard]] std::chrono::nanoseconds time_budget() const
            { return m_pLimits ? m_pLimits->timeBudget : std::chrono::nanoseconds(0); }

        [[nodiscard]] jfc::lua::interpreter_limits *limits() const { return m_pLimits; }
    };

}

#endif
