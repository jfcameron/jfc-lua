// © Joseph Cameron - MIT License

#include <jfc/lua/internal.h>

#include <jfc/lua/exception.h>
#include <jfc/lua/key.h>
#include <jfc/lua/path.h>
#include <jfc/lua/data_table.h>

#include <algorithm>
#include <charconv>
#include <iomanip>
#include <limits>
#include <locale>
#include <cerrno>
#include <clocale>
#include <cmath>
#include <cstdlib>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>

namespace jfc::lua {
    std::optional<std::size_t> data_table::_array_slot(const double aKey, const std::size_t aSize) {
        if (!(aKey >= 1) || aKey > static_cast<double>(aSize)) return {};

        const auto index = static_cast<std::size_t>(aKey);

        if (static_cast<double>(index) != aKey) return {};

        return index - 1;
    }

    const data_table::value_type *data_table::_find(const key &aKey) const {
        return std::visit([this](auto &&aKeyValue) -> const value_type * {
            using key_value_type = std::decay_t<decltype(aKeyValue)>;

            if constexpr (std::is_same_v<key_value_type, double>) {
                if (std::isnan(aKeyValue)) return nullptr;

                if (const auto slot = _array_slot(aKeyValue, m_Array.size())) return &m_Array[*slot];

                const auto found = m_NumberFields.find(aKeyValue);

                return found == m_NumberFields.end() ? nullptr : &found->second;
            }
            else if constexpr (std::is_same_v<key_value_type, bool>) {
                const auto &field = m_BooleanFields[static_cast<std::size_t>(aKeyValue)];

                return field ? &*field : nullptr;
            }
            else {
                const auto found = m_StringFields.find(aKeyValue);

                return found == m_StringFields.end() ? nullptr : &found->second;
            }
        }, aKey.value());
    }

    void data_table::_assign(const key &aKey, value_type aValue) {
        std::visit([this, &aValue](auto &&aKeyValue) {
            using key_value_type = std::decay_t<decltype(aKeyValue)>;

            if constexpr (std::is_same_v<key_value_type, double>) {
                if (std::isnan(aKeyValue)) throw exception("a table key cannot be NaN: lua refuses one");

                const auto slot = _array_slot(aKeyValue, m_Array.size() + 1);

                if (!slot) { m_NumberFields[aKeyValue] = std::move(aValue); return; }

                if (*slot < m_Array.size()) { m_Array[*slot] = std::move(aValue); return; }

                m_Array.push_back(std::move(aValue));

                for (auto next = m_NumberFields.find(static_cast<double>(m_Array.size() + 1));
                     next != m_NumberFields.end();
                     next = m_NumberFields.find(static_cast<double>(m_Array.size() + 1))) {
                    m_Array.push_back(std::move(next->second));

                    m_NumberFields.erase(next);
                }
            }
            else if constexpr (std::is_same_v<key_value_type, bool>)
                m_BooleanFields[static_cast<std::size_t>(aKeyValue)] = std::move(aValue);
            else
                m_StringFields[aKeyValue] = std::move(aValue);
        }, aKey.value());
    }

    std::optional<double> data_table::get_number(const key &aKey) const {
        const auto *const found = _find(aKey);

        if (const auto *const value = found ? std::get_if<double>(found) : nullptr) return *value;

        return {};
    }

    std::optional<bool> data_table::get_boolean(const key &aKey) const {
        const auto *const found = _find(aKey);

        if (const auto *const value = found ? std::get_if<bool>(found) : nullptr) return *value;

        return {};
    }

    std::optional<std::string> data_table::get_string(const key &aKey) const {
        const auto *const found = _find(aKey);

        if (const auto *const value = found ? std::get_if<std::string>(found) : nullptr) return *value;

        return {};
    }

    std::shared_ptr<const data_table> data_table::get_data_table(const key &aKey) const {
        const auto *const found = _find(aKey);

        if (const auto *const value = found ? std::get_if<std::shared_ptr<const data_table>>(found) : nullptr)
            return *value;

        return {};
    }

    std::optional<data_table::value_type> data_table::get(const key &aKey) const {
        if (const auto *const found = _find(aKey)) return *found;

        return {};
    }

    void data_table::set(const key &aKey, const double aValue) { _assign(aKey, aValue); }

    void data_table::set(const key &aKey, const bool aValue) { _assign(aKey, aValue); }

    void data_table::set(const key &aKey, std::string aValue) { _assign(aKey, std::move(aValue)); }

    void data_table::set(const key &aKey, const char *const aValue) { _assign(aKey, std::string(aValue)); }

    void data_table::set(const key &aKey, const data_table &aValue) {
        _assign(aKey, std::make_shared<const data_table>(aValue));
    }

    void data_table::set(const key &aKey, value_type aValue) {
        if (const auto *const pTable = std::get_if<std::shared_ptr<const data_table>>(&aValue); pTable && !*pTable)
            throw exception("a table cannot hold a null table");

        _assign(aKey, std::move(aValue));
    }

    void data_table::erase(const key &aKey) {
        std::visit([this](auto &&aKeyValue) {
            using key_value_type = std::decay_t<decltype(aKeyValue)>;

            if constexpr (std::is_same_v<key_value_type, double>) {
                if (std::isnan(aKeyValue)) return;

                const auto slot = _array_slot(aKeyValue, m_Array.size());

                if (!slot) { m_NumberFields.erase(aKeyValue); return; }

                for (std::size_t i = *slot + 1; i < m_Array.size(); ++i)
                    m_NumberFields[static_cast<double>(i + 1)] = std::move(m_Array[i]);

                m_Array.resize(*slot);
            }
            else if constexpr (std::is_same_v<key_value_type, bool>)
                m_BooleanFields[static_cast<std::size_t>(aKeyValue)].reset();
            else m_StringFields.erase(aKeyValue);
        }, aKey.value());
    }

    bool data_table::contains(const key &aKey) const { return _find(aKey); }

    std::size_t data_table::size() const {
        std::size_t total = m_Array.size() + m_NumberFields.size() + m_StringFields.size();

        for (const auto &field : m_BooleanFields) if (field) ++total;

        return total;
    }

    bool data_table::empty() const { return size() == 0; }

    std::vector<key> data_table::keys() const {
        std::vector<key> out;

        out.reserve(size());

        auto sparse = m_NumberFields.begin();

        std::size_t dense = 0;

        while (sparse != m_NumberFields.end() || dense < m_Array.size()) {
            const auto denseKey = static_cast<double>(dense + 1);

            if (dense < m_Array.size() && (sparse == m_NumberFields.end() || denseKey < sparse->first)) {
                out.push_back(denseKey);

                ++dense;
            }
            else out.push_back((sparse++)->first);
        }

        for (std::size_t i = 0; i < m_BooleanFields.size(); ++i)
            if (m_BooleanFields[i]) out.push_back(static_cast<bool>(i));

        for (const auto &field : m_StringFields) out.push_back(field.first);

        return out;
    }

    namespace {
        constexpr const char *RESERVED[] = {
            "and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto", "if", "in",
            "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"
        };

        [[nodiscard]] constexpr bool _is_digit(const char aCharacter) { return aCharacter >= '0' && aCharacter <= '9'; }

        [[nodiscard]] constexpr bool _is_hex_digit(const char aCharacter) {
            return _is_digit(aCharacter) || (aCharacter >= 'a' && aCharacter <= 'f') || (aCharacter >= 'A' && aCharacter <= 'F');
        }

        [[nodiscard]] constexpr bool _is_name_start(const char aCharacter) {
            return (aCharacter >= 'a' && aCharacter <= 'z') || (aCharacter >= 'A' && aCharacter <= 'Z') || aCharacter == '_';
        }

        [[nodiscard]] constexpr bool _is_name_char(const char aCharacter) { return _is_name_start(aCharacter) || _is_digit(aCharacter); }

        [[nodiscard]] constexpr bool _is_space(const char aCharacter) {
            return aCharacter == ' ' || aCharacter == '\t' || aCharacter == '\n' || aCharacter == '\v' || aCharacter == '\f' || aCharacter == '\r';
        }

        [[nodiscard]] bool _is_bare_key(const std::string &aName) {
            if (aName.empty()) return false;

            if (!_is_name_start(aName.front())) return false;

            for (const char c : aName) if (!_is_name_char(c)) return false;

            for (const auto *const reserved : RESERVED) if (aName == reserved) return false;

            return true;
        }

        std::optional<std::pair<double, std::size_t>> _read_number(const std::string_view aText) {
            std::size_t at = 0;

            const auto is = [&](const char aWhich) { return at < aText.size() && aText[at] == aWhich; };

            const auto starts = [&](const std::string_view aWord) { return aText.substr(at, aWord.size()) == aWord; };

            const auto digits = [&](bool (*const aIsDigit)(char)) {
                const auto start = at;

                while (at < aText.size() && aIsDigit(aText[at])) ++at;

                return at - start;
            };

            const bool negative = is('-');

            if (negative || is('+')) ++at;

            const auto signed_by = [&](const double aMagnitude) {
                return std::make_pair(negative ? -aMagnitude : aMagnitude, at);
            };

            if (starts("nan")) {
                at += 3;

                if (is('(')) {
                    const auto closing = aText.find(')', at);

                    if (closing != std::string_view::npos) at = closing + 1;
                }

                return signed_by(std::numeric_limits<double>::quiet_NaN());
            }

            if (starts("inf")) {
                at += starts("infinity") ? 8 : 3;

                return signed_by(std::numeric_limits<double>::infinity());
            }

            if (starts("0x") || starts("0X")) {
                at += 2;

                const auto start = at;

                if (!digits(_is_hex_digit)) return {};

                double magnitude = 0;

                for (const char c : aText.substr(start, at - start))
                    magnitude = magnitude * 16 + (_is_digit(c) ? c - '0' : (c | 0x20) - 'a' + 10);

                return signed_by(magnitude);
            }

            const auto start = at;

            auto count = digits(_is_digit);

            if (is('.')) {
                ++at;

                count += digits(_is_digit);
            }

            if (!count) return {};

            if (is('e') || is('E')) {
                const auto mantissaEnd = at;

                ++at;

                if (is('-') || is('+')) ++at;

                if (!digits(_is_digit)) at = mantissaEnd;
            }

            const auto spelt = aText.substr(start, at - start);

            double magnitude = 0;

#if defined(__cpp_lib_to_chars)
            if (std::from_chars(spelt.data(), spelt.data() + spelt.size(), magnitude).ec != std::errc{}) return {};
#else
            // libc++ has no floating from_chars macro, and its streams fail subnormals: read as lua does, by strtod
            std::string spelling(spelt);

            if (const auto point = spelling.find('.'); point != std::string::npos)
                spelling.replace(point, 1, std::localeconv()->decimal_point);

            char *end = nullptr;

            errno = 0;

            magnitude = std::strtod(spelling.c_str(), &end);

            if (end != spelling.c_str() + spelling.size()) return {};

            if (errno == ERANGE && (magnitude == 0 || std::isinf(magnitude))) return {};
#endif

            return signed_by(magnitude);
        }

        void _write_number(std::ostream &aOut, const double aValue) {
            if (std::isnan(aValue)) { aOut << "0/0"; return; }

            if (std::isinf(aValue)) { aOut << (aValue > 0 ? "1/0" : "-1/0"); return; }

            if (double whole = 0; std::modf(aValue, &whole) == 0.0
                && std::fabs(whole) <= 9007199254740992.0) {
                std::ostringstream tried;

                tried.imbue(std::locale::classic());

                tried << std::fixed << std::setprecision(0) << (whole == 0 ? 0.0 : whole);

                aOut << tried.str();

                return;
            }

            for (int digits = 6; digits < 17; ++digits) {
                std::ostringstream tried;

                tried.imbue(std::locale::classic());

                tried << std::setprecision(digits) << aValue;

                if (const auto back = _read_number(tried.str()); back && back->first == aValue) {
                    aOut << tried.str();

                    return;
                }
            }

            std::ostringstream tried;

            tried.imbue(std::locale::classic());

            tried << std::setprecision(17) << aValue;

            aOut << tried.str();
        }

        void _write_quoted(std::ostream &aOut, const std::string_view aText) {
            aOut << '"';

            for (const char c : aText) {
                switch (c) {
                    case '"':  aOut << "\\\""; break;
                    case '\\': aOut << "\\\\"; break;
                    case '\n': aOut << "\\n"; break;
                    case '\r': aOut << "\\r"; break;
                    case '\t': aOut << "\\t"; break;

                    default:
                        if (static_cast<unsigned char>(c) < 0x20) {
                            const auto previous = aOut.fill('0');

                            aOut << "\\" << std::setw(3)
                                << static_cast<int>(static_cast<unsigned char>(c));

                            aOut.fill(previous);
                        }
                        else aOut << c;
                }
            }

            aOut << '"';
        }
    }

    void detail::write_number(std::ostream &aOut, const double aValue) { _write_number(aOut, aValue); }

    std::string string_literal(const std::string_view aText) {
        std::ostringstream out;

        _write_quoted(out, aText);

        return out.str();
    }

    std::optional<std::pair<double, std::size_t>> detail::read_number(const std::string_view aText) {
        return _read_number(aText);
    }

    namespace {
        class literal_reader final {
        public:
            literal_reader(const std::string &aText) : m_Text(aText) {}

            [[nodiscard]] data_table read_table()
            {
                expect('{');

                if (++m_Depth > data_table::MAXIMUM_DEPTH)
                    fail("nesting deeper than " + std::to_string(data_table::MAXIMUM_DEPTH) + " levels");

                data_table out;

                if (peek() == '}') { ++m_At; --m_Depth; return out; }

                double position = 0;

                std::set<double> listed;

                for (;;)
                {
                    if (is_listed_value()) {
                        const key field(++position);

                        listed.insert(position);

                        read_value_into(out, field);
                    }
                    else {
                        const auto field = read_key();

                        expect('=');

                        if (field.is_number() && listed.count(std::get<double>(field.value()))) {
                            data_table ignored;

                            read_value_into(ignored, field);
                        }
                        else read_value_into(out, field);
                    }

                    if (peek() == ',') {
                        ++m_At;

                        if (peek() == '}') break;

                        continue;
                    }

                    break;
                }

                expect('}');

                --m_Depth;

                return out;
            }

            void expect_end() { if (peek() != '\0') fail("trailing characters"); }

            void begin() { skip_return(); }


        private:
            [[noreturn]] void fail(const std::string &aWhy) const {
                throw exception("could not parse a data_table at character "
                    + std::to_string(m_At) + ": " + aWhy);
            }

            [[nodiscard]] char peek() {
                m_At = skipped(m_At);

                return m_At < m_Text.size() ? m_Text[m_At] : '\0';
            }

            [[nodiscard]] std::size_t skipped(std::size_t aAt) const {
                for (;;) {
                    while (aAt < m_Text.size() && _is_space(m_Text[aAt])) ++aAt;

                    if (m_Text.compare(aAt, 2, "--") != 0) return aAt;

                    while (aAt < m_Text.size() && m_Text[aAt] != '\n') ++aAt;
                }
            }

            void skip_return() {
                const auto at = skipped(m_At);

                if (m_Text.compare(at, 6, "return") != 0) return;

                const auto after = at + 6;

                if (after < m_Text.size()
                    && _is_name_char(m_Text[after]))
                    return;

                m_At = after;
            }

            void expect(const char aCharacter) {
                if (peek() != aCharacter) fail(std::string("expected '") + aCharacter + "'");

                ++m_At;
            }

            [[nodiscard]] std::string read_quoted() {
                expect('"');

                std::string out;

                while (m_At < m_Text.size() && m_Text[m_At] != '"') {
                    if (m_Text[m_At] != '\\') { out += m_Text[m_At++]; continue; }

                    if (++m_At >= m_Text.size()) fail("a string ends in an escape");

                    const char escaped = m_Text[m_At++];

                    switch (escaped) {
                        case 'n': out += '\n'; break;
                        case 'r': out += '\r'; break;
                        case 't': out += '\t'; break;
                        case '"': out += '"'; break;
                        case '\\': out += '\\'; break;

                        default:
                            if (!_is_digit(escaped))
                                fail(std::string("unknown escape \\") + escaped);
                            {
                                int code = escaped - '0';

                                for (int i = 0; i < 2 && m_At < m_Text.size()
                                    && _is_digit(m_Text[m_At]); ++i)
                                    code = code * 10 + (m_Text[m_At++] - '0');

                                out += static_cast<char>(code);
                            }
                    }
                }

                expect('"');

                return out;
            }

            [[nodiscard]] bool is_listed_value() {
                const char next = peek();

                if (next == '[') return false;

                if (!_is_name_start(next)) return true;

                auto at = m_At;

                while (at < m_Text.size()
                    && _is_name_char(m_Text[at]))
                    ++at;

                at = skipped(at);

                return !(at < m_Text.size() && m_Text[at] == '=');
            }

            [[nodiscard]] key read_key() {
                if (peek() != '[') {
                    const auto start = m_At;

                    while (m_At < m_Text.size()
                        && _is_name_char(m_Text[m_At]))
                        ++m_At;

                    if (m_At == start) fail("expected a key");

                    return key(m_Text.substr(start, m_At - start));
                }

                ++m_At;

                key out = 0.0;

                if (peek() == '"') out = read_quoted();
                else if (m_Text.compare(m_At, 4, "true") == 0) { m_At += 4; out = true; }
                else if (m_Text.compare(m_At, 5, "false") == 0) { m_At += 5; out = false; }
                else out = read_number();

                expect(']');

                return out;
            }

            [[nodiscard]] double read_number() {
                const auto number = _read_number(std::string_view(m_Text).substr(m_At));

                if (!number) fail("expected a number");

                const double value = number->first;

                m_At += number->second;

                if (peek() != '/') return value;

                ++m_At;

                if (peek() != '0' || (value != 0 && value != 1 && value != -1)) fail("only 0/0, 1/0 and -1/0 divide");

                ++m_At;

                if (value == 0) return std::numeric_limits<double>::quiet_NaN();

                return value * std::numeric_limits<double>::infinity();
            }

            void read_value_into(data_table &aOut, const key &aKey) {
                switch (peek()) {
                    case '"': aOut.set(aKey, read_quoted()); return;
                    case '{': aOut.set(aKey, read_table()); return;

                    default: break;
                }

                if (m_Text.compare(m_At, 4, "true") == 0) { m_At += 4; aOut.set(aKey, true); return; }
                if (m_Text.compare(m_At, 5, "false") == 0) { m_At += 5; aOut.set(aKey, false); return; }

                aOut.set(aKey, read_number());
            }

            const std::string &m_Text;
            std::size_t m_At = 0;
            std::size_t m_Depth = 0;
        };
    }

    void data_table::_write(std::ostream &aOut, const std::size_t aIndent, const std::size_t aDepth) const {
        const auto fields = keys();

        if (fields.empty()) { aOut << "{}"; return; }

        const bool lined = aIndent > 0;
        const std::string inner(lined ? aIndent * (aDepth + 1) : 0, ' '), outer(lined ? aIndent * aDepth : 0, ' ');
        const char *const equals = lined ? " = " : "=";

        aOut << (lined ? "{\n" : "{");

        std::size_t remaining = fields.size();

        for (const auto &field : fields) {
            aOut << inner;

            if (field.is_number()) {
                aOut << "[";

                _write_number(aOut, std::get<double>(field.value()));

                aOut << "]" << equals;
            }
            else if (field.is_boolean())
                aOut << "[" << (std::get<bool>(field.value()) ? "true" : "false") << "]" << equals;
            else {
                const auto &name = std::get<std::string>(field.value());

                if (_is_bare_key(name)) aOut << name << equals;
                else {
                    aOut << "[";

                    _write_quoted(aOut, name);

                    aOut << "]" << equals;
                }
            }

            std::visit([&](auto &&aHeld) {
                using held_type = std::decay_t<decltype(aHeld)>;

                if constexpr (std::is_same_v<held_type, double>) _write_number(aOut, aHeld);
                else if constexpr (std::is_same_v<held_type, bool>) aOut << (aHeld ? "true" : "false");
                else if constexpr (std::is_same_v<held_type, std::string>) _write_quoted(aOut, aHeld);
                else if constexpr (std::is_same_v<held_type, std::shared_ptr<const data_table>>) {
                    if (!aHeld) throw exception("table operator<<: null subtable");

                    aHeld->_write(aOut, aIndent, aDepth + 1);
                }
                else throw exception("table operator<<: unsupported type");
            }, *_find(field));

            if (lined) aOut << ",\n";
            else if (--remaining) aOut << ",";
        }

        aOut << outer << "}";
    }

    std::ostream &operator<<(std::ostream &aOut, const data_table &aValue) {
        std::ostringstream stream;

        aValue._write(stream, 0, 0);

        return aOut << stream.str();
    }

    std::string data_table::to_string(const std::size_t aIndent) const {
        std::ostringstream out;

        _write(out, aIndent, 0);

        return out.str();
    }

    data_table data_table::from_string(const std::string &aText) {
        literal_reader reader(aText);

        reader.begin();

        auto out = reader.read_table();

        reader.expect_end();

        return out;
    }

    void data_table::push_to_lua_state(lua_State *L) const {
        if (!backend::check_stack(L, 3))
            throw exception("data_table::push_to_lua_state: nested too deep for the lua stack");

        lua_newtable(L);

        const auto push_value = [L](const value_type &aValue) {
            std::visit([L](auto &&aHeld) {
                using held_type = std::decay_t<decltype(aHeld)>;

                if constexpr (std::is_same_v<held_type, double>) lua_pushnumber(L, aHeld);
                else if constexpr (std::is_same_v<held_type, bool>) lua_pushboolean(L, aHeld);
                else if constexpr (std::is_same_v<held_type, std::string>) lua_pushlstring(L, aHeld.data(), aHeld.size());
                else if constexpr (std::is_same_v<held_type, std::shared_ptr<const data_table>>)
                {
                    if (!aHeld) throw exception("data_table::push_to_lua_state: null subtable");

                    aHeld->push_to_lua_state(L);
                }
                else throw exception("data_table::push_to_lua_state: unsupported value type");
            }, aValue);

            lua_rawset(L, -3);
        };

        for (std::size_t i = 0; i < m_Array.size(); ++i) {
            lua_pushnumber(L, static_cast<double>(i + 1));
            push_value(m_Array[i]);
        }

        for (const auto &[key, value] : m_NumberFields) {
            lua_pushnumber(L, key);
            push_value(value);
        }

        for (std::size_t i = 0; i < m_BooleanFields.size(); ++i) {
            if (!m_BooleanFields[i]) continue;

            lua_pushboolean(L, static_cast<int>(i));
            push_value(*m_BooleanFields[i]);
        }

        for (const auto &[key, value] : m_StringFields) {
            lua_pushlstring(L, key.data(), key.size());
            push_value(value);
        }
    }

    struct data_table::read_frame final {
        const read_frame *parent;
        const key *segment;
    };

    struct data_table::read_context final {
        unsupported policy;

        const read_frame *deepest = nullptr;

        std::vector<const void *> ancestors;
    };

    void data_table::_reject(const read_context &aContext, const std::string &aWhy) {
        if (aContext.policy == unsupported::skip) return;

        std::vector<key> segments;

        for (const auto *frame = aContext.deepest; frame; frame = frame->parent)
            segments.push_back(*frame->segment);

        std::reverse(segments.begin(), segments.end());

        std::stringstream where;

        if (segments.empty()) where << "the table";
        else where << path(segments);

        throw exception("table: " + where.str() + " " + aWhy);
    }

    std::optional<key> data_table::_to_key(lua_State *L, const int aIndex, const read_context &aContext) {
        switch (lua_type(L, aIndex)) {
            case LUA_TSTRING: {
                std::size_t length = 0;
                const char *const text = lua_tolstring(L, aIndex, &length);

                return key(std::string(text, length));
            }
            case LUA_TNUMBER:  return key(lua_tonumber(L, aIndex));
            case LUA_TBOOLEAN: return key(static_cast<bool>(lua_toboolean(L, aIndex)));

            default:
                _reject(aContext, std::string("has a key of type ") + lua_typename(L, lua_type(L, aIndex))
                    + ", and only number, boolean and string keys can be stored");

                return {};
        }
    }

    std::optional<data_table::value_type> data_table::_to_value(lua_State *L, const int aIndex,
        read_context &aContext) {
        switch (lua_type(L, aIndex))
        {
            case LUA_TSTRING: {
                std::size_t length = 0;
                const char *const text = lua_tolstring(L, aIndex, &length);

                return value_type(std::string(text, length));
            }
            case LUA_TNUMBER:  return value_type(lua_tonumber(L, aIndex));
            case LUA_TBOOLEAN: return value_type(static_cast<bool>(lua_toboolean(L, aIndex)));

            case LUA_TTABLE:
            {
                const void *const identity = lua_topointer(L, aIndex);

                if (std::find(aContext.ancestors.begin(), aContext.ancestors.end(), identity)
                    != aContext.ancestors.end())
                {
                    _reject(aContext, "reaches a table that already contains it, which cannot be "
                        "written down");

                    return {};
                }

                auto nested = std::make_shared<data_table>();

                nested->_read(L, aIndex, aContext);

                return value_type(std::move(nested));
            }

            default:
                _reject(aContext, std::string("holds a ") + lua_typename(L, lua_type(L, aIndex))
                    + ", which cannot be stored");

                return {};
        }
    }

    void data_table::_read(lua_State *L, const int aIndex, read_context &aContext) {
        if (!lua_istable(L, aIndex)) throw exception("index must point to a table");

        if (aContext.ancestors.size() >= MAXIMUM_DEPTH)
            throw exception("table: nesting deeper than " + std::to_string(MAXIMUM_DEPTH)
                + " levels cannot be stored");

        if (!backend::check_stack(L, 5))
            throw exception("table: the lua stack cannot grow enough to read this table");

        aContext.ancestors.push_back(lua_topointer(L, aIndex));

        lua_pushvalue(L, aIndex);

        lua_pushnil(L);
        while (lua_next(L, -2)) {
            lua_pushvalue(L, -2);

            const auto parsedKey = _to_key(L, -1, aContext);

            lua_pop(L, 1);

            if (parsedKey) {
                const read_frame frame{aContext.deepest, &*parsedKey};

                aContext.deepest = &frame;

                auto parsedValue = _to_value(L, -1, aContext);

                aContext.deepest = frame.parent;

                if (parsedValue) _assign(*parsedKey, std::move(*parsedValue));
            }

            lua_pop(L, 1);
        }

        lua_pop(L, 1);

        aContext.ancestors.pop_back();
    }

    data_table::data_table(lua_State *L, int aIndex, const unsupported aPolicy)
    {
        read_context context;

        context.policy = aPolicy;

        _read(L, aIndex, context);
    }
}
