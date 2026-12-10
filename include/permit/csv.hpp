#pragma once

#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace permit {

inline std::string read_text_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open file: " + path.string());
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

inline std::vector<std::string> parse_csv_line(const std::string& line) {
    std::vector<std::string> fields;
    std::string field;
    bool quoted = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (quoted) {
            if (c == '"') {
                if (i + 1 < line.size() && line[i + 1] == '"') {
                    field.push_back('"');
                    ++i;
                } else {
                    quoted = false;
                }
            } else {
                field.push_back(c);
            }
        } else if (c == '"') {
            quoted = true;
        } else if (c == ',') {
            fields.push_back(field);
            field.clear();
        } else {
            field.push_back(c);
        }
    }
    fields.push_back(field);
    return fields;
}

inline std::vector<std::vector<std::string>> read_csv_rows(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open CSV: " + path.string());
    std::vector<std::vector<std::string>> rows;
    std::string line;
    bool first = true;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        if (first) {
            // A UTF-8 BOM must not become part of the first header.
            if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xef &&
                static_cast<unsigned char>(line[1]) == 0xbb &&
                static_cast<unsigned char>(line[2]) == 0xbf) {
                line.erase(0, 3);
            }
            first = false;
        }
        rows.push_back(parse_csv_line(line));
    }
    return rows;
}

inline std::vector<std::map<std::string, std::string>> read_csv_maps(
    const std::filesystem::path& path) {
    const auto rows = read_csv_rows(path);
    if (rows.empty()) return {};
    std::vector<std::map<std::string, std::string>> result;
    result.reserve(rows.size() - 1);
    for (std::size_t r = 1; r < rows.size(); ++r) {
        if (rows[r].size() == 1 && rows[r][0].empty()) continue;
        std::map<std::string, std::string> row;
        for (std::size_t c = 0; c < rows[0].size(); ++c) {
            row[rows[0][c]] = c < rows[r].size() ? rows[r][c] : "";
        }
        result.push_back(std::move(row));
    }
    return result;
}

inline double csv_number(const std::map<std::string, std::string>& row,
                         const std::string& key, double fallback = 0.0) {
    auto it = row.find(key);
    if (it == row.end() || it->second.empty()) return fallback;
    try {
        std::size_t used = 0;
        double value = std::stod(it->second, &used);
        if (used != it->second.size()) return fallback;
        return value;
    } catch (...) {
        return fallback;
    }
}

}  // namespace permit
