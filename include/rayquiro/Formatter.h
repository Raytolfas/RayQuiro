#pragma once

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

class Formatter {
public:
    static std::string formatSource(const std::string& source) {
        if (source.empty()) {
            return "";
        }
        const bool hadTrailingNewline = (source.back() == '\n' || source.back() == '\r');
        std::vector<std::string> lines = splitLines(source);
        std::ostringstream output;
        int indent = 0;
        bool inBlockComment = false;
        bool inTripleString = false;
        bool inBacktick = false;

        for (size_t i = 0; i < lines.size(); ++i) {
            const std::string& rawLine = lines[i];
            const bool insideMultiline = inBlockComment || inTripleString || inBacktick;

            if (insideMultiline) {
                output << rawLine;
                scanLineState(rawLine, inBlockComment, inTripleString, inBacktick);
            } else {
                std::string line = trim(rawLine);
                if (!line.empty()) {
                    const int leadingClosers = countLeadingClosers(line);
                    const int safeIndent = std::max(0, indent - leadingClosers);
                    output << std::string(static_cast<size_t>(safeIndent) * 4, ' ') << line;

                    int opens = 0;
                    int closes = 0;
                    countCodeBraces(line, inBlockComment, inTripleString, inBacktick, opens, closes);
                    indent = std::max(0, safeIndent + opens - std::max(0, closes - leadingClosers));
                }
            }

            if (i + 1 < lines.size() || hadTrailingNewline) {
                output << '\n';
            }
        }

        return output.str();
    }

    static bool checkFile(const std::filesystem::path& filePath) {
        std::ifstream input(filePath, std::ios::binary);
        if (!input) {
            throw std::runtime_error("Cannot open source file for formatting check: " + filePath.string());
        }
        std::ostringstream buffer;
        buffer << input.rdbuf();
        const std::string original = buffer.str();
        return formatSource(original) == original;
    }

    static void formatFile(const std::filesystem::path& filePath) {
        std::ifstream input(filePath, std::ios::binary);
        if (!input) {
            throw std::runtime_error("Cannot open source file for formatting: " + filePath.string());
        }

        std::ostringstream buffer;
        buffer << input.rdbuf();
        input.close();
        const std::string formatted = formatSource(buffer.str());

        std::ofstream output(filePath, std::ios::binary | std::ios::trunc);
        if (!output) {
            throw std::runtime_error("Cannot write formatted source file: " + filePath.string());
        }
        output << formatted;
        if (!output) {
            throw std::runtime_error("Failed writing formatted source file: " + filePath.string());
        }
    }

private:
    static std::vector<std::string> splitLines(const std::string& source) {
        std::vector<std::string> lines;
        size_t start = 0;
        while (start < source.size()) {
            size_t end = source.find('\n', start);
            if (end == std::string::npos) {
                std::string line = source.substr(start);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                lines.push_back(std::move(line));
                break;
            }
            std::string line = source.substr(start, end - start);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back(std::move(line));
            start = end + 1;
        }
        return lines;
    }

    static void scanLineState(const std::string& line, bool& inBlockComment, bool& inTripleString, bool& inBacktick) {
        int opens = 0;
        int closes = 0;
        countCodeBraces(line, inBlockComment, inTripleString, inBacktick, opens, closes);
    }

    static void countCodeBraces(
        const std::string& line,
        bool& inBlockComment,
        bool& inTripleString,
        bool& inBacktick,
        int& opens,
        int& closes
    ) {
        bool inString = false;
        char quote = '\0';
        for (size_t i = 0; i < line.size(); ++i) {
            char c = line[i];
            char next = (i + 1 < line.size()) ? line[i + 1] : '\0';
            char next2 = (i + 2 < line.size()) ? line[i + 2] : '\0';

            if (inBlockComment) {
                if (c == '*' && next == '/') {
                    inBlockComment = false;
                    ++i;
                }
                continue;
            }
            if (inTripleString) {
                if (c == '"' && next == '"' && next2 == '"') {
                    inTripleString = false;
                    i += 2;
                }
                continue;
            }
            if (inBacktick) {
                if (c == '\\' && i + 1 < line.size()) {
                    ++i;
                } else if (c == '`') {
                    inBacktick = false;
                }
                continue;
            }
            if (inString) {
                if (c == '\\' && i + 1 < line.size()) {
                    ++i;
                } else if (c == quote) {
                    inString = false;
                }
                continue;
            }

            if (c == '/' && next == '/') {
                break;
            }
            if (c == '/' && next == '*') {
                inBlockComment = true;
                ++i;
                continue;
            }
            if (c == '"' && next == '"' && next2 == '"') {
                inTripleString = true;
                i += 2;
                continue;
            }
            if (c == '"' || c == '\'') {
                inString = true;
                quote = c;
                continue;
            }
            if (c == '`') {
                inBacktick = true;
                continue;
            }
            if (c == '{') ++opens;
            else if (c == '}') ++closes;
        }
    }

    static std::string trim(const std::string& value) {
        return rtrim(ltrim(value));
    }

    static std::string ltrim(const std::string& value) {
        size_t index = 0;
        while (index < value.size() && std::isspace(static_cast<unsigned char>(value[index])) != 0) {
            ++index;
        }
        return value.substr(index);
    }

    static std::string rtrim(const std::string& value) {
        if (value.empty()) {
            return value;
        }
        size_t index = value.size();
        while (index > 0 && std::isspace(static_cast<unsigned char>(value[index - 1])) != 0) {
            --index;
        }
        return value.substr(0, index);
    }

    static int countLeadingClosers(const std::string& line) {
        int count = 0;
        for (char c : line) {
            if (c == '}') {
                ++count;
                continue;
            }
            if (c == ' ' || c == '\t') {
                continue;
            }
            break;
        }
        return count;
    }
};
