// © Joseph Cameron - MIT License

#ifndef JFC_LUA_EXT_CONSOLE_H
#define JFC_LUA_EXT_CONSOLE_H

#include <jfc/lua/environment.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace jfc::lua::ext {
    /// \brief a prompt over an environment: lines typed, each an expression whose values are shown or statements that
    /// run, a chunk left unfinished waiting for the next line. It reads nothing itself: its program gives it lines, from
    /// a terminal, a drawn field or a test alike. A target of its own, `jfclua_console`
    ///
    /// It wraps the environment's `print`, which goes to the console while a line runs and is what it was otherwise, and
    /// adds `exit()`.
    class console final {
    public:
        /// \brief what a line or a script did
        struct output final {
            /// \brief a line each time it called print, its values a tab apart
            std::vector<std::string> printed{};

            /// \brief an expression's values as Lua literals, a tab apart; nothing where it gave none
            std::optional<std::string> result{};

            /// \brief why it did not read or run
            std::optional<std::string> error{};

            [[nodiscard]] bool operator==(const output &) const = default;
        };

        /// \brief makes aEnvironment a console's. Throws where the console's own Lua does not run in it
        ///
        /// \warning aEnvironment must outlive the console
        explicit console(environment &aEnvironment);

        ~console();

        console(const console &) = delete;
        console &operator=(const console &) = delete;

        /// \brief one line typed. A chunk beginning `local` makes globals, so what it names lasts to later lines
        ///
        /// \return nothing where the chunk is unfinished, which the next line goes on with
        [[nodiscard]] std::optional<output> enter(std::string_view aLine);

        /// \brief whether a chunk is waiting for more lines
        [[nodiscard]] bool continuing() const;

        /// \brief drops a chunk waiting for more lines
        void abandon();

        /// \brief a whole script, as statements, its errors naming aName and the line
        [[nodiscard]] output run(std::string_view aScript, std::string_view aName);

        /// \brief whether `exit()` was called
        [[nodiscard]] bool leaving() const;

    private:
        struct impl;

        std::unique_ptr<impl> m_pImpl;
    };
}

#endif
