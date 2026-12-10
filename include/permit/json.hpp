#pragma once

#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace permit {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool bool_value = false;
    double number_value = 0.0;
    std::string string_value;
    std::vector<Json> array_value;
    std::map<std::string, Json> object_value;

    Json() = default;
    Json(Type type_value) : type(type_value) {}
    Json(std::nullptr_t) : type(Type::Null) {}
    Json(bool v) : type(Type::Bool), bool_value(v) {}
    Json(int v) : type(Type::Number), number_value(static_cast<double>(v)) {}
    Json(long long v) : type(Type::Number), number_value(static_cast<double>(v)) {}
    Json(double v) : type(Type::Number), number_value(v) {}
    Json(const char* v) : type(Type::String), string_value(v) {}
    Json(const std::string& v) : type(Type::String), string_value(v) {}

    static Json parse_file(const std::filesystem::path& path) {
        std::ifstream in(path, std::ios::binary);
        if (!in) throw std::runtime_error("cannot open JSON file: " + path.string());
        std::ostringstream buffer;
        buffer << in.rdbuf();
        return parse(buffer.str());
    }

    static Json parse(const std::string& text) {
        Parser parser(text);
        parser.skip_ws();
        Json value = parser.parse_value();
        parser.skip_ws();
        if (parser.pos != text.size()) throw std::runtime_error("JSON has trailing data");
        return value;
    }

    bool is_object() const { return type == Type::Object; }
    bool is_array() const { return type == Type::Array; }
    bool is_string() const { return type == Type::String; }
    bool is_number() const { return type == Type::Number; }
    bool is_bool() const { return type == Type::Bool; }
    bool is_null() const { return type == Type::Null; }

    bool contains(const std::string& key) const {
        return is_object() && object_value.find(key) != object_value.end();
    }

    const Json& at(const std::string& key) const {
        if (!is_object()) throw std::runtime_error("JSON value is not an object");
        auto it = object_value.find(key);
        if (it == object_value.end()) throw std::runtime_error("missing JSON key: " + key);
        return it->second;
    }

    const Json* find(const std::string& key) const {
        if (!is_object()) return nullptr;
        auto it = object_value.find(key);
        return it == object_value.end() ? nullptr : &it->second;
    }

    std::string as_string(const std::string& fallback = "") const {
        return is_string() ? string_value : fallback;
    }

    double as_number(const double fallback = 0.0) const {
        return is_number() ? number_value : fallback;
    }

    int as_int(const int fallback = 0) const {
        return is_number() ? static_cast<int>(std::lround(number_value)) : fallback;
    }

    bool as_bool(const bool fallback = false) const {
        return is_bool() ? bool_value : fallback;
    }

    std::vector<std::string> as_string_array() const {
        std::vector<std::string> out;
        if (!is_array()) return out;
        for (const auto& item : array_value) out.push_back(item.as_string());
        return out;
    }

    std::vector<double> as_number_array() const {
        std::vector<double> out;
        if (!is_array()) return out;
        for (const auto& item : array_value) out.push_back(item.as_number());
        return out;
    }

    std::array<double, 2> as_pair() const {
        if (!is_array() || array_value.size() != 2)
            throw std::runtime_error("expected a two-element numeric array");
        return {array_value[0].as_number(), array_value[1].as_number()};
    }

    std::string dump(const int indent = 0) const {
        std::ostringstream out;
        write(out, indent, 0);
        return out.str();
    }

private:
    class Parser {
    public:
        explicit Parser(const std::string& text) : text_(text) {}
        std::size_t pos = 0;

        void skip_ws() {
            while (pos < text_.size() &&
                   std::isspace(static_cast<unsigned char>(text_[pos]))) ++pos;
        }

        Json parse_value() {
            skip_ws();
            if (pos >= text_.size()) throw std::runtime_error("unexpected end of JSON");
            const char c = text_[pos];
            if (c == '{') return parse_object();
            if (c == '[') return parse_array();
            if (c == '"') return Json(parse_string());
            if (c == 't' || c == 'f') return parse_bool();
            if (c == 'n') return parse_null();
            return parse_number();
        }

    private:
        const std::string& text_;

        Json parse_object() {
            expect('{');
            Json object;
            object.type = Type::Object;
            skip_ws();
            if (peek() == '}') { ++pos; return object; }
            while (true) {
                skip_ws();
                std::string key = parse_string();
                skip_ws();
                expect(':');
                Json value = parse_value();
                object.object_value.emplace(std::move(key), std::move(value));
                skip_ws();
                char c = get();
                if (c == '}') break;
                if (c != ',') throw std::runtime_error("expected ',' or '}' in JSON object");
            }
            return object;
        }

        Json parse_array() {
            expect('[');
            Json array;
            array.type = Type::Array;
            skip_ws();
            if (peek() == ']') { ++pos; return array; }
            while (true) {
                array.array_value.push_back(parse_value());
                skip_ws();
                char c = get();
                if (c == ']') break;
                if (c != ',') throw std::runtime_error("expected ',' or ']' in JSON array");
            }
            return array;
        }

        std::string parse_string() {
            expect('"');
            std::string result;
            while (pos < text_.size()) {
                char c = text_[pos++];
                if (c == '"') return result;
                if (c == '\\') {
                    if (pos >= text_.size()) throw std::runtime_error("bad JSON escape");
                    char e = text_[pos++];
                    switch (e) {
                        case '"': result.push_back('"'); break;
                        case '\\': result.push_back('\\'); break;
                        case '/': result.push_back('/'); break;
                        case 'b': result.push_back('\b'); break;
                        case 'f': result.push_back('\f'); break;
                        case 'n': result.push_back('\n'); break;
                        case 'r': result.push_back('\r'); break;
                        case 't': result.push_back('\t'); break;
                        case 'u': {
                            if (pos + 4 > text_.size()) throw std::runtime_error("bad \\u escape");
                            unsigned code = static_cast<unsigned>(
                                std::stoul(text_.substr(pos, 4), nullptr, 16));
                            pos += 4;
                            append_utf8(result, code);
                            break;
                        }
                        default: throw std::runtime_error("unsupported JSON escape");
                    }
                } else {
                    result.push_back(c);
                }
            }
            throw std::runtime_error("unterminated JSON string");
        }

        Json parse_bool() {
            if (text_.compare(pos, 4, "true") == 0) { pos += 4; return Json(true); }
            if (text_.compare(pos, 5, "false") == 0) { pos += 5; return Json(false); }
            throw std::runtime_error("invalid JSON boolean");
        }

        Json parse_null() {
            if (text_.compare(pos, 4, "null") == 0) { pos += 4; return Json(nullptr); }
            throw std::runtime_error("invalid JSON null");
        }

        Json parse_number() {
            std::size_t start = pos;
            if (peek() == '-' || peek() == '+') ++pos;
            bool digit = false;
            while (pos < text_.size()) {
                char c = text_[pos];
                if ((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' ||
                    c == '+' || c == '-') {
                    if (c >= '0' && c <= '9') digit = true;
                    ++pos;
                } else break;
            }
            if (!digit) throw std::runtime_error("invalid JSON number");
            return Json(std::stod(text_.substr(start, pos - start)));
        }

        char peek() const { return pos < text_.size() ? text_[pos] : '\0'; }
        char get() { return pos < text_.size() ? text_[pos++] : '\0'; }
        void expect(char expected) {
            skip_ws();
            char c = get();
            if (c != expected) throw std::runtime_error(std::string("expected '") + expected + "'");
        }

        static void append_utf8(std::string& out, unsigned code) {
            if (code <= 0x7f) out.push_back(static_cast<char>(code));
            else if (code <= 0x7ff) {
                out.push_back(static_cast<char>(0xc0 | (code >> 6)));
                out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
            } else if (code <= 0xffff) {
                out.push_back(static_cast<char>(0xe0 | (code >> 12)));
                out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
                out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
            } else {
                out.push_back(static_cast<char>(0xf0 | (code >> 18)));
                out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3f)));
                out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
                out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
            }
        }
    };

    void write(std::ostream& out, int indent, int level) const {
        const std::string pad(level * indent, ' ');
        const std::string child_pad((level + 1) * indent, ' ');
        switch (type) {
            case Type::Null: out << "null"; break;
            case Type::Bool: out << (bool_value ? "true" : "false"); break;
            case Type::Number: {
                if (!std::isfinite(number_value)) throw std::runtime_error("non-finite JSON number");
                std::ostringstream num;
                num.precision(17);
                num << number_value;
                out << num.str();
                break;
            }
            case Type::String: write_string(out, string_value); break;
            case Type::Array:
                if (array_value.empty()) { out << "[]"; break; }
                out << "[\n";
                for (std::size_t i = 0; i < array_value.size(); ++i) {
                    out << child_pad;
                    array_value[i].write(out, indent, level + 1);
                    if (i + 1 != array_value.size()) out << ',';
                    out << '\n';
                }
                out << pad << ']';
                break;
            case Type::Object:
                if (object_value.empty()) { out << "{}"; break; }
                out << "{\n";
                std::size_t i = 0;
                for (const auto& [key, value] : object_value) {
                    out << child_pad;
                    write_string(out, key);
                    out << ": ";
                    value.write(out, indent, level + 1);
                    if (++i != object_value.size()) out << ',';
                    out << '\n';
                }
                out << pad << '}';
                break;
        }
    }

    static void write_string(std::ostream& out, const std::string& value) {
        out << '"';
        for (unsigned char c : value) {
            switch (c) {
                case '"': out << "\\\""; break;
                case '\\': out << "\\\\"; break;
                case '\b': out << "\\b"; break;
                case '\f': out << "\\f"; break;
                case '\n': out << "\\n"; break;
                case '\r': out << "\\r"; break;
                case '\t': out << "\\t"; break;
                default:
                    if (c < 0x20) {
                        static const char hex[] = "0123456789abcdef";
                        out << "\\u00" << hex[c >> 4] << hex[c & 15];
                    } else out << static_cast<char>(c);
            }
        }
        out << '"';
    }
};

inline Json json_from_file(const std::string& path) { return Json::parse_file(path); }

}  // namespace permit
