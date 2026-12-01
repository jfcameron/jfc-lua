// © Joseph Cameron - MIT License

#include <jfc/lua/ext/console.h>

#include <jfc/lua/exception.h>
#include <jfc/lua/reference.h>

#include <utility>
#include <variant>

namespace jfc::lua::ext {
    namespace {
        constexpr const char *NAME = "prompt";

        constexpr const char *KEPT = "_console";

        //! the console's own Lua: run once in the environment, it hands its runner to `_console.keep` and takes the
        //! global away. The runner calls the function at `_console`, put there by the line, and gives back whether it
        //! ran and what to show: its values written as literals, or its error. print goes to `_console.put`, which
        //! keeps it while a line runs and otherwise says to print as before
        constexpr const char *CONSOLE_LUA = R"lua(
local hooks = _console
_console = nil

local put, leave, keep = hooks.put, hooks.leave, hooks.keep
local globals = _G
local original = print
local LEAVING = {}

local KEYWORDS = {}
for word in string.gmatch("and break do else elseif end false for function if in local nil not or repeat return then "
    .. "true until while continue", "%a+") do
    KEYWORDS[word] = true
end

local function quoted(text)
    return (string.gsub(string.format("%q", text), "\\\n", "\\n"))
end

local function before(a, b)
    local kindA, kindB = type(a), type(b)
    if kindA ~= kindB then
        return kindA < kindB
    end
    if kindA == "number" or kindA == "string" then
        return a < b
    end
    return tostring(a) < tostring(b)
end

local function literal(value, depth, open)
    local kind = type(value)
    if kind == "string" then
        return quoted(value)
    end
    if kind ~= "table" then
        return tostring(value)
    end
    local meta = getmetatable(value)
    if type(meta) == "table" and rawget(meta, "__tostring") then
        return tostring(value)
    end
    if open[value] then
        return "{...}"
    end
    open[value] = true

    local parts = {}
    local count = 0
    while rawget(value, count + 1) ~= nil do
        count = count + 1
        parts[count] = literal(rawget(value, count), depth + 1, open)
    end
    local keys = {}
    for key in next, value do
        if not (type(key) == "number" and key >= 1 and key <= count and key % 1 == 0) then
            keys[#keys + 1] = key
        end
    end
    table.sort(keys, before)
    for _, key in ipairs(keys) do
        local name = key
        if type(key) ~= "string" or not string.match(key, "^[%a_][%w_]*$") or KEYWORDS[key] then
            name = "[" .. literal(key, depth + 1, open) .. "]"
        end
        parts[#parts + 1] = name .. " = " .. literal(rawget(value, key), depth + 1, open)
    end
    open[value] = nil

    if #parts == 0 then
        return "{}"
    end
    local line = "{ " .. table.concat(parts, ", ") .. " }"
    if #line + 4 * depth <= 100 and not string.find(line, "\n", 1, true) then
        return line
    end
    local inner = string.rep("    ", depth + 1)
    return "{\n" .. inner .. table.concat(parts, ",\n" .. inner) .. ",\n" .. string.rep("    ", depth) .. "}"
end

local function joined(...)
    local parts = {}
    for i = 1, select("#", ...) do
        parts[i] = tostring((select(i, ...)))
    end
    return table.concat(parts, "\t")
end

function print(...)
    if not put(joined(...)) and original then
        original(...)
    end
end

function exit()
    leave()
    error(LEAVING, 0)
end

local function finished(ran, ...)
    if not ran then
        local problem = ...
        if problem == LEAVING then
            return true
        end
        return false, tostring(problem)
    end
    local count = select("#", ...)
    if count == 0 then
        return true
    end
    local parts = {}
    for i = 1, count do
        parts[i] = literal((select(i, ...)), 0, {})
    end
    return true, table.concat(parts, "\t")
end

keep(function()
    local line = rawget(globals, "_console")
    rawset(globals, "_console", nil)
    return finished(pcall(line))
end)
)lua";

        //! the chunk's errors from its first line, without saying where: a line typed was all there was
        std::string tidied(std::string aError) {
            const std::string where = std::string(NAME) + ":1: ";

            if (aError.starts_with(where)) aError.erase(0, where.size());

            return aError;
        }

        //! whether a syntax error says the chunk stopped before it was finished, in either dialect's words
        bool unfinished(const std::string &aError) {
            return aError.ends_with("'<eof>'") || aError.ends_with("got <eof>");
        }

        bool blank(const std::string_view aText) {
            return aText.find_first_not_of(" \t\r\n") == std::string_view::npos;
        }

        std::string trimmed_start(const std::string &aText) {
            const auto start = aText.find_first_not_of(" \t\r\n");

            return start == std::string::npos ? std::string{} : aText.substr(start);
        }
    }

    struct console::impl final {
        //! what the closures registered in the environment share with the console, which may outlive it there
        struct shared final {
            std::vector<std::string> printed{};
            bool capturing{false};
            bool leaving{false};
        };

        environment &scripts;

        std::shared_ptr<shared> pShared{std::make_shared<shared>()};

        std::optional<function_reference> runner{};

        std::string chunk{};

        explicit impl(environment &aScripts) : scripts(aScripts) {}

        //! runs the chunk wrapped as the body of the function the runner calls, named aName in its errors
        output perform(const std::string &aWrapped, const std::string_view aName, const bool aTidy) {
            output out;

            if (const auto error = scripts.run(aWrapped, aName)) {
                out.error = aTidy ? tidied(*error) : *error;

                return out;
            }

            value_list_type results;

            pShared->capturing = true;

            const auto error = runner->call({}, results);

            pShared->capturing = false;

            out.printed = std::exchange(pShared->printed, {});

            if (error) {
                out.error = *error;

                return out;
            }

            const auto *const pRan = results.empty() ? nullptr : std::get_if<bool>(&results[0]);

            const auto *const pText = results.size() < 2 ? nullptr : std::get_if<std::string>(&results[1]);

            if (pRan && *pRan) out.result = pText ? std::optional<std::string>(*pText) : std::nullopt;
            else out.error = pText ? (aTidy ? tidied(*pText) : *pText) : std::string("the line failed, saying nothing");

            return out;
        }
    };

    console::console(environment &aEnvironment) : m_pImpl(std::make_unique<impl>(aEnvironment)) {
        auto &self = *m_pImpl;

        self.scripts.register_function(path{KEPT, "put"}, [pShared = self.pShared](std::string aText) {
            if (pShared->capturing) pShared->printed.push_back(std::move(aText));

            return pShared->capturing;
        });

        self.scripts.register_function(path{KEPT, "leave"}, [pShared = self.pShared]() {
            pShared->leaving = true;
        });

        self.scripts.register_function(path{KEPT, "keep"}, [pSelf = m_pImpl.get()](function_reference aRunner) {
            pSelf->runner = std::move(aRunner);
        });

        if (const auto error = self.scripts.run(CONSOLE_LUA, "console"))
            throw exception("the console's lua did not run: " + *error);

        if (!self.runner) throw exception("the console's lua gave no runner");
    }

    console::~console() = default;

    std::optional<console::output> console::enter(const std::string_view aLine) {
        auto &self = *m_pImpl;

        self.chunk += (self.chunk.empty() ? "" : "\n") + std::string(aLine);

        if (blank(self.chunk)) {
            self.chunk.clear();

            return output{};
        }

        const auto chunk = std::exchange(self.chunk, {});

        const bool oneLine = chunk.find('\n') == std::string::npos;

        const auto start = trimmed_start(chunk);

        std::vector<std::string> forms;

        if (start.starts_with("local ")) forms.push_back(start.substr(6));
        else forms.push_back("return " + chunk);

        forms.push_back(chunk);

        for (const auto &form : forms) {
            auto wrapped = std::string(KEPT) + " = function(...) " + form + "\nend";

            if (!self.scripts.validate_syntax(wrapped, NAME)) return self.perform(wrapped, NAME, oneLine);
        }

        if (const auto error = self.scripts.validate_syntax(chunk, NAME)) {
            if (unfinished(*error)) {
                self.chunk = chunk;

                return std::nullopt;
            }

            output out;

            out.error = oneLine ? tidied(*error) : *error;

            return out;
        }

        output out;

        out.error = "the line reads as lua, but not as a line the console can run";

        return out;
    }

    bool console::continuing() const {
        return !m_pImpl->chunk.empty();
    }

    void console::abandon() {
        m_pImpl->chunk.clear();
    }

    console::output console::run(const std::string_view aScript, const std::string_view aName) {
        return m_pImpl->perform(std::string(KEPT) + " = function(...) " + std::string(aScript) + "\nend", aName, false);
    }

    bool console::leaving() const {
        return m_pImpl->pShared->leaving;
    }
}
