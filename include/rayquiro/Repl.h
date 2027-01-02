#pragma once

#include <iostream>
#include <fstream>
#include <string>
#include <vector>
#include <memory>
#include <cstdlib>
#include <filesystem>

#ifdef _WIN32
#include <windows.h>
#include <conio.h>
#else
#include <termios.h>
#include <unistd.h>
#endif

#include "Lexer.h"
#include "Parser.h"
#include "Interpreter.h"
#include "UserPaths.h"
#include "Version.h"

class Repl {
private:
    static std::filesystem::path historyPath() {
        return RayQuiroUserPaths::rqioHome() / "repl_history";
    }

    static std::vector<std::string> loadHistory() {
        std::vector<std::string> history;
        std::ifstream f(historyPath());
        if (!f) return history;
        std::string line;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty()) history.push_back(line);
        }
        if (history.size() > 500) {
            history.erase(history.begin(), history.end() - 500);
        }
        return history;
    }

    static void saveHistory(const std::vector<std::string>& history) {
        std::error_code ec;
        std::filesystem::create_directories(historyPath().parent_path(), ec);
        std::ofstream f(historyPath(), std::ios::trunc);
        if (!f) return;
        size_t start = history.size() > 500 ? (history.size() - 500) : 0;
        for (size_t i = start; i < history.size(); ++i) {
            f << history[i] << "\n";
        }
    }

    static std::string readLineWithHistory(const std::string& prompt, std::vector<std::string>& history) {
        std::cout << prompt;
        std::cout.flush();

        auto redraw = [&](const std::string& line, size_t pos) {
            std::cout << "\r\033[K" << prompt << line;
            if (line.size() > pos) {
                std::cout << "\033[" << (line.size() - pos) << "D";
            }
            std::cout.flush();
        };

#ifdef _WIN32
        std::string current;
        int historyIndex = static_cast<int>(history.size());
        size_t cursor = 0;

        while (true) {
            int ch = _getch();
            if (ch == 0 || ch == 224) {
                int code = _getch();
                if (code == 72) {
                    if (!history.empty() && historyIndex > 0) {
                        historyIndex--;
                        current = history[historyIndex];
                        cursor = current.size();
                        redraw(current, cursor);
                    }
                } else if (code == 80) {
                    if (historyIndex + 1 < static_cast<int>(history.size())) {
                        historyIndex++;
                        current = history[historyIndex];
                        cursor = current.size();
                        redraw(current, cursor);
                    } else if (historyIndex + 1 == static_cast<int>(history.size())) {
                        historyIndex++;
                        current.clear();
                        cursor = 0;
                        redraw(current, cursor);
                    }
                } else if (code == 75) {
                    if (cursor > 0) {
                        cursor--;
                        std::cout << "\033[1D";
                        std::cout.flush();
                    }
                } else if (code == 77) {
                    if (cursor < current.size()) {
                        cursor++;
                        std::cout << "\033[1C";
                        std::cout.flush();
                    }
                }
            } else if (ch == '\r' || ch == '\n') {
                std::cout << "\n";
                if (!current.empty() && (history.empty() || history.back() != current)) {
                    history.push_back(current);
                }
                return current;
            } else if (ch == '\b') {
                if (cursor > 0) {
                    current.erase(cursor - 1, 1);
                    cursor--;
                    redraw(current, cursor);
                }
            } else if (ch == 3) {
                std::cout << "^C\n";
                return "";
            } else if (ch == 4 && current.empty()) {
                std::cout << "\n";
                return "exit";
            } else if (ch >= 32) {
                current.insert(cursor, 1, static_cast<char>(ch));
                cursor++;
                redraw(current, cursor);
            }
        }
#else
        if (!isatty(STDIN_FILENO)) {
            std::string line;
            if (!std::getline(std::cin, line)) return "exit";
            if (!line.empty() && (history.empty() || history.back() != line)) history.push_back(line);
            return line;
        }
        struct termios orig{};
        if (tcgetattr(STDIN_FILENO, &orig) != 0) {
            std::string line;
            if (!std::getline(std::cin, line)) return "exit";
            return line;
        }
        struct TermGuard {
            struct termios saved;
            ~TermGuard() { tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved); }
        } guard{orig};
        struct termios raw = orig;
        raw.c_lflag &= static_cast<tcflag_t>(~(ECHO | ICANON | ISIG));
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);

        std::string current;
        int historyIndex = static_cast<int>(history.size());
        size_t cursor = 0;
        while (true) {
            unsigned char ch = 0;
            if (read(STDIN_FILENO, &ch, 1) <= 0) return "exit";
            if (ch == '\r' || ch == '\n') {
                std::cout << "\n";
                if (!current.empty() && (history.empty() || history.back() != current)) history.push_back(current);
                return current;
            } else if (ch == 3) {
                std::cout << "^C\n";
                return "";
            } else if (ch == 4 && current.empty()) {
                std::cout << "\n";
                return "exit";
            } else if (ch == 127 || ch == '\b') {
                if (cursor > 0) {
                    current.erase(cursor - 1, 1);
                    cursor--;
                    redraw(current, cursor);
                }
            } else if (ch == 27) {
                unsigned char seq[2] = {};
                if (read(STDIN_FILENO, &seq[0], 1) > 0 && read(STDIN_FILENO, &seq[1], 1) > 0 && seq[0] == '[') {
                    if (seq[1] == 'A' && !history.empty() && historyIndex > 0) {
                        historyIndex--;
                        current = history[historyIndex];
                        cursor = current.size();
                        redraw(current, cursor);
                    } else if (seq[1] == 'B') {
                        if (historyIndex + 1 < static_cast<int>(history.size())) {
                            historyIndex++;
                            current = history[historyIndex];
                            cursor = current.size();
                        } else if (historyIndex + 1 == static_cast<int>(history.size())) {
                            historyIndex++;
                            current.clear();
                            cursor = 0;
                        }
                        redraw(current, cursor);
                    } else if (seq[1] == 'D' && cursor > 0) {
                        cursor--;
                        std::cout << "\033[1D";
                        std::cout.flush();
                    } else if (seq[1] == 'C' && cursor < current.size()) {
                        cursor++;
                        std::cout << "\033[1C";
                        std::cout.flush();
                    }
                }
            } else if (ch >= 32) {
                current.insert(cursor, 1, static_cast<char>(ch));
                cursor++;
                redraw(current, cursor);
            }
        }
#endif
    }

    static int countBraceBalance(const std::string& str) {
        int balance = 0;
        bool inStr = false;
        bool inBacktick = false;
        bool inLineComment = false;
        bool inBlockComment = false;
        char quote = '\0';
        for (size_t i = 0; i < str.size(); ++i) {
            char c = str[i];
            char next = (i + 1 < str.size()) ? str[i + 1] : '\0';
            if (inLineComment) {
                if (c == '\n') inLineComment = false;
                continue;
            }
            if (inBlockComment) {
                if (c == '*' && next == '/') { inBlockComment = false; ++i; }
                continue;
            }
            if (inStr) {
                if (c == '\\' && i + 1 < str.size()) ++i;
                else if (c == quote) inStr = false;
                continue;
            }
            if (inBacktick) {
                if (c == '\\' && i + 1 < str.size()) ++i;
                else if (c == '`') inBacktick = false;
                continue;
            }
            if (c == '/' && next == '/') { inLineComment = true; ++i; continue; }
            if (c == '/' && next == '*') { inBlockComment = true; ++i; continue; }
            if (c == '"' || c == '\'') { inStr = true; quote = c; continue; }
            if (c == '`') { inBacktick = true; continue; }
            if (c == '{' || c == '(' || c == '[') ++balance;
            else if (c == '}' || c == ')' || c == ']') --balance;
        }
        return balance;
    }

public:
    static int run(Interpreter& interpreter) {
        std::cout << "\033[1;36mRayQuiro\033[0m " << RQIO_VERSION << " REPL\n";
        std::cout << "Type \".help\" for commands, \"exit\" or Ctrl+D to quit.\n\n";

        interpreter.initGlobals();
        std::vector<std::unique_ptr<Stmt>> sessionStmts;
        std::vector<std::string> history = loadHistory();
        std::string buffer;

        while (true) {
            std::string prompt = buffer.empty() ? "\033[1;32m>>>\033[0m " : "\033[1;33m...\033[0m ";
            std::string line = readLineWithHistory(prompt, history);

            if (buffer.empty()) {
                std::string trimmed = line;
                while (!trimmed.empty() && (trimmed.front() == ' ' || trimmed.front() == '\t')) trimmed.erase(trimmed.begin());
                while (!trimmed.empty() && (trimmed.back() == ' ' || trimmed.back() == '\t' || trimmed.back() == '\r')) trimmed.pop_back();

                if (trimmed == "exit" || trimmed == "quit" || trimmed == "exit()" || trimmed == "quit()" || trimmed == ".exit") {
                    break;
                }
                if (trimmed == ".help") {
                    std::cout << "  .help          Show REPL commands\n"
                              << "  .clear         Clear screen and pending buffer\n"
                              << "  .load <file>   Load and execute a .rq file\n"
                              << "  .exit          Quit REPL\n";
                    continue;
                }
                if (trimmed == ".clear") {
                    buffer.clear();
                    std::cout << "\033[2J\033[H";
                    std::cout.flush();
                    continue;
                }
                if (trimmed.rfind(".load ", 0) == 0) {
                    std::string filePath = trimmed.substr(6);
                    while (!filePath.empty() && filePath.front() == ' ') filePath.erase(filePath.begin());
                    try {
                        std::ifstream f(filePath, std::ios::binary);
                        if (!f) throw std::runtime_error("Cannot open file: " + filePath);
                        std::ostringstream ss;
                        ss << f.rdbuf();
                        Lexer lexer(ss.str());
                        auto tokens = lexer.tokenize();
                        Parser parser(tokens, std::filesystem::path(filePath).parent_path().string());
                        auto program = parser.parse();
                        for (auto& stmt : program->statements) {
                            (void)interpreter.executeReplStatement(stmt.get());
                            sessionStmts.push_back(std::move(stmt));
                        }
                        std::cout << "Loaded " << filePath << "\n";
                    } catch (const std::exception& e) {
                        std::cerr << "\033[1;31merror:\033[0m " << e.what() << "\n";
                    }
                    continue;
                }
                if (trimmed.empty()) {
                    continue;
                }
            }

            buffer += line;
            int balance = countBraceBalance(buffer);
            if (balance > 0) {
                buffer += "\n";
                continue;
            }

            std::string input = buffer;
            buffer.clear();

            try {
                Lexer lexer(input);
                auto tokens = lexer.tokenize();
                Parser parser(tokens);
                auto program = parser.parse();

                for (auto& stmt : program->statements) {
                    auto result = interpreter.executeReplStatement(stmt.get());
                    if (result.has_value()) {
                        const auto& val = result.value();
                        if (!Interpreter::isNull(val)) {
                            std::cout << Interpreter::formatReplValue(val) << "\n";
                        }
                    }
                    sessionStmts.push_back(std::move(stmt));
                }
            } catch (const std::exception& e) {
                std::cerr << "\033[1;31merror:\033[0m " << e.what() << "\n";
            }
        }
        saveHistory(history);
        return 0;
    }
};
