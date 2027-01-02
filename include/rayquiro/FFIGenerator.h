#pragma once

#include <string>
#include <vector>
#include <sstream>
#include <fstream>
#include <cctype>
#include <algorithm>

struct CFnSignature {
    std::string retType;
    std::string name;
    std::vector<std::pair<std::string, std::string>> params;
};

class FFIGenerator {
public:
    static std::string generate(const std::string& headerContent, const std::string& libName = "native_lib") {
        FFIGenerator gen;
        gen.libName_ = libName;
        gen.parseHeader(headerContent);
        return gen.emitRQ();
    }

private:
    std::string libName_;
    std::vector<CFnSignature> signatures_;

    void parseHeader(const std::string& content) {
        std::string cleaned = stripCommentsAndPreprocessor(content);
        std::istringstream stream(cleaned);
        std::string statement;
        while (std::getline(stream, statement, ';')) {
            std::string normalized = collapseWhitespace(statement);
            if (normalized.empty() || normalized.rfind("typedef ", 0) == 0 ||
                normalized.rfind("struct ", 0) == 0 || normalized.rfind("enum ", 0) == 0 ||
                normalized.rfind("union ", 0) == 0 || normalized.find('{') != std::string::npos ||
                normalized.find('}') != std::string::npos) {
                continue;
            }
            if (normalized.rfind("extern \"C\"", 0) == 0) {
                continue;
            }
            size_t openParen = normalized.find('(');
            size_t closeParen = normalized.rfind(')');
            if (openParen == std::string::npos || closeParen == std::string::npos || closeParen < openParen) continue;

            std::string beforeParen = trim(normalized.substr(0, openParen));
            if (beforeParen.rfind("extern ", 0) == 0) beforeParen = trim(beforeParen.substr(7));
            if (beforeParen.rfind("static ", 0) == 0) beforeParen = trim(beforeParen.substr(7));
            if (beforeParen.rfind("inline ", 0) == 0) beforeParen = trim(beforeParen.substr(7));

            size_t lastSpace = beforeParen.rfind(' ');
            size_t lastStar = beforeParen.rfind('*');
            size_t splitPos = std::string::npos;
            if (lastSpace != std::string::npos && lastStar != std::string::npos) {
                splitPos = std::max(lastSpace, lastStar);
            } else {
                splitPos = (lastSpace != std::string::npos) ? lastSpace : lastStar;
            }
            if (splitPos == std::string::npos) continue;

            std::string retType = trim(beforeParen.substr(0, splitPos + (beforeParen[splitPos] == '*' ? 1 : 0)));
            std::string fnName = trim(beforeParen.substr(splitPos + 1));
            while (!fnName.empty() && fnName[0] == '*') {
                retType += "*";
                fnName = trim(fnName.substr(1));
            }
            if (!isValidIdent(fnName)) continue;

            std::string insideParens = trim(normalized.substr(openParen + 1, closeParen - openParen - 1));
            std::vector<std::pair<std::string, std::string>> params;
            if (insideParens != "void" && !insideParens.empty()) {
                std::istringstream paramStream(insideParens);
                std::string param;
                int paramIdx = 0;
                while (std::getline(paramStream, param, ',')) {
                    param = trim(param);
                    if (param.empty() || param == "...") continue;
                    size_t pSpace = param.rfind(' ');
                    size_t pStar = param.rfind('*');
                    size_t pSplit = std::string::npos;
                    if (pSpace != std::string::npos && pStar != std::string::npos) {
                        pSplit = std::max(pSpace, pStar);
                    } else {
                        pSplit = (pSpace != std::string::npos) ? pSpace : pStar;
                    }
                    std::string pType, pName;
                    if (pSplit != std::string::npos) {
                        pType = trim(param.substr(0, pSplit + (param[pSplit] == '*' ? 1 : 0)));
                        pName = trim(param.substr(pSplit + 1));
                        while (!pName.empty() && pName[0] == '*') {
                            pType += "*";
                            pName = trim(pName.substr(1));
                        }
                        if (!isValidIdent(pName)) {
                            pType = param;
                            pName = "arg" + std::to_string(++paramIdx);
                        }
                    } else {
                        pType = param;
                        pName = "arg" + std::to_string(++paramIdx);
                    }
                    params.push_back({collapseWhitespace(pType), pName});
                }
            }
            signatures_.push_back({collapseWhitespace(retType), fnName, params});
        }
    }

    std::string mapCTypeToRQ(const std::string& rawType) {
        std::string cType = collapseWhitespace(rawType);
        if (cType == "void") return "void";
        if (cType == "char*" || cType == "const char*" || cType == "char *" || cType == "const char *") return "string";
        if (cType.find('*') != std::string::npos) return "any";
        if (cType == "bool" || cType == "_Bool") return "bool";
        if (cType == "float" || cType == "double" || cType == "long double") return "float";
        if (cType == "int" || cType == "short" || cType == "long" || cType == "long long" ||
            cType == "unsigned" || cType == "unsigned int" || cType == "unsigned short" ||
            cType == "unsigned long" || cType == "unsigned long long" || cType == "char" ||
            cType == "signed char" || cType == "unsigned char" ||
            cType == "int8_t" || cType == "int16_t" || cType == "int32_t" || cType == "int64_t" ||
            cType == "uint8_t" || cType == "uint16_t" || cType == "uint32_t" || cType == "uint64_t" ||
            cType == "size_t" || cType == "ssize_t" || cType == "ptrdiff_t" || cType == "intptr_t" || cType == "uintptr_t") {
            return "int";
        }
        return "any";
    }

    static std::string escapeString(const std::string& value) {
        std::string out;
        out.reserve(value.size() + 4);
        for (char c : value) {
            if (c == '\\') out += "\\\\";
            else if (c == '"') out += "\\\"";
            else out += c;
        }
        return out;
    }

    static bool isValidIdent(const std::string& s) {
        if (s.empty() || !(std::isalpha(static_cast<unsigned char>(s[0])) || s[0] == '_')) return false;
        for (char c : s) {
            if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_')) return false;
        }
        return true;
    }

    static std::string stripCommentsAndPreprocessor(const std::string& input) {
        std::string out;
        out.reserve(input.size());
        bool inLineComment = false;
        bool inBlockComment = false;
        bool inDirective = false;
        bool atLineStart = true;
        for (size_t i = 0; i < input.size(); ++i) {
            char c = input[i];
            char next = (i + 1 < input.size()) ? input[i + 1] : '\0';
            if (inLineComment) {
                if (c == '\n') {
                    inLineComment = false;
                    atLineStart = true;
                    out += '\n';
                }
                continue;
            }
            if (inBlockComment) {
                if (c == '*' && next == '/') {
                    inBlockComment = false;
                    ++i;
                }
                continue;
            }
            if (inDirective) {
                if (c == '\\' && next == '\n') {
                    ++i;
                } else if (c == '\n') {
                    inDirective = false;
                    atLineStart = true;
                    out += '\n';
                }
                continue;
            }
            if (atLineStart && c == '#') {
                inDirective = true;
                continue;
            }
            if (c == '/' && next == '/') {
                inLineComment = true;
                ++i;
                continue;
            }
            if (c == '/' && next == '*') {
                inBlockComment = true;
                ++i;
                continue;
            }
            out += c;
            if (c == '\n') atLineStart = true;
            else if (!std::isspace(static_cast<unsigned char>(c))) atLineStart = false;
        }
        return out;
    }

    static std::string collapseWhitespace(const std::string& input) {
        std::string out;
        bool lastSpace = false;
        for (char c : input) {
            if (std::isspace(static_cast<unsigned char>(c))) {
                if (!out.empty() && !lastSpace) {
                    out += ' ';
                    lastSpace = true;
                }
            } else {
                out += c;
                lastSpace = false;
            }
        }
        return trim(out);
    }

    std::string emitRQ() {
        std::ostringstream out;
        out << "import ffi\n\n";
        out << "const _lib = ffi.load(\"" << escapeString(libName_) << "\")\n\n";
        for (const auto& sig : signatures_) {
            std::string rqRet = mapCTypeToRQ(sig.retType);
            out << "export fn " << sig.name << "(";
            for (size_t i = 0; i < sig.params.size(); ++i) {
                if (i) out << ", ";
                out << sig.params[i].second << ": " << mapCTypeToRQ(sig.params[i].first);
            }
            out << ")";
            if (rqRet != "void") out << ": " << rqRet;
            out << " {\n";
            out << "    ";
            if (rqRet != "void") out << "return ";
            out << "ffi.call(_lib, \"" << sig.name << "\"";
            for (const auto& p : sig.params) {
                out << ", " << p.second;
            }
            out << ")\n";
            out << "}\n\n";
        }
        return out.str();
    }

    static std::string trim(const std::string& s) {
        auto wsfront = std::find_if_not(s.begin(), s.end(), [](int c){ return std::isspace(c); });
        auto wsback = std::find_if_not(s.rbegin(), s.rend(), [](int c){ return std::isspace(c); }).base();
        return (wsback <= wsfront ? std::string() : std::string(wsfront, wsback));
    }
};
