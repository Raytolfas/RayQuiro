#pragma once
#include <string>
#include <vector>
#include <cctype>
#include <stdexcept>
#include <utility>
#include "Token.h"

class Lexer {
    std::string src;
    size_t pos = 0;
    int line = 1;
    int col = 1;

    char peek() const {
        if (pos >= src.size()) return '\0';
        return src[pos];
    }

    char peekNext() const {
        if (pos + 1 >= src.size()) return '\0';
        return src[pos + 1];
    }

    char advance() {
        char c = peek();
        if (pos < src.size()) {
            pos++;
            if (c == '\n') {
                line++;
                col = 1;
            } else {
                col++;
            }
        }
        return c;
    }

    void addToken(std::vector<Token>& tokens, TokenType type, const std::string& value, int startLine, int startCol) {
        tokens.push_back({type, value, startLine, startCol});
    }

public:
    Lexer(std::string s) : src(std::move(s)) {}

    std::vector<Token> tokenize() {
        std::vector<Token> tokens;
        while (pos < src.length()) {
            char c = peek();
            if (std::isspace(static_cast<unsigned char>(c))) {
                advance();
                continue;
            }

            if (c == '/' && peekNext() == '/') {
                while (pos < src.length() && peek() != '\n') {
                    advance();
                }
                continue;
            }

            if (c == '/' && peekNext() == '*') {
                int commentLine = line;
                int commentCol = col;
                advance();
                advance();
                bool closed = false;
                while (pos < src.length()) {
                    if (peek() == '*' && peekNext() == '/') {
                        advance();
                        advance();
                        closed = true;
                        break;
                    }
                    advance();
                }
                if (!closed) {
                    throw std::runtime_error("Unterminated block comment at " + std::to_string(commentLine) + ":" + std::to_string(commentCol));
                }
                continue;
            }

            int startLine = line;
            int startCol = col;

            if (c == '"' && peekNext() == '"' && pos + 2 < src.size() && src[pos + 2] == '"') {
                advance();
                advance();
                advance();
                std::string res;
                bool closed = false;
                while (pos < src.length()) {
                    if (peek() == '"' && peekNext() == '"' && pos + 2 < src.size() && src[pos + 2] == '"') {
                        closed = true;
                        break;
                    }
                    res += advance();
                }
                if (!closed) {
                    throw std::runtime_error("Unterminated triple-quoted string at " + std::to_string(startLine) + ":" + std::to_string(startCol));
                }
                advance();
                advance();
                advance();
                addToken(tokens, TokenType::STRING, res, startLine, startCol);
                continue;
            }

            if (c == '"') {
                advance();
                std::string res;
                bool closed = false;
                while (pos < src.length()) {
                    if (peek() == '"') {
                        closed = true;
                        break;
                    }
                    char ch = advance();
                    if (ch == '\\') {
                        if (pos >= src.size()) {
                            throw std::runtime_error("Unterminated escape sequence at " + std::to_string(startLine) + ":" + std::to_string(startCol));
                        }
                        char next = advance();
                        if (next == 'n') res += '\n';
                        else if (next == 't') res += '\t';
                        else if (next == 'r') res += '\r';
                        else if (next == '0') res += '\0';
                        else if (next == '"') res += '"';
                        else if (next == '\'') res += '\'';
                        else if (next == '\\') res += '\\';
                        else if (next == 'x') {
                            if (pos + 2 > src.size()) throw std::runtime_error("Invalid \\x escape at " + std::to_string(line) + ":" + std::to_string(col));
                            std::string hex;
                            hex += advance();
                            hex += advance();
                            res += static_cast<char>(std::stoul(hex, nullptr, 16) & 0xFF);
                        } else if (next == 'u') {
                            if (pos + 4 > src.size()) throw std::runtime_error("Invalid \\u escape at " + std::to_string(line) + ":" + std::to_string(col));
                            std::string hex;
                            for (int k = 0; k < 4; ++k) hex += advance();
                            unsigned int cp = static_cast<unsigned int>(std::stoul(hex, nullptr, 16));
                            if (cp <= 0x7F) {
                                res += static_cast<char>(cp);
                            } else if (cp <= 0x7FF) {
                                res += static_cast<char>(0xC0 | (cp >> 6));
                                res += static_cast<char>(0x80 | (cp & 0x3F));
                            } else {
                                res += static_cast<char>(0xE0 | (cp >> 12));
                                res += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                                res += static_cast<char>(0x80 | (cp & 0x3F));
                            }
                        } else res += next;
                    } else {
                        res += ch;
                    }
                }
                if (!closed) {
                    throw std::runtime_error("Unterminated string at " + std::to_string(startLine) + ":" + std::to_string(startCol));
                }
                advance();
                addToken(tokens, TokenType::STRING, res, startLine, startCol);
                continue;
            }

            if (c == 'f' && (peekNext() == '"' || peekNext() == '\'')) {
                advance();
                char quote = advance();
                std::string raw;
                bool closed = false;
                while (pos < src.size()) {
                    char ch = advance();
                    if (ch == quote) {
                        closed = true;
                        break;
                    }
                    if (ch == '\\' && pos < src.size()) {
                        char next = advance();
                        if (next == quote) raw += quote;
                        else if (next == 'n') raw += '\n';
                        else if (next == 't') raw += '\t';
                        else if (next == 'r') raw += '\r';
                        else if (next == '0') raw += '\0';
                        else if (next == '\\') raw += '\\';
                        else if (next == '{') raw += '{';
                        else if (next == '}') raw += '}';
                        else {
                            raw += '\\';
                            raw += next;
                        }
                    } else if (ch == '{') {
                        raw += "${";
                        int depth = 1;
                        bool inInnerStr = false;
                        char innerQuote = '\0';
                        while (pos < src.size() && depth > 0) {
                            char ech = advance();
                            if (inInnerStr) {
                                raw += ech;
                                if (ech == '\\' && pos < src.size()) {
                                    raw += advance();
                                } else if (ech == innerQuote) {
                                    inInnerStr = false;
                                }
                                continue;
                            }
                            if (ech == '"' || ech == '\'') {
                                inInnerStr = true;
                                innerQuote = ech;
                                raw += ech;
                            } else if (ech == '{') {
                                depth++;
                                raw += ech;
                            } else if (ech == '}') {
                                depth--;
                                if (depth > 0) raw += ech;
                            } else {
                                raw += ech;
                            }
                        }
                        if (depth != 0) {
                            throw std::runtime_error("Unterminated f-string interpolation at " + std::to_string(startLine) + ":" + std::to_string(startCol));
                        }
                        raw += "}";
                    } else {
                        raw += ch;
                    }
                }
                if (!closed) {
                    throw std::runtime_error("Unterminated f-string at " + std::to_string(startLine) + ":" + std::to_string(startCol));
                }
                addToken(tokens, TokenType::TEMPLATE_STRING, raw, startLine, startCol);
                continue;
            }

            if (std::isdigit(static_cast<unsigned char>(c))) {
                std::string n;
                if (c == '0' && (peekNext() == 'x' || peekNext() == 'X' || peekNext() == 'b' || peekNext() == 'B' || peekNext() == 'o' || peekNext() == 'O')) {
                    advance();
                    char baseChar = static_cast<char>(std::tolower(static_cast<unsigned char>(advance())));
                    int base = (baseChar == 'x') ? 16 : (baseChar == 'b' ? 2 : 8);
                    std::string digits;
                    while (pos < src.size()) {
                        char ch = peek();
                        if (ch == '_') { advance(); continue; }
                        bool valid = (base == 16 && std::isxdigit(static_cast<unsigned char>(ch))) ||
                                     (base == 2 && (ch == '0' || ch == '1')) ||
                                     (base == 8 && ch >= '0' && ch <= '7');
                        if (!valid) break;
                        digits += advance();
                    }
                    if (digits.empty()) {
                        throw std::runtime_error("Invalid numeric literal at " + std::to_string(startLine) + ":" + std::to_string(startCol));
                    }
                    unsigned long long parsedVal = std::stoull(digits, nullptr, base);
                    addToken(tokens, TokenType::NUMBER, std::to_string(parsedVal), startLine, startCol);
                    continue;
                }
                while (std::isdigit(static_cast<unsigned char>(peek())) || peek() == '_') {
                    char ch = advance();
                    if (ch != '_') n += ch;
                }
                if (peek() == '.' && std::isdigit(static_cast<unsigned char>(peekNext()))) {
                    n += advance();
                    while (std::isdigit(static_cast<unsigned char>(peek())) || peek() == '_') {
                        char ch = advance();
                        if (ch != '_') n += ch;
                    }
                }
                if (peek() == 'e' || peek() == 'E') {
                    char nextCh = peekNext();
                    size_t look = pos + 1;
                    if (nextCh == '+' || nextCh == '-') ++look;
                    if (look < src.size() && std::isdigit(static_cast<unsigned char>(src[look]))) {
                        n += advance();
                        if (peek() == '+' || peek() == '-') n += advance();
                        while (std::isdigit(static_cast<unsigned char>(peek())) || peek() == '_') {
                            char ch = advance();
                            if (ch != '_') n += ch;
                        }
                    }
                }
                addToken(tokens, TokenType::NUMBER, n, startLine, startCol);
                continue;
            }

            if (std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '@') {
                std::string s;
                while (pos < src.size()) {
                    char ch = peek();
                    if (ch == '.' && peekNext() == '.') {
                        break;
                    }
                    if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '.' || ch == '@') {
                        s += advance();
                    } else {
                        break;
                    }
                }
                if (s == "import") addToken(tokens, TokenType::IMPORT, s, startLine, startCol);
                else if (s == "from") addToken(tokens, TokenType::FROM, s, startLine, startCol);
                else if (s == "as") addToken(tokens, TokenType::AS, s, startLine, startCol);
                else if (s == "var") addToken(tokens, TokenType::VAR, s, startLine, startCol);
                else if (s == "let") addToken(tokens, TokenType::LET, s, startLine, startCol);
                else if (s == "const") addToken(tokens, TokenType::CONST, s, startLine, startCol);
                else if (s == "fn") addToken(tokens, TokenType::FN, s, startLine, startCol);
                else if (s == "spawn") addToken(tokens, TokenType::SPAWN, s, startLine, startCol);
                else if (s == "if") addToken(tokens, TokenType::IF, s, startLine, startCol);
                else if (s == "else") addToken(tokens, TokenType::ELSE, s, startLine, startCol);
                else if (s == "while") addToken(tokens, TokenType::WHILE, s, startLine, startCol);
                else if (s == "for") addToken(tokens, TokenType::FOR, s, startLine, startCol);
                else if (s == "return") addToken(tokens, TokenType::RETURN, s, startLine, startCol);
                else if (s == "break") addToken(tokens, TokenType::BREAK, s, startLine, startCol);
                else if (s == "continue") addToken(tokens, TokenType::CONTINUE, s, startLine, startCol);
                else if (s == "true") addToken(tokens, TokenType::TRUE, s, startLine, startCol);
                else if (s == "false") addToken(tokens, TokenType::FALSE, s, startLine, startCol);
                else if (s == "null") addToken(tokens, TokenType::NULL_T, s, startLine, startCol);
                else if (s == "try") addToken(tokens, TokenType::TRY, s, startLine, startCol);
                else if (s == "catch") addToken(tokens, TokenType::CATCH, s, startLine, startCol);
                else if (s == "finally") addToken(tokens, TokenType::FINALLY, s, startLine, startCol);
                else if (s == "async") addToken(tokens, TokenType::ASYNC, s, startLine, startCol);
                else if (s == "await") addToken(tokens, TokenType::AWAIT, s, startLine, startCol);
                else if (s == "in") addToken(tokens, TokenType::IN, s, startLine, startCol);
                else if (s == "switch") addToken(tokens, TokenType::SWITCH, s, startLine, startCol);
                else if (s == "match") addToken(tokens, TokenType::MATCH, s, startLine, startCol);
                else if (s == "case") addToken(tokens, TokenType::CASE, s, startLine, startCol);
                else if (s == "default") addToken(tokens, TokenType::DEFAULT, s, startLine, startCol);
                else if (s == "throw") addToken(tokens, TokenType::THROW, s, startLine, startCol);
                else if (s == "struct") addToken(tokens, TokenType::STRUCT, s, startLine, startCol);
                else if (s == "enum") addToken(tokens, TokenType::ENUM, s, startLine, startCol);
                else if (s == "interface") addToken(tokens, TokenType::INTERFACE, s, startLine, startCol);
                else if (s == "impl") addToken(tokens, TokenType::IMPL, s, startLine, startCol);
                else if (s == "defer") addToken(tokens, TokenType::DEFER, s, startLine, startCol);
                else if (s == "test") addToken(tokens, TokenType::TEST, s, startLine, startCol);
                else if (s == "export") addToken(tokens, TokenType::EXPORT, s, startLine, startCol);
                else addToken(tokens, TokenType::IDENTIFIER, s, startLine, startCol);
                continue;
            }

            if (c == '=' && peekNext() == '>') {
                advance(); advance();
                addToken(tokens, TokenType::ARROW_LOG, "=>", startLine, startCol);
                continue;
            }

            if (c == '.' && peekNext() == '.' && pos + 2 < src.size() && src[pos+2] == '.') {
                advance(); advance(); advance();
                addToken(tokens, TokenType::DOT_DOT_DOT, "...", startLine, startCol);
                continue;
            }

            if (c == '.' && peekNext() == '.') {
                advance(); advance();
                addToken(tokens, TokenType::DOT_DOT, "..", startLine, startCol);
                continue;
            }

            if (c == '`') {
                advance();
                std::string raw;
                bool closed = false;
                while (pos < src.size()) {
                    if (peek() == '`') {
                        closed = true;
                        break;
                    }
                    if (peek() == '\\' && peekNext() == '`') {
                        advance();
                        raw += '`';
                    } else {
                        raw += advance();
                    }
                }
                if (!closed) {
                    throw std::runtime_error("Unterminated template literal at " + std::to_string(startLine) + ":" + std::to_string(startCol));
                }
                advance();
                addToken(tokens, TokenType::TEMPLATE_STRING, raw, startLine, startCol);
                continue;
            }

            if (c == '<' && peekNext() == '<' && pos + 2 < src.size() && src[pos + 2] == '=') { advance(); advance(); advance(); addToken(tokens, TokenType::SHL_EQUALS, "<<=", startLine, startCol); continue; }
            if (c == '>' && peekNext() == '>' && pos + 2 < src.size() && src[pos + 2] == '=') { advance(); advance(); advance(); addToken(tokens, TokenType::SHR_EQUALS, ">>=", startLine, startCol); continue; }
            if (c == '<' && peekNext() == '<') { advance(); advance(); addToken(tokens, TokenType::SHL, "<<", startLine, startCol); continue; }
            if (c == '>' && peekNext() == '>') { advance(); advance(); addToken(tokens, TokenType::SHR, ">>", startLine, startCol); continue; }
            if (c == '=' && peekNext() == '=') { advance(); advance(); addToken(tokens, TokenType::EQUAL_EQUAL, "==", startLine, startCol); continue; }
            if (c == '!' && peekNext() == '=') { advance(); advance(); addToken(tokens, TokenType::BANG_EQUAL, "!=", startLine, startCol); continue; }
            if (c == '<' && peekNext() == '=') { advance(); advance(); addToken(tokens, TokenType::LTE, "<=", startLine, startCol); continue; }
            if (c == '>' && peekNext() == '=') { advance(); advance(); addToken(tokens, TokenType::GTE, ">=", startLine, startCol); continue; }
            if (c == '&' && peekNext() == '&') { advance(); advance(); addToken(tokens, TokenType::AND_AND, "&&", startLine, startCol); continue; }
            if (c == '|' && peekNext() == '|') { advance(); advance(); addToken(tokens, TokenType::OR_OR, "||", startLine, startCol); continue; }
            if (c == '&' && peekNext() == '=') { advance(); advance(); addToken(tokens, TokenType::AMP_EQUALS, "&=", startLine, startCol); continue; }
            if (c == '|' && peekNext() == '=') { advance(); advance(); addToken(tokens, TokenType::PIPE_EQUALS, "|=", startLine, startCol); continue; }
            if (c == '^' && peekNext() == '=') { advance(); advance(); addToken(tokens, TokenType::CARET_EQUALS, "^=", startLine, startCol); continue; }
            if (c == '+' && peekNext() == '+') { advance(); advance(); addToken(tokens, TokenType::PLUS_PLUS, "++", startLine, startCol); continue; }
            if (c == '-' && peekNext() == '-') { advance(); advance(); addToken(tokens, TokenType::MINUS_MINUS, "--", startLine, startCol); continue; }
            if (c == '+' && peekNext() == '=') { advance(); advance(); addToken(tokens, TokenType::PLUS_EQUALS, "+=", startLine, startCol); continue; }
            if (c == '-' && peekNext() == '=') { advance(); advance(); addToken(tokens, TokenType::MINUS_EQUALS, "-=", startLine, startCol); continue; }
            if (c == '*' && peekNext() == '=') { advance(); advance(); addToken(tokens, TokenType::STAR_EQUALS, "*=", startLine, startCol); continue; }
            if (c == '/' && peekNext() == '=') { advance(); advance(); addToken(tokens, TokenType::SLASH_EQUALS, "/=", startLine, startCol); continue; }
            if (c == '%' && peekNext() == '=') { advance(); advance(); addToken(tokens, TokenType::PERCENT_EQUALS, "%=", startLine, startCol); continue; }
            if (c == '=') { advance(); addToken(tokens, TokenType::EQUALS, "=", startLine, startCol); continue; }
            if (c == '+') { advance(); addToken(tokens, TokenType::PLUS, "+", startLine, startCol); continue; }
            if (c == '-') { advance(); addToken(tokens, TokenType::MINUS, "-", startLine, startCol); continue; }
            if (c == '*') { advance(); addToken(tokens, TokenType::STAR, "*", startLine, startCol); continue; }
            if (c == '/') { advance(); addToken(tokens, TokenType::SLASH, "/", startLine, startCol); continue; }
            if (c == '%') { advance(); addToken(tokens, TokenType::PERCENT, "%", startLine, startCol); continue; }
            if (c == '&') { advance(); addToken(tokens, TokenType::AMP, "&", startLine, startCol); continue; }
            if (c == '|') { advance(); addToken(tokens, TokenType::PIPE, "|", startLine, startCol); continue; }
            if (c == '^') { advance(); addToken(tokens, TokenType::CARET, "^", startLine, startCol); continue; }
            if (c == '~') { advance(); addToken(tokens, TokenType::TILDE, "~", startLine, startCol); continue; }
            if (c == '!') { advance(); addToken(tokens, TokenType::BANG, "!", startLine, startCol); continue; }
            if (c == '<') { advance(); addToken(tokens, TokenType::LT, "<", startLine, startCol); continue; }
            if (c == '>') { advance(); addToken(tokens, TokenType::GT, ">", startLine, startCol); continue; }
            if (c == '(') { advance(); addToken(tokens, TokenType::LPAREN, "(", startLine, startCol); continue; }
            if (c == ')') { advance(); addToken(tokens, TokenType::RPAREN, ")", startLine, startCol); continue; }
            if (c == '{') { advance(); addToken(tokens, TokenType::LBRACE, "{", startLine, startCol); continue; }
            if (c == '}') { advance(); addToken(tokens, TokenType::RBRACE, "}", startLine, startCol); continue; }
            if (c == '[') { advance(); addToken(tokens, TokenType::LBRACKET, "[", startLine, startCol); continue; }
            if (c == ']') { advance(); addToken(tokens, TokenType::RBRACKET, "]", startLine, startCol); continue; }
            if (c == ',') { advance(); addToken(tokens, TokenType::COMMA, ",", startLine, startCol); continue; }
            if (c == ';') { advance(); addToken(tokens, TokenType::SEMICOLON, ";", startLine, startCol); continue; }
            if (c == ':') { advance(); addToken(tokens, TokenType::COLON, ":", startLine, startCol); continue; }
            if (c == '?' && peekNext() == '?') { advance(); advance(); addToken(tokens, TokenType::QUESTION_QUESTION, "??", startLine, startCol); continue; }
            if (c == '?' && peekNext() == '.') { advance(); advance(); addToken(tokens, TokenType::QUESTION_DOT, "?.", startLine, startCol); continue; }
            if (c == '?') { advance(); addToken(tokens, TokenType::QUESTION, "?", startLine, startCol); continue; }
            if (c == '.') { advance(); addToken(tokens, TokenType::DOT, ".", startLine, startCol); continue; }

            throw std::runtime_error("Unexpected character '" + std::string(1, c) + "' at " + std::to_string(startLine) + ":" + std::to_string(startCol));
        }
        tokens.push_back({TokenType::EOF_TYPE, "", line, col});
        return tokens;
    }
};

