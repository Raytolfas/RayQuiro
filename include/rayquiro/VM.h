#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <iostream>
#include <optional>
#include <random>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <queue>
#include <atomic>
#include <unordered_map>
#include <unordered_set>
#include <iomanip>
#include <vector>
#include <cstring>
#include <cstdint>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <io.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#ifdef __linux__
#include <sys/random.h>
#endif
#endif

#include "Bytecode.h"
#ifndef RQIO_LITE
#include "Framework.h"
#endif

#include "BuiltinModules.h"
#include "Hash.h"
#include "NativeModuleABI.h"
#include "UserPaths.h"
#include "Version.h"
#include "WasmSandbox.h"
#include "Arena.h"

class VM {
public:
    using BuiltinHandler = std::function<std::optional<VMValue>(const std::string&, const std::vector<VMValue>&)>;

    VM() = default;

    void setBuiltinHandler(BuiltinHandler handler) {
        builtinHandler_ = std::move(handler);
    }

    VMValue run(const BytecodeProgram& program) {
        globals_.clear();
        globals_["pi"] = VMValue(3.14159265358979323846);
        globals_["math.pi"] = VMValue(3.14159265358979323846);
        globals_["math.e"] = VMValue(2.71828182845904523536);
        globals_["math.inf"] = VMValue(std::numeric_limits<double>::infinity());
        globals_["math.nan"] = VMValue(std::numeric_limits<double>::quiet_NaN());
        stack_.clear();
        try {
            return execute(program, program.entry, {});
        } catch (const VMException& e) {
            throw std::runtime_error(e.formatWithTrace());
        }
    }

    VMValue runPreservingState(const BytecodeProgram& program) {
        if (globals_.find("pi") == globals_.end()) {
            globals_["pi"] = VMValue(3.14159265358979323846);
            globals_["math.pi"] = VMValue(3.14159265358979323846);
            globals_["math.e"] = VMValue(2.71828182845904523536);
            globals_["math.inf"] = VMValue(std::numeric_limits<double>::infinity());
            globals_["math.nan"] = VMValue(std::numeric_limits<double>::quiet_NaN());
        }
        stack_.clear();
        try {
            return execute(program, program.entry, {});
        } catch (const VMException& e) {
            throw std::runtime_error(e.formatWithTrace());
        }
    }

    const std::unordered_map<std::string, VMValue>& getGlobals() const {
        return globals_;
    }

    void setGlobals(const std::unordered_map<std::string, VMValue>& g) {
        globals_ = g;
    }

private:
    struct VMException : std::runtime_error {
        std::string rawMessage;
        std::vector<std::string> frames;

        VMException(std::string msg, std::string frameDesc)
            : std::runtime_error(msg), rawMessage(std::move(msg)) {
            if (!frameDesc.empty()) {
                frames.push_back(std::move(frameDesc));
            }
        }

        std::string formatWithTrace() const {
            if (frames.empty()) return rawMessage;
            std::ostringstream oss;
            oss << rawMessage;
            for (const auto& f : frames) {
                oss << "\n  at " << f;
            }
            return oss.str();
        }
    };

    struct CatchFrame {
        std::size_t catch_addr;
        std::string error_var;
    };

    struct Frame {
        const BytecodeFunction* function = nullptr;
        std::size_t ip = 0;
        std::vector<VMValue> locals;
        std::vector<CatchFrame> catchStack;
    };

    std::unordered_map<std::string, VMValue> globals_;
    std::vector<VMValue> stack_;
    BuiltinHandler builtinHandler_;

    static bool isTruthy(const VMValue& value) {
        if (std::holds_alternative<std::monostate>(value.data)) return false;
        if (std::holds_alternative<bool>(value.data)) return std::get<bool>(value.data);
        if (std::holds_alternative<double>(value.data)) return std::get<double>(value.data) != 0.0;
        if (std::holds_alternative<std::string>(value.data)) return !std::get<std::string>(value.data).empty();
        if (std::holds_alternative<VMValue::Array>(value.data)) return !std::get<VMValue::Array>(value.data).empty();
        if (std::holds_alternative<VMValue::Object>(value.data)) return !std::get<VMValue::Object>(value.data).empty();
        return false;
    }

    static bool isNull(const VMValue& value) {
        return std::holds_alternative<std::monostate>(value.data);
    }

    static double toNumber(const VMValue& value) {
        if (std::holds_alternative<double>(value.data)) return std::get<double>(value.data);
        if (std::holds_alternative<bool>(value.data)) return std::get<bool>(value.data) ? 1.0 : 0.0;
        if (std::holds_alternative<std::string>(value.data)) {
            try {
                return std::stod(std::get<std::string>(value.data));
            } catch (...) {
                return 0.0;
            }
        }
        return 0.0;
    }

    static std::string toString(const VMValue& value) {
        if (std::holds_alternative<std::monostate>(value.data)) return "null";
        if (std::holds_alternative<double>(value.data)) {
            std::string raw = std::to_string(std::get<double>(value.data));
            while (raw.size() > 2 && raw.back() == '0') raw.pop_back();
            if (!raw.empty() && raw.back() == '.') raw.pop_back();
            return raw;
        }
        if (std::holds_alternative<std::string>(value.data)) return std::get<std::string>(value.data);
        if (std::holds_alternative<bool>(value.data)) return std::get<bool>(value.data) ? "true" : "false";
        if (std::holds_alternative<VMValue::Array>(value.data)) {
            const auto& items = std::get<VMValue::Array>(value.data);
            std::string result = "[";
            for (std::size_t i = 0; i < items.size(); ++i) {
                if (i) result += ", ";
                result += toString(items[i]);
            }
            result += "]";
            return result;
        }
        if (std::holds_alternative<VMValue::Object>(value.data)) {
            const auto& object = std::get<VMValue::Object>(value.data);
            std::string result = "{";
            bool first = true;
            for (const auto& [key, item] : object) {
                if (!first) result += ", ";
                first = false;
                result += key + ": " + toString(item);
            }
            result += "}";
            return result;
        }
        return "[complex]";
    }

    static int sizeOf(const VMValue& value) {
        if (std::holds_alternative<std::string>(value.data)) return static_cast<int>(std::get<std::string>(value.data).size());
        if (std::holds_alternative<VMValue::Array>(value.data)) return static_cast<int>(std::get<VMValue::Array>(value.data).size());
        if (std::holds_alternative<VMValue::Object>(value.data)) return static_cast<int>(std::get<VMValue::Object>(value.data).size());
        return 0;
    }

    static VMValue indexInto(const VMValue& target, const VMValue& index) {
        const int slot = static_cast<int>(toNumber(index));
        if (std::holds_alternative<std::string>(target.data)) {
            const auto& text = std::get<std::string>(target.data);
            if (slot < 0 || slot >= static_cast<int>(text.size())) return VMValue();
            return VMValue(std::string(1, text[static_cast<std::size_t>(slot)]));
        }
        if (std::holds_alternative<VMValue::Array>(target.data)) {
            const auto& items = std::get<VMValue::Array>(target.data);
            if (slot < 0 || slot >= static_cast<int>(items.size())) return VMValue();
            return items[static_cast<std::size_t>(slot)];
        }
        if (std::holds_alternative<VMValue::Object>(target.data)) {
            const auto& object = std::get<VMValue::Object>(target.data);
            const std::string key = toString(index);
            const auto found = object.find(key);
            if (found != object.end()) {
                return found->second;
            }
            return VMValue();
        }
        return VMValue();
    }

    static std::string jsonEscapeText(const std::string& value) {
        std::string result;
        result.reserve(value.size() + 8);
        for (char ch : value) {
            switch (ch) {
            case '\\': result += "\\\\"; break;
            case '"': result += "\\\""; break;
            case '\n': result += "\\n"; break;
            case '\r': result += "\\r"; break;
            case '\t': result += "\\t"; break;
            default: result += ch; break;
            }
        }
        return result;
    }

    static std::string jsonStringifyValue(const VMValue& value) {
        if (std::holds_alternative<std::monostate>(value.data)) return "null";
        if (std::holds_alternative<double>(value.data)) return toString(value);
        if (std::holds_alternative<std::string>(value.data)) return "\"" + jsonEscapeText(std::get<std::string>(value.data)) + "\"";
        if (std::holds_alternative<bool>(value.data)) return std::get<bool>(value.data) ? "true" : "false";
        if (std::holds_alternative<VMValue::Array>(value.data)) {
            const auto& items = std::get<VMValue::Array>(value.data);
            std::string result = "[";
            for (std::size_t i = 0; i < items.size(); ++i) {
                if (i) result += ",";
                result += jsonStringifyValue(items[i]);
            }
            result += "]";
            return result;
        }
        if (std::holds_alternative<VMValue::Object>(value.data)) {
            const auto& object = std::get<VMValue::Object>(value.data);
            std::string result = "{";
            bool first = true;
            for (const auto& [key, item] : object) {
                if (!first) result += ",";
                first = false;
                result += "\"" + jsonEscapeText(key) + "\":" + jsonStringifyValue(item);
            }
            result += "}";
            return result;
        }
        return "null";
    }

    static void jsonSkipWs(const std::string& text, std::size_t& pos) {
        while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos])) != 0) {
            ++pos;
        }
    }

    static std::string jsonParseString(const std::string& text, std::size_t& pos) {
        if (pos >= text.size() || text[pos] != '"') {
            throw std::runtime_error("Invalid JSON string.");
        }
        ++pos;
        std::string result;
        while (pos < text.size()) {
            const char ch = text[pos++];
            if (ch == '"') return result;
            if (ch == '\\') {
                if (pos >= text.size()) break;
                const char escaped = text[pos++];
                if (escaped == 'n') result += '\n';
                else if (escaped == 'r') result += '\r';
                else if (escaped == 't') result += '\t';
                else result += escaped;
                continue;
            }
            result += ch;
        }
        throw std::runtime_error("Unterminated JSON string.");
    }

    static VMValue jsonParseValue(const std::string& text, std::size_t& pos) {
        jsonSkipWs(text, pos);
        if (pos >= text.size()) {
            throw std::runtime_error("Unexpected end of JSON input.");
        }

        if (text[pos] == '"') {
            return VMValue(jsonParseString(text, pos));
        }
        if (text[pos] == '[') {
            ++pos;
            VMValue::Array values;
            jsonSkipWs(text, pos);
            if (pos < text.size() && text[pos] == ']') {
                ++pos;
                return VMValue(values);
            }
            while (pos < text.size()) {
                values.push_back(jsonParseValue(text, pos));
                jsonSkipWs(text, pos);
                if (pos < text.size() && text[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (pos < text.size() && text[pos] == ']') {
                    ++pos;
                    return VMValue(values);
                }
                throw std::runtime_error("Invalid JSON array.");
            }
            throw std::runtime_error("Unterminated JSON array.");
        }
        if (text[pos] == '{') {
            ++pos;
            VMValue::Object object;
            jsonSkipWs(text, pos);
            if (pos < text.size() && text[pos] == '}') {
                ++pos;
                return VMValue(object);
            }
            while (pos < text.size()) {
                jsonSkipWs(text, pos);
                const std::string key = jsonParseString(text, pos);
                jsonSkipWs(text, pos);
                if (pos >= text.size() || text[pos] != ':') {
                    throw std::runtime_error("Invalid JSON object.");
                }
                ++pos;
                object[key] = jsonParseValue(text, pos);
                jsonSkipWs(text, pos);
                if (pos < text.size() && text[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (pos < text.size() && text[pos] == '}') {
                    ++pos;
                    return VMValue(object);
                }
                throw std::runtime_error("Invalid JSON object.");
            }
            throw std::runtime_error("Unterminated JSON object.");
        }
        if (text.compare(pos, 4, "true") == 0) {
            pos += 4;
            return VMValue(true);
        }
        if (text.compare(pos, 5, "false") == 0) {
            pos += 5;
            return VMValue(false);
        }
        if (text.compare(pos, 4, "null") == 0) {
            pos += 4;
            return VMValue();
        }

        std::size_t end = pos;
        while (end < text.size()) {
            const char ch = text[end];
            if (!(std::isdigit(static_cast<unsigned char>(ch)) != 0 || ch == '-' || ch == '+' || ch == '.' || ch == 'e' || ch == 'E')) {
                break;
            }
            ++end;
        }
        if (end == pos) {
            throw std::runtime_error("Invalid JSON value.");
        }
        const double number = std::stod(text.substr(pos, end - pos));
        pos = end;
        return VMValue(number);
    }

    VMValue execute(const BytecodeProgram& program, const BytecodeFunction& function, const std::vector<VMValue>& args) {
        Frame frame;
        frame.function = &function;

        int totalSlots = std::max(static_cast<int>(args.size()), function.localCount);
        frame.locals.resize(static_cast<std::size_t>(totalSlots));
        if (function.isVariadic && !function.params.empty()) {
            size_t regularCount = function.params.size() - 1;
            for (size_t i = 0; i < regularCount && i < args.size(); ++i) {
                frame.locals[i] = args[i];
            }
            VMValue::Array rest;
            for (size_t i = regularCount; i < args.size(); ++i) {
                rest.push_back(args[i]);
            }
            frame.locals[regularCount] = VMValue(rest);
        } else
        for (std::size_t i = 0; i < args.size(); ++i) {
            frame.locals[i] = args[i];
        }

        while (frame.ip < frame.function->code.size()) {
        try {
            const Instruction instruction = frame.function->code[frame.ip++];
            switch (instruction.op) {
            case OpCode::Constant:
                stack_.push_back(frame.function->constants.at(static_cast<std::size_t>(instruction.a)));
                break;
            case OpCode::Null:
                stack_.push_back(VMValue());
                break;
            case OpCode::True:
                stack_.push_back(VMValue(true));
                break;
            case OpCode::False:
                stack_.push_back(VMValue(false));
                break;
            case OpCode::BuildArray: {
                VMValue::Array items(static_cast<std::size_t>(instruction.a));
                for (std::size_t i = 0; i < items.size(); ++i) {
                    items[items.size() - 1 - i] = pop();
                }
                stack_.push_back(VMValue(items));
                break;
            }
            case OpCode::BuildObject: {
                VMValue::Object obj;
                std::vector<std::pair<std::string, VMValue>> pairs(static_cast<std::size_t>(instruction.a));
                for (int i = static_cast<int>(pairs.size()) - 1; i >= 0; --i) {
                    VMValue val = pop();
                    VMValue key = pop();
                    pairs[static_cast<std::size_t>(i)] = {toString(key), val};
                }
                if (!pairs.empty() && pairs[0].first == "__type__") {
                    auto git = globals_.find(toString(pairs[0].second));
                    if (git != globals_.end() && std::holds_alternative<VMValue::Object>(git->second.data)) {
                        for (const auto& [dk, dv] : std::get<VMValue::Object>(git->second.data)) {
                            if (dk != "__struct__") obj[dk] = dv;
                        }
                    }
                }
                for (auto& [k, v] : pairs) obj[k] = v;
                stack_.push_back(VMValue(obj));
                break;
            }
            case OpCode::GetIndex: {
                const VMValue index = pop();
                const VMValue target = pop();
                stack_.push_back(indexInto(target, index));
                break;
            }
            case OpCode::SetIndex: {

                const VMValue val   = pop();
                const VMValue key   = pop();
                VMValue       obj   = pop();
                if (std::holds_alternative<VMValue::Object>(obj.data)) {
                    std::get<VMValue::Object>(obj.data)[toString(key)] = val;

                } else if (std::holds_alternative<VMValue::Array>(obj.data)) {
                    int idx = static_cast<int>(toNumber(key));
                    auto& arr = std::get<VMValue::Array>(obj.data);
                    if (idx >= 0 && idx < static_cast<int>(arr.size())) {
                        arr[static_cast<std::size_t>(idx)] = val;
                    }
                } else {
                    throw std::runtime_error("Cannot set index on non-object/array");
                }
                stack_.push_back(val);
                break;
            }
            case OpCode::SetGlobalIndex: {

                const VMValue val = pop();
                const VMValue key = pop();
                const std::string name = std::get<std::string>(frame.function->constants.at(static_cast<std::size_t>(instruction.a)).data);
                auto found = globals_.find(name);
                if (found == globals_.end()) throw std::runtime_error("Undefined global: " + name);
                VMValue& target = found->second;
                if (std::holds_alternative<VMValue::Object>(target.data)) {
                    std::get<VMValue::Object>(target.data)[toString(key)] = val;
                } else if (std::holds_alternative<VMValue::Array>(target.data)) {
                    int idx = static_cast<int>(toNumber(key));
                    auto& arr = std::get<VMValue::Array>(target.data);
                    if (idx >= 0 && idx < static_cast<int>(arr.size())) {
                        arr[static_cast<std::size_t>(idx)] = val;
                    } else if (idx == static_cast<int>(arr.size())) {
                        arr.push_back(val);
                    }
                } else {
                    throw std::runtime_error("Cannot set index on non-object/array global: " + name);
                }
                stack_.push_back(val);
                break;
            }
            case OpCode::SetLocalIndex: {

                const VMValue val = pop();
                const VMValue key = pop();
                std::size_t slot = static_cast<std::size_t>(instruction.a);
                if (slot >= frame.locals.size()) frame.locals.resize(slot + 1);
                VMValue& target = frame.locals[slot];
                if (std::holds_alternative<VMValue::Object>(target.data)) {
                    std::get<VMValue::Object>(target.data)[toString(key)] = val;
                } else if (std::holds_alternative<VMValue::Array>(target.data)) {
                    int idx = static_cast<int>(toNumber(key));
                    auto& arr = std::get<VMValue::Array>(target.data);
                    if (idx >= 0 && idx < static_cast<int>(arr.size())) {
                        arr[static_cast<std::size_t>(idx)] = val;
                    } else if (idx == static_cast<int>(arr.size())) {
                        arr.push_back(val);
                    }
                } else {
                    throw std::runtime_error("Cannot set index on non-object/array local");
                }
                stack_.push_back(val);
                break;
            }
            case OpCode::AppendGlobal: {

                const VMValue val = pop();
                const std::string name = std::get<std::string>(frame.function->constants.at(static_cast<std::size_t>(instruction.a)).data);
                auto found = globals_.find(name);
                if (found == globals_.end()) throw std::runtime_error("Undefined global for append: " + name);
                VMValue& target = found->second;
                if (std::holds_alternative<VMValue::Array>(target.data)) {
                    std::get<VMValue::Array>(target.data).push_back(val);
                } else {
                    throw std::runtime_error("Cannot append to non-array global: " + name);
                }
                stack_.push_back(val);
                break;
            }
            case OpCode::AppendLocal: {

                const VMValue val = pop();
                std::size_t slot = static_cast<std::size_t>(instruction.a);
                if (slot >= frame.locals.size()) frame.locals.resize(slot + 1);
                VMValue& target = frame.locals[slot];
                if (std::holds_alternative<VMValue::Array>(target.data)) {
                    std::get<VMValue::Array>(target.data).push_back(val);
                } else {
                    throw std::runtime_error("Cannot append to non-array local");
                }
                stack_.push_back(val);
                break;
            }
            case OpCode::AppendObjGlobal: {

                const VMValue val = pop();
                const VMValue key = pop();
                const std::string name = std::get<std::string>(frame.function->constants.at(static_cast<std::size_t>(instruction.a)).data);
                auto found = globals_.find(name);
                if (found == globals_.end()) throw std::runtime_error("Undefined global for obj-append: " + name);
                VMValue& obj = found->second;
                if (std::holds_alternative<VMValue::Object>(obj.data)) {
                    VMValue& inner = std::get<VMValue::Object>(obj.data)[toString(key)];
                    if (std::holds_alternative<VMValue::Array>(inner.data)) {
                        std::get<VMValue::Array>(inner.data).push_back(val);
                    } else {

                        inner = VMValue::Array{val};
                    }
                } else {
                    throw std::runtime_error("Cannot obj-append to non-object global: " + name);
                }
                stack_.push_back(val);
                break;
            }
            case OpCode::AppendObjLocal: {

                const VMValue val = pop();
                const VMValue key = pop();
                std::size_t slot = static_cast<std::size_t>(instruction.a);
                if (slot >= frame.locals.size()) frame.locals.resize(slot + 1);
                VMValue& obj = frame.locals[slot];
                if (std::holds_alternative<VMValue::Object>(obj.data)) {
                    VMValue& inner = std::get<VMValue::Object>(obj.data)[toString(key)];
                    if (std::holds_alternative<VMValue::Array>(inner.data)) {
                        std::get<VMValue::Array>(inner.data).push_back(val);
                    } else {
                        inner = VMValue::Array{val};
                    }
                } else {
                    throw std::runtime_error("Cannot obj-append to non-object local");
                }
                stack_.push_back(val);
                break;
            }
            case OpCode::Throw: {
                std::string msg = toString(pop());
                throw std::runtime_error(msg);
            }
            case OpCode::Concat: {

                int n = instruction.a;
                std::vector<VMValue> parts(static_cast<std::size_t>(n));
                for (int i = n - 1; i >= 0; --i) parts[static_cast<std::size_t>(i)] = pop();
                std::string result;
                for (const auto& p : parts) result += toString(p);
                stack_.push_back(VMValue(result));
                break;
            }
            case OpCode::Pop:
                if (!stack_.empty()) stack_.pop_back();
                break;
            case OpCode::DefineGlobal: {
                const std::string name = std::get<std::string>(frame.function->constants.at(static_cast<std::size_t>(instruction.a)).data);
                globals_[name] = pop();
                break;
            }
            case OpCode::GetGlobal: {
                const std::string name = std::get<std::string>(frame.function->constants.at(static_cast<std::size_t>(instruction.a)).data);
                const auto found = globals_.find(name);
                if (found == globals_.end()) {
                    const size_t dot = name.find('.');
                    if (dot != std::string::npos) {
                        const std::string base = name.substr(0, dot);
                        const std::string prop = name.substr(dot + 1);
                        const auto baseFound = globals_.find(base);
                        if (baseFound != globals_.end() && std::holds_alternative<VMValue::Object>(baseFound->second.data)) {
                            const auto& obj = std::get<VMValue::Object>(baseFound->second.data);
                            const auto it = obj.find(prop);
                            if (it != obj.end()) {
                                stack_.push_back(it->second);
                                break;
                            }
                        }
                    }
                    throw std::runtime_error("Undefined global: " + name);
                }
                stack_.push_back(found->second);
                break;
            }
            case OpCode::SetGlobal: {
                const std::string name = std::get<std::string>(frame.function->constants.at(static_cast<std::size_t>(instruction.a)).data);
                globals_[name] = peek();
                break;
            }
            case OpCode::GetLocal: {
                std::size_t slot = static_cast<std::size_t>(instruction.a);
                if (slot >= frame.locals.size()) frame.locals.resize(slot + 1);
                stack_.push_back(frame.locals[slot]);
                break;
            }
            case OpCode::SetLocal: {
                std::size_t slot = static_cast<std::size_t>(instruction.a);
                if (slot >= frame.locals.size()) frame.locals.resize(slot + 1);
                frame.locals[slot] = peek();
                break;
            }
            case OpCode::Add: binary([](const VMValue& a, const VMValue& b) {
                    if (std::holds_alternative<double>(a.data) && std::holds_alternative<double>(b.data)) {
                        return VMValue(std::get<double>(a.data) + std::get<double>(b.data));
                    }
                    return VMValue(toString(a) + toString(b));
                }); break;
            case OpCode::Subtract: numeric([](double a, double b) { return a - b; }); break;
            case OpCode::Multiply: numeric([](double a, double b) { return a * b; }); break;
            case OpCode::Divide: numeric([](double a, double b) { return a / b; }); break;
            case OpCode::Modulo: numeric([](double a, double b) { return std::fmod(a, b); }); break;
            case OpCode::BitAnd: numeric([](double a, double b) { return static_cast<double>(static_cast<int64_t>(a) & static_cast<int64_t>(b)); }); break;
            case OpCode::BitOr: numeric([](double a, double b) { return static_cast<double>(static_cast<int64_t>(a) | static_cast<int64_t>(b)); }); break;
            case OpCode::BitXor: numeric([](double a, double b) { return static_cast<double>(static_cast<int64_t>(a) ^ static_cast<int64_t>(b)); }); break;
            case OpCode::Shl: numeric([](double a, double b) { return static_cast<double>(static_cast<int64_t>(a) << static_cast<int64_t>(b)); }); break;
            case OpCode::Shr: numeric([](double a, double b) { return static_cast<double>(static_cast<int64_t>(a) >> static_cast<int64_t>(b)); }); break;
            case OpCode::BitNot: {
                VMValue value = pop();
                stack_.push_back(VMValue(static_cast<double>(~static_cast<int64_t>(toNumber(value)))));
                break;
            }
            case OpCode::Negate: {
                VMValue value = pop();
                stack_.push_back(VMValue(-toNumber(value)));
                break;
            }
            case OpCode::Not: {
                VMValue value = pop();
                stack_.push_back(VMValue(!isTruthy(value)));
                break;
            }
            case OpCode::Equal: compare([](const VMValue& a, const VMValue& b) { return toString(a) == toString(b); }); break;
            case OpCode::NotEqual: compare([](const VMValue& a, const VMValue& b) { return toString(a) != toString(b); }); break;
            case OpCode::Greater: compareNumbers([](double a, double b) { return a > b; }); break;
            case OpCode::GreaterEqual: compareNumbers([](double a, double b) { return a >= b; }); break;
            case OpCode::Less: compareNumbers([](double a, double b) { return a < b; }); break;
            case OpCode::LessEqual: compareNumbers([](double a, double b) { return a <= b; }); break;
            case OpCode::Jump:
                frame.ip = static_cast<std::size_t>(instruction.a);
                break;
            case OpCode::JumpIfFalse:
                if (!isTruthy(peek())) frame.ip = static_cast<std::size_t>(instruction.a);
                break;
            case OpCode::Loop:
                frame.ip = static_cast<std::size_t>(instruction.a);
                break;
            case OpCode::Dup:
                stack_.push_back(peek());
                break;
            case OpCode::JumpIfNotNull:
                if (!isNull(peek())) frame.ip = static_cast<std::size_t>(instruction.b);
                break;
            case OpCode::Call: {
                const std::string name = std::get<std::string>(frame.function->constants.at(static_cast<std::size_t>(instruction.a)).data);
                auto found = program.functions.find(name);
                std::vector<VMValue> callArgs(static_cast<std::size_t>(instruction.b));
                for (std::size_t i = 0; i < callArgs.size(); ++i) {
                    callArgs[callArgs.size() - 1 - i] = pop();
                }
                if (found != program.functions.end()) {
                    stack_.push_back(execute(program, found->second, callArgs));
                    break;
                }
                if (builtinHandler_) {
                    if (const auto result = builtinHandler_(name, callArgs)) {
                        stack_.push_back(*result);
                        break;
                    }
                }
                throw std::runtime_error("Unknown VM function: " + name);
                break;
            }
            case OpCode::Return:
                return stack_.empty() ? VMValue() : pop();
            case OpCode::TryBegin: {

                std::string errorVar = toString(
                    frame.function->constants.at(static_cast<std::size_t>(instruction.b)));
                frame.catchStack.push_back({static_cast<std::size_t>(instruction.a), errorVar});
                break;
            }
            case OpCode::TryEnd: {

                if (!frame.catchStack.empty()) frame.catchStack.pop_back();
                frame.ip = static_cast<std::size_t>(instruction.a);
                break;
            }
            }
        } catch (VMException& e) {
            if (!frame.catchStack.empty()) {
                CatchFrame cf = frame.catchStack.back();
                frame.catchStack.pop_back();
                if (!cf.error_var.empty()) {
                    globals_[cf.error_var] = VMValue(e.rawMessage);
                }
                frame.ip = cf.catch_addr;
            } else {
                const std::size_t instIdx = frame.ip > 0 ? frame.ip - 1 : 0;
                const int line = (instIdx < frame.function->lines.size()) ? frame.function->lines[instIdx] : 0;
                const std::string desc = frame.function->name + (line > 0 ? (":" + std::to_string(line)) : "");
                if (!desc.empty()) {
                    e.frames.push_back(desc);
                }
                throw;
            }
        } catch (const std::exception& e) {
            if (!frame.catchStack.empty()) {
                CatchFrame cf = frame.catchStack.back();
                frame.catchStack.pop_back();
                if (!cf.error_var.empty()) {
                    globals_[cf.error_var] = VMValue(std::string(e.what()));
                }
                frame.ip = cf.catch_addr;
            } else {
                const std::size_t instIdx = frame.ip > 0 ? frame.ip - 1 : 0;
                const int line = (instIdx < frame.function->lines.size()) ? frame.function->lines[instIdx] : 0;
                const std::string desc = frame.function->name + (line > 0 ? (":" + std::to_string(line)) : "");
                throw VMException(e.what(), desc);
            }
        }
        }

        return VMValue();
    }

    VMValue pop() {
        if (stack_.empty()) return VMValue();
        VMValue value = stack_.back();
        stack_.pop_back();
        return value;
    }

    VMValue peek() const {
        if (stack_.empty()) return VMValue();
        return stack_.back();
    }

    template <typename Fn>
    void numeric(Fn&& fn) {
        const VMValue right = pop();
        const VMValue left = pop();
        stack_.push_back(VMValue(fn(toNumber(left), toNumber(right))));
    }

    template <typename Fn>
    void compare(Fn&& fn) {
        const VMValue right = pop();
        const VMValue left = pop();
        stack_.push_back(VMValue(fn(left, right)));
    }

    template <typename Fn>
    void compareNumbers(Fn&& fn) {
        const VMValue right = pop();
        const VMValue left = pop();
        stack_.push_back(VMValue(fn(toNumber(left), toNumber(right))));
    }

    template <typename Fn>
    void binary(Fn&& fn) {
        const VMValue right = pop();
        const VMValue left = pop();
        stack_.push_back(fn(left, right));
    }

    struct VMChannelState {
        std::queue<VMValue> items;
        std::mutex mtx;
        std::condition_variable cv;
        bool closed = false;

        void send(const VMValue& val) {
            std::unique_lock<std::mutex> lock(mtx);
            if (closed) return;
            items.push(val);
            cv.notify_one();
        }

        VMValue recv() {
            std::unique_lock<std::mutex> lock(mtx);
            cv.wait(lock, [this]() { return !items.empty() || closed; });
            if (items.empty()) return VMValue();
            VMValue val = items.front();
            items.pop();
            return val;
        }

        void close() {
            std::unique_lock<std::mutex> lock(mtx);
            closed = true;
            cv.notify_all();
        }
    };

    static inline std::unordered_map<int64_t, std::shared_ptr<VMChannelState>> vmChannelRegistry_;
    static inline std::mutex vmChannelRegistryMutex_;
    static inline std::atomic<int64_t> vmChannelCounter_{0};

    static std::shared_ptr<VMChannelState> getVMChannel(int64_t id) {
        std::lock_guard<std::mutex> lock(vmChannelRegistryMutex_);
        auto it = vmChannelRegistry_.find(id);
        if (it != vmChannelRegistry_.end()) return it->second;
        return nullptr;
    }

    struct VMRawBuffer {
        std::vector<uint8_t> bytes;
    };

    static inline std::unordered_map<int64_t, std::shared_ptr<VMRawBuffer>> vmBufferRegistry_;
    static inline std::mutex vmBufferRegistryMutex_;
    static inline std::atomic<int64_t> vmBufferCounter_{0};

    static inline std::unordered_map<int64_t, std::shared_ptr<std::mutex>> vmMutexRegistry_;
    static inline std::mutex vmMutexRegistryLock_;
    static inline std::atomic<int64_t> vmMutexCounter_{0};

    static std::filesystem::path vmExeDir() {
#ifdef _WIN32
        wchar_t buf[32768] = {};
        DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
        if (len > 0 && len < static_cast<DWORD>(sizeof(buf) / sizeof(buf[0]))) {
            return std::filesystem::path(std::wstring(buf, len)).parent_path();
        }
#elif defined(__APPLE__)
        uint32_t size = 0;
        _NSGetExecutablePath(nullptr, &size);
        if (size > 0) {
            std::string buf(size, '\0');
            if (_NSGetExecutablePath(buf.data(), &size) == 0) {
                return std::filesystem::path(buf.c_str()).parent_path();
            }
        }
#else
        char buf[4096] = {0};
        ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
        if (len > 0) return std::filesystem::path(std::string(buf, static_cast<size_t>(len))).parent_path();
#endif
        return std::filesystem::current_path();
    }

    static std::mt19937& vmRng() {
        thread_local std::mt19937 rng([]() {
            std::random_device rd;
            uint32_t seed = static_cast<uint32_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count());
            return rd() ^ seed;
        }());
        return rng;
    }

    static void fillCsprngBytes(uint8_t* out, size_t count) {
        if (count == 0) return;
#ifdef _WIN32
        using BCryptGenRandomFn = long (__stdcall *)(void*, unsigned char*, unsigned long, unsigned long);
        static BCryptGenRandomFn fn = []() -> BCryptGenRandomFn {
            HMODULE bcrypt = LoadLibraryA("bcrypt.dll");
            if (!bcrypt) return nullptr;
            return reinterpret_cast<BCryptGenRandomFn>(GetProcAddress(bcrypt, "BCryptGenRandom"));
        }();
        if (!fn || fn(nullptr, out, static_cast<unsigned long>(count), 0x00000002UL) != 0) {
            throw std::runtime_error("OS CSPRNG (BCryptGenRandom) failed");
        }
#elif defined(__APPLE__)
        arc4random_buf(out, count);
#elif defined(__linux__)
        size_t offset = 0;
        while (offset < count) {
            ssize_t n = getrandom(out + offset, count - offset, 0);
            if (n > 0) {
                offset += static_cast<size_t>(n);
                continue;
            }
            if (n < 0 && errno == EINTR) continue;
            std::ifstream urandom("/dev/urandom", std::ios::binary);
            if (!urandom) throw std::runtime_error("OS CSPRNG (/dev/urandom) unavailable");
            urandom.read(reinterpret_cast<char*>(out + offset), static_cast<std::streamsize>(count - offset));
            if (urandom.gcount() <= 0) throw std::runtime_error("OS CSPRNG read failed");
            offset += static_cast<size_t>(urandom.gcount());
        }
#else
        std::ifstream urandom("/dev/urandom", std::ios::binary);
        if (!urandom) throw std::runtime_error("OS CSPRNG (/dev/urandom) unavailable");
        urandom.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(count));
        if (static_cast<size_t>(urandom.gcount()) != count) throw std::runtime_error("OS CSPRNG read failed");
#endif
    }

    static inline std::mutex vmSocketMutex_;
    static inline std::unordered_map<int, SOCKET> vmSockets_;
    static inline int vmNextSocketHandle_ = 1;

    static int vmRegisterSocket(SOCKET sock) {
        std::lock_guard<std::mutex> lock(vmSocketMutex_);
        int handle = vmNextSocketHandle_++;
        vmSockets_[handle] = sock;
        return handle;
    }

    static SOCKET vmLookupSocket(int handle) {
        std::lock_guard<std::mutex> lock(vmSocketMutex_);
        auto it = vmSockets_.find(handle);
        return (it == vmSockets_.end()) ? INVALID_SOCKET : it->second;
    }

    static bool vmCloseSocket(int handle) {
        SOCKET sock = INVALID_SOCKET;
        {
            std::lock_guard<std::mutex> lock(vmSocketMutex_);
            auto it = vmSockets_.find(handle);
            if (it == vmSockets_.end()) return false;
            sock = it->second;
            vmSockets_.erase(it);
        }
        closesocket(sock);
        return true;
    }

    static void vmEnsureWsa() {
#ifdef _WIN32
        static bool wsaInit = []() {
            WSADATA wsaData;
            return WSAStartup(MAKEWORD(2, 2), &wsaData) == 0;
        }();
        (void)wsaInit;
#endif
    }

    static void vmSetSocketTimeout(SOCKET sock, int timeoutMs) {
        if (timeoutMs <= 0) return;
#ifdef _WIN32
        DWORD tv = static_cast<DWORD>(timeoutMs);
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
#else
        struct timeval tv{};
        tv.tv_sec = timeoutMs / 1000;
        tv.tv_usec = (timeoutMs % 1000) * 1000;
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
    }

    static SOCKET vmConnectTcp(const std::string& host, int port, int timeoutMs) {
        vmEnsureWsa();
        addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* res = nullptr;
        const std::string portStr = std::to_string(port);
        if (getaddrinfo(host.c_str(), portStr.c_str(), &hints, &res) != 0 || !res) {
            return INVALID_SOCKET;
        }
        SOCKET connected = INVALID_SOCKET;
        for (addrinfo* p = res; p != nullptr; p = p->ai_next) {
            SOCKET s = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
            if (s == INVALID_SOCKET) continue;
            vmSetSocketTimeout(s, timeoutMs);
            if (connect(s, p->ai_addr, static_cast<int>(p->ai_addrlen)) != SOCKET_ERROR) {
                connected = s;
                break;
            }
            closesocket(s);
        }
        freeaddrinfo(res);
        return connected;
    }

    static std::string vmUrlEncode(const std::string& input) {
        static const char* kHex = "0123456789ABCDEF";
        std::string out;
        out.reserve(input.size());
        for (unsigned char c : input) {
            if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
                out.push_back(static_cast<char>(c));
            } else {
                out.push_back('%');
                out.push_back(kHex[(c >> 4) & 0x0F]);
                out.push_back(kHex[c & 0x0F]);
            }
        }
        return out;
    }

    static std::string vmUrlDecode(const std::string& input) {
        std::string out;
        out.reserve(input.size());
        for (size_t i = 0; i < input.size(); ++i) {
            if (input[i] == '+') {
                out.push_back(' ');
            } else if (input[i] == '%' && i + 2 < input.size()) {
                int hi = RayQuiroHash::hexNibble(input[i + 1]);
                int lo = RayQuiroHash::hexNibble(input[i + 2]);
                if (hi >= 0 && lo >= 0) {
                    out.push_back(static_cast<char>((hi << 4) | lo));
                    i += 2;
                    continue;
                }
                out.push_back(input[i]);
            } else {
                out.push_back(input[i]);
            }
        }
        return out;
    }

    static VMValue::Object vmUrlParse(const std::string& rawUrl) {
        VMValue::Object res;
        std::string rest = rawUrl;
        std::string scheme;
        size_t schemeEnd = rest.find("://");
        if (schemeEnd != std::string::npos) {
            scheme = rest.substr(0, schemeEnd);
            rest = rest.substr(schemeEnd + 3);
        }
        std::string fragment;
        size_t hashPos = rest.find('#');
        if (hashPos != std::string::npos) {
            fragment = rest.substr(hashPos + 1);
            rest = rest.substr(0, hashPos);
        }
        std::string query;
        size_t qPos = rest.find('?');
        if (qPos != std::string::npos) {
            query = rest.substr(qPos + 1);
            rest = rest.substr(0, qPos);
        }
        std::string hostPort;
        std::string path = "/";
        size_t slashPos = rest.find('/');
        if (slashPos != std::string::npos) {
            hostPort = rest.substr(0, slashPos);
            path = rest.substr(slashPos);
        } else {
            hostPort = rest;
        }
        std::string host = hostPort;
        int port = (scheme == "https") ? 443 : (scheme == "http" ? 80 : 0);
        if (!hostPort.empty() && hostPort.front() == '[') {
            size_t closeB = hostPort.find(']');
            if (closeB != std::string::npos) {
                host = hostPort.substr(1, closeB - 1);
                if (closeB + 1 < hostPort.size() && hostPort[closeB + 1] == ':') {
                    port = std::atoi(hostPort.substr(closeB + 2).c_str());
                }
            }
        } else {
            size_t colon = hostPort.rfind(':');
            if (colon != std::string::npos) {
                host = hostPort.substr(0, colon);
                port = std::atoi(hostPort.substr(colon + 1).c_str());
            }
        }
        res["scheme"] = VMValue(scheme);
        res["host"] = VMValue(host);
        res["port"] = VMValue(static_cast<double>(port));
        res["path"] = VMValue(path);
        res["query"] = VMValue(query);
        res["fragment"] = VMValue(fragment);
        return res;
    }

    static std::string vmDecodeChunked(const std::string& body) {
        std::string out;
        size_t pos = 0;
        while (pos < body.size()) {
            size_t lineEnd = body.find("\r\n", pos);
            if (lineEnd == std::string::npos) break;
            std::string sizeStr = body.substr(pos, lineEnd - pos);
            size_t semi = sizeStr.find(';');
            if (semi != std::string::npos) sizeStr = sizeStr.substr(0, semi);
            size_t chunkSize = 0;
            try {
                chunkSize = std::stoull(sizeStr, nullptr, 16);
            } catch (...) {
                break;
            }
            pos = lineEnd + 2;
            if (chunkSize == 0) break;
            if (pos + chunkSize > body.size()) {
                out.append(body.data() + pos, body.size() - pos);
                break;
            }
            out.append(body.data() + pos, chunkSize);
            pos += chunkSize + 2;
        }
        return out;
    }

    static VMValue vmHttpRequest(
        const std::string& method,
        std::string url,
        const VMValue::Object& reqHeaders,
        const std::string& body,
        int timeoutMs
    ) {
        std::string curMethod = method;
        std::string curBody = body;
        for (int redirect = 0; redirect < 6; ++redirect) {
            if (url.rfind("https://", 0) == 0) {
                throw std::runtime_error("HTTPS/TLS is not yet supported in VM http client: " + url);
            }
            if (url.rfind("http://", 0) != 0) {
                throw std::runtime_error("Unsupported URL scheme: " + url);
            }
            auto parsed = vmUrlParse(url);
            std::string host = std::get<std::string>(parsed["host"].data);
            int port = static_cast<int>(std::get<double>(parsed["port"].data));
            std::string path = std::get<std::string>(parsed["path"].data);
            std::string query = std::get<std::string>(parsed["query"].data);
            if (!query.empty()) path += "?" + query;
            if (host.empty() || port <= 0) {
                throw std::runtime_error("Invalid HTTP URL: " + url);
            }
            SOCKET sock = vmConnectTcp(host, port, timeoutMs);
            if (sock == INVALID_SOCKET) {
                throw std::runtime_error("Failed to connect to " + host + ":" + std::to_string(port));
            }
            std::ostringstream req;
            req << curMethod << " " << path << " HTTP/1.1\r\n";
            bool hasHost = false;
            bool hasContentLength = false;
            bool hasConnection = false;
            bool hasAcceptEncoding = false;
            for (const auto& [hk, hv] : reqHeaders) {
                std::string lowerK = hk;
                std::transform(lowerK.begin(), lowerK.end(), lowerK.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (lowerK == "host") hasHost = true;
                else if (lowerK == "content-length") hasContentLength = true;
                else if (lowerK == "connection") hasConnection = true;
                else if (lowerK == "accept-encoding") hasAcceptEncoding = true;
                req << hk << ": " << toString(hv) << "\r\n";
            }
            if (!hasHost) {
                req << "Host: " << host;
                if (port != 80) req << ":" << port;
                req << "\r\n";
            }
            if (!hasConnection) req << "Connection: close\r\n";
            if (!hasAcceptEncoding) req << "Accept-Encoding: identity\r\n";
            if (!curBody.empty() && !hasContentLength) {
                req << "Content-Length: " << curBody.size() << "\r\n";
            }
            req << "\r\n";
            if (!curBody.empty()) req << curBody;
            std::string payload = req.str();
            size_t totalSent = 0;
            while (totalSent < payload.size()) {
                int sent = send(sock, payload.data() + totalSent, static_cast<int>(payload.size() - totalSent), 0);
                if (sent <= 0) {
                    closesocket(sock);
                    throw std::runtime_error("Failed sending HTTP request");
                }
                totalSent += static_cast<size_t>(sent);
            }
            std::string response;
            char buffer[4096];
            while (true) {
                int received = recv(sock, buffer, sizeof(buffer), 0);
                if (received <= 0) break;
                response.append(buffer, static_cast<size_t>(received));
            }
            closesocket(sock);

            size_t hEnd = response.find("\r\n\r\n");
            std::string headerBlock = (hEnd != std::string::npos) ? response.substr(0, hEnd) : response;
            std::string respBody = (hEnd != std::string::npos) ? response.substr(hEnd + 4) : "";
            std::istringstream hStream(headerBlock);
            std::string statusLine;
            std::getline(hStream, statusLine);
            if (!statusLine.empty() && statusLine.back() == '\r') statusLine.pop_back();
            std::istringstream sLine(statusLine);
            std::string httpVer;
            int statusCode = 0;
            sLine >> httpVer >> statusCode;

            VMValue::Object respHeaders;
            std::string location;
            bool isChunked = false;
            std::string hLine;
            while (std::getline(hStream, hLine)) {
                if (!hLine.empty() && hLine.back() == '\r') hLine.pop_back();
                size_t col = hLine.find(':');
                if (col == std::string::npos) continue;
                std::string k = hLine.substr(0, col);
                std::string v = hLine.substr(col + 1);
                while (!v.empty() && (v.front() == ' ' || v.front() == '\t')) v.erase(v.begin());
                std::string lowerK = k;
                std::transform(lowerK.begin(), lowerK.end(), lowerK.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                respHeaders[lowerK] = VMValue(v);
                if (lowerK == "location") location = v;
                if (lowerK == "transfer-encoding") {
                    std::string lv = v;
                    std::transform(lv.begin(), lv.end(), lv.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    if (lv.find("chunked") != std::string::npos) isChunked = true;
                }
            }
            if ((statusCode == 301 || statusCode == 302 || statusCode == 303 || statusCode == 307 || statusCode == 308) && !location.empty()) {
                if (location.rfind("http://", 0) == 0 || location.rfind("https://", 0) == 0) {
                    url = location;
                } else if (!location.empty() && location.front() == '/') {
                    url = "http://" + host + (port != 80 ? (":" + std::to_string(port)) : "") + location;
                } else {
                    size_t lastSlash = path.rfind('/');
                    std::string baseDir = (lastSlash != std::string::npos) ? path.substr(0, lastSlash + 1) : "/";
                    url = "http://" + host + (port != 80 ? (":" + std::to_string(port)) : "") + baseDir + location;
                }
                if (statusCode == 303) {
                    curMethod = "GET";
                    curBody.clear();
                }
                continue;
            }
            if (isChunked) {
                respBody = vmDecodeChunked(respBody);
            }
            VMValue::Object res;
            res["status"] = VMValue(static_cast<double>(statusCode));
            res["body"] = VMValue(respBody);
            res["headers"] = VMValue(respHeaders);
            res["url"] = VMValue(url);
            return VMValue(res);
        }
        throw std::runtime_error("Too many HTTP redirects");
    }

    static bool vmGlobMatch(const std::string& pattern, const std::string& text) {
        size_t pi = 0, ti = 0, star = std::string::npos, match = 0;
        while (ti < text.size()) {
            if (pi < pattern.size() && (pattern[pi] == '?' || pattern[pi] == text[ti])) {
                ++pi; ++ti;
            } else if (pi < pattern.size() && pattern[pi] == '*') {
                star = pi++;
                match = ti;
            } else if (star != std::string::npos) {
                pi = star + 1;
                ti = ++match;
            } else {
                return false;
            }
        }
        while (pi < pattern.size() && pattern[pi] == '*') ++pi;
        return pi == pattern.size();
    }

    static VMValue vmProcessExec(const std::string& cmd, const std::vector<std::string>& argv) {
        VMValue::Object result;
#ifdef _WIN32
        auto quoteWinArg = [](const std::string& arg) -> std::string {
            if (arg.empty()) return "\"\"";
            if (arg.find_first_of(" \t\n\v\"") == std::string::npos) return arg;
            std::string out = "\"";
            size_t bs = 0;
            for (char c : arg) {
                if (c == '\\') {
                    ++bs;
                } else if (c == '"') {
                    out.append(bs * 2 + 1, '\\');
                    out.push_back('"');
                    bs = 0;
                } else {
                    out.append(bs, '\\');
                    bs = 0;
                    out.push_back(c);
                }
            }
            out.append(bs * 2, '\\');
            out.push_back('"');
            return out;
        };
        std::string cmdLine = quoteWinArg(cmd);
        for (const auto& a : argv) {
            cmdLine += " " + quoteWinArg(a);
        }
        int wlen = MultiByteToWideChar(CP_UTF8, 0, cmdLine.c_str(), -1, nullptr, 0);
        std::wstring wCmdLine(static_cast<size_t>(std::max(1, wlen)), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, cmdLine.c_str(), -1, wCmdLine.data(), wlen);

        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;
        HANDLE outRead = nullptr, outWrite = nullptr;
        HANDLE errRead = nullptr, errWrite = nullptr;
        if (!CreatePipe(&outRead, &outWrite, &sa, 0) || !CreatePipe(&errRead, &errWrite, &sa, 0)) {
            if (outRead) CloseHandle(outRead);
            if (outWrite) CloseHandle(outWrite);
            throw std::runtime_error("process.exec failed to create pipes");
        }
        SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(errRead, HANDLE_FLAG_INHERIT, 0);

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = outWrite;
        si.hStdError = errWrite;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        PROCESS_INFORMATION pi{};
        BOOL ok = CreateProcessW(nullptr, wCmdLine.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi);
        CloseHandle(outWrite);
        CloseHandle(errWrite);
        if (!ok) {
            CloseHandle(outRead);
            CloseHandle(errRead);
            throw std::runtime_error("process.exec failed to launch: " + cmd);
        }
        auto drainPipe = [](HANDLE h) -> std::string {
            std::string data;
            char buf[4096];
            DWORD readBytes = 0;
            while (ReadFile(h, buf, sizeof(buf), &readBytes, nullptr) && readBytes > 0) {
                data.append(buf, readBytes);
            }
            return data;
        };
        std::string errStr;
        std::thread errThread([&]() { errStr = drainPipe(errRead); });
        std::string outStr = drainPipe(outRead);
        errThread.join();
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD exitCode = 0;
        GetExitCodeProcess(pi.hProcess, &exitCode);
        CloseHandle(outRead);
        CloseHandle(errRead);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        result["code"] = VMValue(static_cast<double>(exitCode));
        result["stdout"] = VMValue(outStr);
        result["stderr"] = VMValue(errStr);
        return VMValue(result);
#else
        int outPipe[2] = {-1, -1};
        int errPipe[2] = {-1, -1};
        if (pipe(outPipe) != 0 || pipe(errPipe) != 0) {
            if (outPipe[0] >= 0) close(outPipe[0]);
            if (outPipe[1] >= 0) close(outPipe[1]);
            throw std::runtime_error("process.exec failed to create pipes");
        }
        pid_t pid = fork();
        if (pid < 0) {
            close(outPipe[0]); close(outPipe[1]);
            close(errPipe[0]); close(errPipe[1]);
            throw std::runtime_error("process.exec fork failed");
        }
        if (pid == 0) {
            dup2(outPipe[1], STDOUT_FILENO);
            dup2(errPipe[1], STDERR_FILENO);
            close(outPipe[0]); close(outPipe[1]);
            close(errPipe[0]); close(errPipe[1]);
            std::vector<char*> cargs;
            cargs.push_back(const_cast<char*>(cmd.c_str()));
            for (const auto& a : argv) cargs.push_back(const_cast<char*>(a.c_str()));
            cargs.push_back(nullptr);
            execvp(cmd.c_str(), cargs.data());
            _exit(127);
        }
        close(outPipe[1]);
        close(errPipe[1]);
        auto drainFd = [](int fd) -> std::string {
            std::string data;
            char buf[4096];
            while (true) {
                ssize_t n = read(fd, buf, sizeof(buf));
                if (n <= 0) break;
                data.append(buf, static_cast<size_t>(n));
            }
            return data;
        };
        std::string errStr;
        std::thread errThread([&]() { errStr = drainFd(errPipe[0]); });
        std::string outStr = drainFd(outPipe[0]);
        errThread.join();
        close(outPipe[0]);
        close(errPipe[0]);
        int status = 0;
        waitpid(pid, &status, 0);
        int exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        result["code"] = VMValue(static_cast<double>(exitCode));
        result["stdout"] = VMValue(outStr);
        result["stderr"] = VMValue(errStr);
        return VMValue(result);
#endif
    }

#ifdef RQIO_LITE
    struct VMDynamicModule {
        void* handle = nullptr;
        RayQuiroModuleInvoke invoke = nullptr;
        RayQuiroModuleFree freeMemory = nullptr;
    };

    static inline std::unordered_map<std::string, VMDynamicModule> vmDynamicModules_;
    static inline std::mutex vmDynamicModulesLock_;

    static std::string vmModuleExt() {
#ifdef _WIN32
        return ".dll";
#elif defined(__APPLE__)
        return ".dylib";
#else
        return ".so";
#endif
    }

    static VMDynamicModule& loadVMDynamicModule(const std::string& modName) {
        std::lock_guard<std::mutex> lock(vmDynamicModulesLock_);
        auto cached = vmDynamicModules_.find(modName);
        if (cached != vmDynamicModules_.end()) return cached->second;

        const std::string filename = modName + vmModuleExt();
        const std::filesystem::path exeDir = vmExeDir();
        const std::filesystem::path cwd = std::filesystem::current_path();
        const std::vector<std::filesystem::path> candidates = {
            exeDir / filename,
            exeDir / "modules" / filename,
            cwd / filename,
            cwd / "modules" / filename,
            cwd / ".rq_modules" / "native" / filename,
            RayQuiroUserPaths::rqioHome() / "modules" / filename,
            RayQuiroUserPaths::systemModulesRoot() / filename
        };

        VMDynamicModule mod;
        std::filesystem::path loadedFrom;
        for (const auto& cand : candidates) {
            if (!std::filesystem::exists(cand) || !std::filesystem::is_regular_file(cand)) continue;
#ifdef _WIN32
            HMODULE h = LoadLibraryA(cand.string().c_str());
            mod.handle = reinterpret_cast<void*>(h);
#else
            mod.handle = dlopen(cand.string().c_str(), RTLD_NOW);
#endif
            if (mod.handle != nullptr) {
                loadedFrom = cand;
                break;
            }
        }
        if (mod.handle == nullptr) {
            throw std::runtime_error("Module '" + modName + "' is not bundled in rqio-lite. Install it with 'rqio module install rayquiro." + modName + "'.");
        }
        RayQuiroModuleAbiVersion abiFn = nullptr;
#ifdef _WIN32
        HMODULE h = reinterpret_cast<HMODULE>(mod.handle);
        mod.invoke = reinterpret_cast<RayQuiroModuleInvoke>(GetProcAddress(h, "rqm_invoke"));
        mod.freeMemory = reinterpret_cast<RayQuiroModuleFree>(GetProcAddress(h, "rqm_free"));
        abiFn = reinterpret_cast<RayQuiroModuleAbiVersion>(GetProcAddress(h, "rqm_abi_version"));
#else
        mod.invoke = reinterpret_cast<RayQuiroModuleInvoke>(dlsym(mod.handle, "rqm_invoke"));
        mod.freeMemory = reinterpret_cast<RayQuiroModuleFree>(dlsym(mod.handle, "rqm_free"));
        abiFn = reinterpret_cast<RayQuiroModuleAbiVersion>(dlsym(mod.handle, "rqm_abi_version"));
#endif
        if (mod.invoke == nullptr || mod.freeMemory == nullptr) {
            throw std::runtime_error("Module '" + loadedFrom.string() + "' is missing rqm_invoke/rqm_free exports.");
        }
        if (abiFn != nullptr && abiFn() != RQIO_MODULE_ABI_VERSION) {
            throw std::runtime_error("Module '" + loadedFrom.string() + "' ABI version mismatch (expected " +
                                     std::to_string(RQIO_MODULE_ABI_VERSION) + ", got " + std::to_string(abiFn()) + ").");
        }
        vmDynamicModules_[modName] = mod;
        return vmDynamicModules_[modName];
    }
#endif

    static std::shared_ptr<VMRawBuffer> getVMBuffer(int64_t id) {
        std::lock_guard<std::mutex> lock(vmBufferRegistryMutex_);
        auto it = vmBufferRegistry_.find(id);
        if (it != vmBufferRegistry_.end()) return it->second;
        return nullptr;
    }

    struct VMFFILibrary {
#ifdef _WIN32
        HMODULE handle = nullptr;
#else
        void* handle = nullptr;
#endif
        std::string path;

        ~VMFFILibrary() {
            if (handle) {
#ifdef _WIN32
                FreeLibrary(handle);
#else
                dlclose(handle);
#endif
            }
        }
    };

    static inline std::unordered_map<int64_t, std::shared_ptr<VMFFILibrary>> vmFFIRegistry_;
    static inline std::mutex vmFFIRegistryMutex_;
    static inline std::atomic<int64_t> vmFFICounter_{0};

    static std::shared_ptr<VMFFILibrary> getVMFFILib(int64_t id) {
        std::lock_guard<std::mutex> lock(vmFFIRegistryMutex_);
        auto it = vmFFIRegistry_.find(id);
        if (it != vmFFIRegistry_.end()) return it->second;
        return nullptr;
    }

public:
    static inline std::vector<std::string>& vmProcessArgs() {
        static std::vector<std::string> s_args;
        return s_args;
    }

    static std::optional<VMValue> callDefaultBuiltin(const std::string& name, const std::vector<VMValue>& args) {
        if (name.rfind("engine.", 0) == 0 || name.rfind("ui.", 0) == 0 || name.rfind("app.", 0) == 0 || name.rfind("web.", 0) == 0) {
            std::string modName;
            std::string fnName;
            size_t dot = name.find('.');
            modName = name.substr(0, dot);
            fnName = name.substr(dot + 1);

            VMValue::Array argArray;
            for (const auto& a : args) argArray.push_back(a);
            std::string payload = jsonStringifyValue(VMValue(argArray));
            char* resultJson = nullptr;
            char* errorMsg = nullptr;
            int code = 1;
#ifdef RQIO_LITE
            VMDynamicModule& mod = loadVMDynamicModule(modName);
            code = mod.invoke(fnName.c_str(), payload.c_str(), &resultJson, &errorMsg);
            std::string resStr = resultJson ? std::string(resultJson) : "null";
            if (resultJson) mod.freeMemory(resultJson);
            if (errorMsg) mod.freeMemory(errorMsg);
#else
            if (modName == "engine") code = rqm_builtin_engine_invoke(fnName.c_str(), payload.c_str(), &resultJson, &errorMsg);
            else if (modName == "ui") code = rqm_builtin_ui_invoke(fnName.c_str(), payload.c_str(), &resultJson, &errorMsg);
            else if (modName == "app") code = rqm_builtin_app_invoke(fnName.c_str(), payload.c_str(), &resultJson, &errorMsg);
            else if (modName == "web") code = rqm_builtin_web_invoke(fnName.c_str(), payload.c_str(), &resultJson, &errorMsg);

            std::string resStr = resultJson ? std::string(resultJson) : "null";
            if (resultJson) rqm_builtin_free(resultJson);
            if (errorMsg) rqm_builtin_free(errorMsg);
#endif

            if (code == 0) {
                size_t p = 0;
                return jsonParseValue(resStr, p);
            }
            return VMValue();
        }
        if (name == "wasm.load" || name == "wasm.load_bytes" || name == "wasm.init") {
            if (args.empty()) return VMValue();
            std::vector<uint8_t> bytes;
            if (std::holds_alternative<std::string>(args[0].data)) {
                const auto& s = std::get<std::string>(args[0].data);
                bytes.assign(s.begin(), s.end());
            } else if (std::holds_alternative<VMValue::Array>(args[0].data)) {
                for (const auto& el : std::get<VMValue::Array>(args[0].data)) {
                    bytes.push_back(static_cast<uint8_t>(toNumber(el)));
                }
            } else if (std::holds_alternative<VMValue::Object>(args[0].data)) {
                const auto& obj = std::get<VMValue::Object>(args[0].data);
                auto bufIt = obj.find("__buffer_id__");
                if (bufIt != obj.end()) {
                    int64_t bId = static_cast<int64_t>(toNumber(bufIt->second));
                    if (auto rawBuf = getVMBuffer(bId)) {
                        bytes = rawBuf->bytes;
                    }
                }
            }
            size_t memLimit = 16 * 1024 * 1024;
            uint64_t quota = 1000000;
            if (args.size() > 1 && std::holds_alternative<VMValue::Object>(args[1].data)) {
                const auto& cfg = std::get<VMValue::Object>(args[1].data);
                auto memIt = cfg.find("memory_limit_mb");
                if (memIt != cfg.end()) memLimit = static_cast<size_t>(toNumber(memIt->second)) * 1024 * 1024;
                auto qIt = cfg.find("max_instructions");
                if (qIt != cfg.end()) quota = static_cast<uint64_t>(toNumber(qIt->second));
            }
            int64_t id = WasmManager::instance().create(std::move(bytes), memLimit, quota);
            VMValue::Object obj;
            obj["__type__"] = VMValue(std::string("WasmModule"));
            obj["__wasm_id__"] = VMValue(static_cast<double>(id));
            return VMValue(obj);
        }
        if (name == "wasm.call" || name == "wasm.invoke") {
            if (args.size() < 2 || !std::holds_alternative<VMValue::Object>(args[0].data)) return VMValue();
            const auto& obj = std::get<VMValue::Object>(args[0].data);
            auto it = obj.find("__wasm_id__");
            if (it == obj.end()) return VMValue();
            int64_t id = static_cast<int64_t>(toNumber(it->second));
            auto instance = WasmManager::instance().get(id);
            if (!instance) return VMValue();
            std::string fnName = toString(args[1]);
            std::vector<double> fnArgs;
            for (size_t i = 2; i < args.size(); ++i) {
                fnArgs.push_back(toNumber(args[i]));
            }
            try {
                double res = instance->invoke(fnName, fnArgs);
                return VMValue(res);
            } catch (const std::exception& e) {
                return VMValue();
            }
        }
        if (name == "wasm.memory_size") {
            if (args.empty() || !std::holds_alternative<VMValue::Object>(args[0].data)) return VMValue(0.0);
            const auto& obj = std::get<VMValue::Object>(args[0].data);
            auto it = obj.find("__wasm_id__");
            if (it == obj.end()) return VMValue(0.0);
            int64_t id = static_cast<int64_t>(toNumber(it->second));
            auto instance = WasmManager::instance().get(id);
            return VMValue(instance ? static_cast<double>(instance->getMemorySize()) : 0.0);
        }
        if (name == "wasm.set_memory_limit") {
            if (args.size() < 2 || !std::holds_alternative<VMValue::Object>(args[0].data)) return VMValue(false);
            const auto& obj = std::get<VMValue::Object>(args[0].data);
            auto it = obj.find("__wasm_id__");
            if (it == obj.end()) return VMValue(false);
            int64_t id = static_cast<int64_t>(toNumber(it->second));
            auto instance = WasmManager::instance().get(id);
            if (instance) {
                instance->setMemoryLimit(static_cast<size_t>(toNumber(args[1])));
                return VMValue(true);
            }
            return VMValue(false);
        }
        if (name == "wasm.set_instruction_quota") {
            if (args.size() < 2 || !std::holds_alternative<VMValue::Object>(args[0].data)) return VMValue(false);
            const auto& obj = std::get<VMValue::Object>(args[0].data);
            auto it = obj.find("__wasm_id__");
            if (it == obj.end()) return VMValue(false);
            int64_t id = static_cast<int64_t>(toNumber(it->second));
            auto instance = WasmManager::instance().get(id);
            if (instance) {
                instance->setInstructionQuota(static_cast<uint64_t>(toNumber(args[1])));
                return VMValue(true);
            }
            return VMValue(false);
        }
        if (name == "wasm.exports") {
            if (args.empty() || !std::holds_alternative<VMValue::Object>(args[0].data)) return VMValue();
            const auto& obj = std::get<VMValue::Object>(args[0].data);
            auto it = obj.find("__wasm_id__");
            if (it == obj.end()) return VMValue();
            int64_t id = static_cast<int64_t>(toNumber(it->second));
            auto instance = WasmManager::instance().get(id);
            if (!instance) return VMValue();
            VMValue::Array items;
            for (const auto& exp : instance->getExports()) {
                items.push_back(VMValue(exp));
            }
            return VMValue(items);
        }
        if (name == "arena.create" || name == "arena_create") {
            size_t cap = !args.empty() ? static_cast<size_t>(std::max(1024.0, toNumber(args[0]))) : 65536;
            int64_t id = ArenaManager::instance().createArena(cap);
            VMValue::Object obj;
            obj["__type__"] = VMValue(std::string("Arena"));
            obj["__arena_id__"] = VMValue(static_cast<double>(id));
            return VMValue(obj);
        }
        if (name == "arena.alloc" || name == "arena_alloc") {
            if (args.size() < 2 || !std::holds_alternative<VMValue::Object>(args[0].data)) return VMValue();
            const auto& obj = std::get<VMValue::Object>(args[0].data);
            auto it = obj.find("__arena_id__");
            if (it == obj.end()) return VMValue();
            int64_t id = static_cast<int64_t>(toNumber(it->second));
            auto arena = ArenaManager::instance().getArena(id);
            if (!arena) return VMValue();
            size_t size = static_cast<size_t>(std::max(0.0, toNumber(args[1])));
            uint8_t* ptr = arena->alloc(size);
            int64_t bid = ++vmBufferCounter_;
            auto buf = std::make_shared<VMRawBuffer>();
            buf->bytes.resize(size, 0);
            {
                std::lock_guard<std::mutex> lock(vmBufferRegistryMutex_);
                vmBufferRegistry_[bid] = buf;
            }
            VMValue::Object bobj;
            bobj["__type__"] = VMValue(std::string("Buffer"));
            bobj["__buf_id__"] = VMValue(static_cast<double>(bid));
            bobj["length"] = VMValue(static_cast<double>(size));
            return VMValue(bobj);
        }
        if (name == "arena.reset" || name == "arena_reset") {
            if (args.empty() || !std::holds_alternative<VMValue::Object>(args[0].data)) return VMValue(false);
            const auto& obj = std::get<VMValue::Object>(args[0].data);
            auto it = obj.find("__arena_id__");
            if (it == obj.end()) return VMValue(false);
            int64_t id = static_cast<int64_t>(toNumber(it->second));
            auto arena = ArenaManager::instance().getArena(id);
            if (arena) {
                arena->reset();
                return VMValue(true);
            }
            return VMValue(false);
        }
        if (name == "arena.used" || name == "arena_used") {
            if (args.empty() || !std::holds_alternative<VMValue::Object>(args[0].data)) return VMValue(0.0);
            const auto& obj = std::get<VMValue::Object>(args[0].data);
            auto it = obj.find("__arena_id__");
            if (it == obj.end()) return VMValue(0.0);
            int64_t id = static_cast<int64_t>(toNumber(it->second));
            auto arena = ArenaManager::instance().getArena(id);
            return VMValue(arena ? static_cast<double>(arena->used()) : 0.0);
        }
        if (name == "arena.capacity" || name == "arena_capacity") {
            if (args.empty() || !std::holds_alternative<VMValue::Object>(args[0].data)) return VMValue(0.0);
            const auto& obj = std::get<VMValue::Object>(args[0].data);
            auto it = obj.find("__arena_id__");
            if (it == obj.end()) return VMValue(0.0);
            int64_t id = static_cast<int64_t>(toNumber(it->second));
            auto arena = ArenaManager::instance().getArena(id);
            return VMValue(arena ? static_cast<double>(arena->capacity()) : 0.0);
        }
        if (name == "arena.destroy" || name == "arena_destroy") {
            if (args.empty() || !std::holds_alternative<VMValue::Object>(args[0].data)) return VMValue(false);
            const auto& obj = std::get<VMValue::Object>(args[0].data);
            auto it = obj.find("__arena_id__");
            if (it == obj.end()) return VMValue(false);
            int64_t id = static_cast<int64_t>(toNumber(it->second));
            return VMValue(ArenaManager::instance().destroyArena(id));
        }
        if (name == "channel") {
            int64_t id = ++vmChannelCounter_;
            auto chan = std::make_shared<VMChannelState>();
            {
                std::lock_guard<std::mutex> lock(vmChannelRegistryMutex_);
                vmChannelRegistry_[id] = chan;
            }
            VMValue::Object obj;
            obj["__type__"] = VMValue(std::string("Channel"));
            obj["__chan_id__"] = VMValue(static_cast<double>(id));
            return VMValue(obj);
        }
        if (name == "channel.send" || name == "channel_send") {
            if (args.size() >= 2 && std::holds_alternative<VMValue::Object>(args[0].data)) {
                const auto& obj = std::get<VMValue::Object>(args[0].data);
                auto it = obj.find("__chan_id__");
                int64_t chanId = it != obj.end() ? static_cast<int64_t>(toNumber(it->second)) : 0;
                if (auto chan = getVMChannel(chanId)) {
                    chan->send(args[1]);
                }
            }
            return VMValue();
        }
        if (name == "channel.recv" || name == "channel_recv") {
            if (!args.empty() && std::holds_alternative<VMValue::Object>(args[0].data)) {
                const auto& obj = std::get<VMValue::Object>(args[0].data);
                auto it = obj.find("__chan_id__");
                int64_t chanId = it != obj.end() ? static_cast<int64_t>(toNumber(it->second)) : 0;
                if (auto chan = getVMChannel(chanId)) {
                    return chan->recv();
                }
            }
            return VMValue();
        }
        if (name == "channel.close" || name == "channel_close") {
            if (!args.empty() && std::holds_alternative<VMValue::Object>(args[0].data)) {
                const auto& obj = std::get<VMValue::Object>(args[0].data);
                auto it = obj.find("__chan_id__");
                int64_t chanId = it != obj.end() ? static_cast<int64_t>(toNumber(it->second)) : 0;
                if (auto chan = getVMChannel(chanId)) {
                    chan->close();
                }
            }
            return VMValue();
        }
        if (name == "ffi.load" || name == "ffi_load") {
            if (args.empty()) throw std::runtime_error("ffi.load requires library path");
            std::string path = toString(args[0]);
#ifdef _WIN32
            HMODULE h = LoadLibraryA(path.c_str());
            if (!h) {
                std::string alt = path + ".dll";
                h = LoadLibraryA(alt.c_str());
            }
#else
            void* h = dlopen(path.c_str(), RTLD_NOW | RTLD_GLOBAL);
            if (!h) {
                std::string alt = "lib" + path + ".so";
                h = dlopen(alt.c_str(), RTLD_NOW | RTLD_GLOBAL);
            }
#endif
            if (!h) throw std::runtime_error("Failed to load library: " + path);
            int64_t id = ++vmFFICounter_;
            auto lib = std::make_shared<VMFFILibrary>();
            lib->handle = h;
            lib->path = path;
            {
                std::lock_guard<std::mutex> lock(vmFFIRegistryMutex_);
                vmFFIRegistry_[id] = lib;
            }
            VMValue::Object obj;
            obj["__type__"] = VMValue(std::string("FFILibrary"));
            obj["__ffi_id__"] = VMValue(static_cast<double>(id));
            obj["path"] = VMValue(path);
            return VMValue(obj);
        }
        if (name == "ffi.sym" || name == "ffi_sym") {
            if (args.size() < 2 || !std::holds_alternative<VMValue::Object>(args[0].data)) return VMValue(false);
            const auto& obj = std::get<VMValue::Object>(args[0].data);
            auto idIt = obj.find("__ffi_id__");
            int64_t id = idIt != obj.end() ? static_cast<int64_t>(toNumber(idIt->second)) : 0;
            auto lib = getVMFFILib(id);
            if (!lib || !lib->handle) return VMValue(false);
            std::string symName = toString(args[1]);
#ifdef _WIN32
            FARPROC sym = GetProcAddress(lib->handle, symName.c_str());
#else
            void* sym = dlsym(lib->handle, symName.c_str());
#endif
            return VMValue(sym != nullptr);
        }
        if (name == "ffi.call" || name == "ffi_call") {
            if (args.size() < 2 || !std::holds_alternative<VMValue::Object>(args[0].data)) throw std::runtime_error("ffi.call requires FFILibrary and symbol name");
            const auto& obj = std::get<VMValue::Object>(args[0].data);
            auto idIt = obj.find("__ffi_id__");
            int64_t id = idIt != obj.end() ? static_cast<int64_t>(toNumber(idIt->second)) : 0;
            auto lib = getVMFFILib(id);
            if (!lib || !lib->handle) throw std::runtime_error("Invalid or closed FFILibrary handle");
            std::string symName = toString(args[1]);
#ifdef _WIN32
            FARPROC sym = GetProcAddress(lib->handle, symName.c_str());
#else
            void* sym = dlsym(lib->handle, symName.c_str());
#endif
            if (!sym) throw std::runtime_error("Symbol not found: " + symName);
            std::vector<intptr_t> rawArgs;
            std::vector<std::string> tempStrings;
            for (size_t i = 2; i < args.size(); ++i) {
                const auto& a = args[i];
                if (std::holds_alternative<double>(a.data)) {
                    rawArgs.push_back(static_cast<intptr_t>(static_cast<int64_t>(std::get<double>(a.data))));
                } else if (std::holds_alternative<std::string>(a.data)) {
                    tempStrings.push_back(std::get<std::string>(a.data));
                    rawArgs.push_back(reinterpret_cast<intptr_t>(tempStrings.back().c_str()));
                } else if (std::holds_alternative<bool>(a.data)) {
                    rawArgs.push_back(std::get<bool>(a.data) ? 1 : 0);
                } else if (std::holds_alternative<std::monostate>(a.data)) {
                    rawArgs.push_back(0);
                } else if (std::holds_alternative<VMValue::Object>(a.data)) {
                    const auto& aobj = std::get<VMValue::Object>(a.data);
                    auto bIt = aobj.find("__buf_id__");
                    if (bIt != aobj.end()) {
                        int64_t bid = static_cast<int64_t>(toNumber(bIt->second));
                        if (auto buf = getVMBuffer(bid)) {
                            rawArgs.push_back(reinterpret_cast<intptr_t>(buf->bytes.data()));
                        } else {
                            rawArgs.push_back(0);
                        }
                    } else {
                        rawArgs.push_back(0);
                    }
                } else {
                    rawArgs.push_back(0);
                }
            }
            intptr_t ret = 0;
            switch (rawArgs.size()) {
                case 0: ret = reinterpret_cast<intptr_t(*)()>(sym)(); break;
                case 1: ret = reinterpret_cast<intptr_t(*)(intptr_t)>(sym)(rawArgs[0]); break;
                case 2: ret = reinterpret_cast<intptr_t(*)(intptr_t, intptr_t)>(sym)(rawArgs[0], rawArgs[1]); break;
                case 3: ret = reinterpret_cast<intptr_t(*)(intptr_t, intptr_t, intptr_t)>(sym)(rawArgs[0], rawArgs[1], rawArgs[2]); break;
                case 4: ret = reinterpret_cast<intptr_t(*)(intptr_t, intptr_t, intptr_t, intptr_t)>(sym)(rawArgs[0], rawArgs[1], rawArgs[2], rawArgs[3]); break;
                case 5: ret = reinterpret_cast<intptr_t(*)(intptr_t, intptr_t, intptr_t, intptr_t, intptr_t)>(sym)(rawArgs[0], rawArgs[1], rawArgs[2], rawArgs[3], rawArgs[4]); break;
                case 6: ret = reinterpret_cast<intptr_t(*)(intptr_t, intptr_t, intptr_t, intptr_t, intptr_t, intptr_t)>(sym)(rawArgs[0], rawArgs[1], rawArgs[2], rawArgs[3], rawArgs[4], rawArgs[5]); break;
                default:
                    throw std::runtime_error("ffi.call supports up to 6 arguments");
            }
            return VMValue(static_cast<double>(ret));
        }
        if (name == "ffi.close" || name == "ffi_close") {
            if (!args.empty() && std::holds_alternative<VMValue::Object>(args[0].data)) {
                const auto& obj = std::get<VMValue::Object>(args[0].data);
                auto idIt = obj.find("__ffi_id__");
                if (idIt != obj.end()) {
                    int64_t id = static_cast<int64_t>(toNumber(idIt->second));
                    std::lock_guard<std::mutex> lock(vmFFIRegistryMutex_);
                    vmFFIRegistry_.erase(id);
                }
            }
            return VMValue();
        }
        if (name == "buffer.alloc" || name == "buffer_alloc") {
            size_t size = !args.empty() ? static_cast<size_t>(std::max(0.0, toNumber(args[0]))) : 0;
            int64_t id = ++vmBufferCounter_;
            auto buf = std::make_shared<VMRawBuffer>();
            buf->bytes.resize(size, 0);
            {
                std::lock_guard<std::mutex> lock(vmBufferRegistryMutex_);
                vmBufferRegistry_[id] = buf;
            }
            VMValue::Object obj;
            obj["__type__"] = VMValue(std::string("Buffer"));
            obj["__buf_id__"] = VMValue(static_cast<double>(id));
            obj["length"] = VMValue(static_cast<double>(size));
            return VMValue(obj);
        }
        if (name == "buffer.from_string" || name == "buffer_from_string") {
            std::string s = !args.empty() ? toString(args[0]) : "";
            int64_t id = ++vmBufferCounter_;
            auto buf = std::make_shared<VMRawBuffer>();
            buf->bytes.assign(s.begin(), s.end());
            {
                std::lock_guard<std::mutex> lock(vmBufferRegistryMutex_);
                vmBufferRegistry_[id] = buf;
            }
            VMValue::Object obj;
            obj["__type__"] = VMValue(std::string("Buffer"));
            obj["__buf_id__"] = VMValue(static_cast<double>(id));
            obj["length"] = VMValue(static_cast<double>(buf->bytes.size()));
            return VMValue(obj);
        }
        if (name == "buffer.to_string" || name == "buffer_to_string") {
            if (!args.empty() && std::holds_alternative<VMValue::Object>(args[0].data)) {
                const auto& obj = std::get<VMValue::Object>(args[0].data);
                auto it = obj.find("__buf_id__");
                int64_t bid = it != obj.end() ? static_cast<int64_t>(toNumber(it->second)) : 0;
                if (auto buf = getVMBuffer(bid)) {
                    return VMValue(std::string(buf->bytes.begin(), buf->bytes.end()));
                }
            }
            return VMValue(std::string(""));
        }
        if (name == "buffer.size" || name == "buffer_size" || name == "buffer.len") {
            if (!args.empty() && std::holds_alternative<VMValue::Object>(args[0].data)) {
                const auto& obj = std::get<VMValue::Object>(args[0].data);
                auto it = obj.find("__buf_id__");
                int64_t bid = it != obj.end() ? static_cast<int64_t>(toNumber(it->second)) : 0;
                if (auto buf = getVMBuffer(bid)) {
                    return VMValue(static_cast<double>(buf->bytes.size()));
                }
            }
            return VMValue(0.0);
        }
        if (name == "buffer.get_u8" || name == "buffer_get_u8") {
            if (args.size() >= 2 && std::holds_alternative<VMValue::Object>(args[0].data)) {
                const auto& obj = std::get<VMValue::Object>(args[0].data);
                auto it = obj.find("__buf_id__");
                int64_t bid = it != obj.end() ? static_cast<int64_t>(toNumber(it->second)) : 0;
                size_t offset = static_cast<size_t>(std::max(0.0, toNumber(args[1])));
                if (auto buf = getVMBuffer(bid)) {
                    if (offset < buf->bytes.size()) {
                        return VMValue(static_cast<double>(buf->bytes[offset]));
                    }
                }
            }
            return VMValue(0.0);
        }
        if (name == "buffer.set_u8" || name == "buffer_set_u8") {
            if (args.size() >= 3 && std::holds_alternative<VMValue::Object>(args[0].data)) {
                const auto& obj = std::get<VMValue::Object>(args[0].data);
                auto it = obj.find("__buf_id__");
                int64_t bid = it != obj.end() ? static_cast<int64_t>(toNumber(it->second)) : 0;
                size_t offset = static_cast<size_t>(std::max(0.0, toNumber(args[1])));
                uint8_t val = static_cast<uint8_t>(toNumber(args[2]));
                if (auto buf = getVMBuffer(bid)) {
                    if (offset < buf->bytes.size()) {
                        buf->bytes[offset] = val;
                    }
                }
            }
            return VMValue();
        }
        if (name == "buffer.get_i32" || name == "buffer_get_i32") {
            if (args.size() >= 2 && std::holds_alternative<VMValue::Object>(args[0].data)) {
                const auto& obj = std::get<VMValue::Object>(args[0].data);
                auto it = obj.find("__buf_id__");
                int64_t bid = it != obj.end() ? static_cast<int64_t>(toNumber(it->second)) : 0;
                size_t offset = static_cast<size_t>(std::max(0.0, toNumber(args[1])));
                if (auto buf = getVMBuffer(bid)) {
                    if (offset + 4 <= buf->bytes.size()) {
                        int32_t val = 0;
                        std::memcpy(&val, buf->bytes.data() + offset, 4);
                        return VMValue(static_cast<double>(val));
                    }
                }
            }
            return VMValue(0.0);
        }
        if (name == "buffer.set_i32" || name == "buffer_set_i32") {
            if (args.size() >= 3 && std::holds_alternative<VMValue::Object>(args[0].data)) {
                const auto& obj = std::get<VMValue::Object>(args[0].data);
                auto it = obj.find("__buf_id__");
                int64_t bid = it != obj.end() ? static_cast<int64_t>(toNumber(it->second)) : 0;
                size_t offset = static_cast<size_t>(std::max(0.0, toNumber(args[1])));
                int32_t val = static_cast<int32_t>(toNumber(args[2]));
                if (auto buf = getVMBuffer(bid)) {
                    if (offset + 4 <= buf->bytes.size()) {
                        std::memcpy(buf->bytes.data() + offset, &val, 4);
                    }
                }
            }
            return VMValue();
        }
        if (name == "buffer.get_f64" || name == "buffer_get_f64") {
            if (args.size() >= 2 && std::holds_alternative<VMValue::Object>(args[0].data)) {
                const auto& obj = std::get<VMValue::Object>(args[0].data);
                auto it = obj.find("__buf_id__");
                int64_t bid = it != obj.end() ? static_cast<int64_t>(toNumber(it->second)) : 0;
                size_t offset = static_cast<size_t>(std::max(0.0, toNumber(args[1])));
                if (auto buf = getVMBuffer(bid)) {
                    if (offset + 8 <= buf->bytes.size()) {
                        double val = 0.0;
                        std::memcpy(&val, buf->bytes.data() + offset, 8);
                        return VMValue(val);
                    }
                }
            }
            return VMValue(0.0);
        }
        if (name == "buffer.set_f64" || name == "buffer_set_f64") {
            if (args.size() >= 3 && std::holds_alternative<VMValue::Object>(args[0].data)) {
                const auto& obj = std::get<VMValue::Object>(args[0].data);
                auto it = obj.find("__buf_id__");
                int64_t bid = it != obj.end() ? static_cast<int64_t>(toNumber(it->second)) : 0;
                size_t offset = static_cast<size_t>(std::max(0.0, toNumber(args[1])));
                double val = toNumber(args[2]);
                if (auto buf = getVMBuffer(bid)) {
                    if (offset + 8 <= buf->bytes.size()) {
                        std::memcpy(buf->bytes.data() + offset, &val, 8);
                    }
                }
            }
            return VMValue();
        }
        if (name == "buffer.slice" || name == "buffer_slice") {
            if (args.empty() || !std::holds_alternative<VMValue::Object>(args[0].data)) return VMValue();
            const auto& obj = std::get<VMValue::Object>(args[0].data);
            auto it = obj.find("__buf_id__");
            int64_t bid = it != obj.end() ? static_cast<int64_t>(toNumber(it->second)) : 0;
            auto srcBuf = getVMBuffer(bid);
            if (!srcBuf) return VMValue();
            int64_t len = static_cast<int64_t>(srcBuf->bytes.size());
            int64_t start = args.size() > 1 ? static_cast<int64_t>(toNumber(args[1])) : 0;
            int64_t end = args.size() > 2 ? static_cast<int64_t>(toNumber(args[2])) : len;
            if (start < 0) start = std::max<int64_t>(0, len + start);
            if (end < 0) end = std::max<int64_t>(0, len + end);
            start = std::clamp<int64_t>(start, 0, len);
            end = std::clamp<int64_t>(end, start, len);
            size_t sliceSize = static_cast<size_t>(end - start);
            auto newBuf = std::make_shared<VMRawBuffer>();
            newBuf->bytes.resize(sliceSize);
            if (sliceSize > 0) {
                std::memcpy(newBuf->bytes.data(), srcBuf->bytes.data() + start, sliceSize);
            }
            int64_t id = ++vmBufferCounter_;
            {
                std::lock_guard<std::mutex> lock(vmBufferRegistryMutex_);
                vmBufferRegistry_[id] = newBuf;
            }
            VMValue::Object res;
            res["__type__"] = VMValue("Buffer");
            res["__buf_id__"] = VMValue(static_cast<double>(id));
            res["length"] = VMValue(static_cast<double>(sliceSize));
            return VMValue(res);
        }
        if (name == "struct.calcsize" || name == "struct_calcsize") {
            if (args.empty()) return VMValue(0.0);
            std::string fmt = toString(args[0]);
            size_t total = 0;
            for (char c : fmt) {
                if (std::isspace(static_cast<unsigned char>(c))) continue;
                switch (c) {
                    case 'b': case 'B': total += 1; break;
                    case 'h': case 'H': total += 2; break;
                    case 'i': case 'I': case 'l': case 'L': total += 4; break;
                    case 'q': case 'Q': total += 8; break;
                    case 'f': total += 4; break;
                    case 'd': case 'p': total += 8; break;
                    default: break;
                }
            }
            return VMValue(static_cast<double>(total));
        }
        if (name == "struct.pack" || name == "struct_pack") {
            if (args.empty()) return VMValue(VMValue::Object{});
            std::string fmt = toString(args[0]);
            size_t totalSize = 0;
            for (char c : fmt) {
                if (std::isspace(static_cast<unsigned char>(c))) continue;
                switch (c) {
                    case 'b': case 'B': totalSize += 1; break;
                    case 'h': case 'H': totalSize += 2; break;
                    case 'i': case 'I': case 'l': case 'L': totalSize += 4; break;
                    case 'q': case 'Q': totalSize += 8; break;
                    case 'f': totalSize += 4; break;
                    case 'd': case 'p': totalSize += 8; break;
                    default: break;
                }
            }
            int64_t id = ++vmBufferCounter_;
            auto buf = std::make_shared<VMRawBuffer>();
            buf->bytes.resize(totalSize, 0);
            {
                std::lock_guard<std::mutex> lock(vmBufferRegistryMutex_);
                vmBufferRegistry_[id] = buf;
            }
            size_t argIdx = 1;
            size_t offset = 0;
            for (char c : fmt) {
                if (std::isspace(static_cast<unsigned char>(c))) continue;
                VMValue val = argIdx < args.size() ? args[argIdx++] : VMValue(0.0);
                switch (c) {
                    case 'b': {
                        int8_t v = static_cast<int8_t>(toNumber(val));
                        std::memcpy(buf->bytes.data() + offset, &v, 1);
                        offset += 1;
                        break;
                    }
                    case 'B': {
                        uint8_t v = static_cast<uint8_t>(toNumber(val));
                        std::memcpy(buf->bytes.data() + offset, &v, 1);
                        offset += 1;
                        break;
                    }
                    case 'h': {
                        int16_t v = static_cast<int16_t>(toNumber(val));
                        std::memcpy(buf->bytes.data() + offset, &v, 2);
                        offset += 2;
                        break;
                    }
                    case 'H': {
                        uint16_t v = static_cast<uint16_t>(toNumber(val));
                        std::memcpy(buf->bytes.data() + offset, &v, 2);
                        offset += 2;
                        break;
                    }
                    case 'i': case 'l': {
                        int32_t v = static_cast<int32_t>(toNumber(val));
                        std::memcpy(buf->bytes.data() + offset, &v, 4);
                        offset += 4;
                        break;
                    }
                    case 'I': case 'L': {
                        uint32_t v = static_cast<uint32_t>(toNumber(val));
                        std::memcpy(buf->bytes.data() + offset, &v, 4);
                        offset += 4;
                        break;
                    }
                    case 'q': {
                        int64_t v = static_cast<int64_t>(toNumber(val));
                        std::memcpy(buf->bytes.data() + offset, &v, 8);
                        offset += 8;
                        break;
                    }
                    case 'Q': {
                        uint64_t v = static_cast<uint64_t>(toNumber(val));
                        std::memcpy(buf->bytes.data() + offset, &v, 8);
                        offset += 8;
                        break;
                    }
                    case 'f': {
                        float v = static_cast<float>(toNumber(val));
                        std::memcpy(buf->bytes.data() + offset, &v, 4);
                        offset += 4;
                        break;
                    }
                    case 'd': {
                        double v = toNumber(val);
                        std::memcpy(buf->bytes.data() + offset, &v, 8);
                        offset += 8;
                        break;
                    }
                    case 'p': {
                        intptr_t v = 0;
                        if (std::holds_alternative<VMValue::Object>(val.data)) {
                            const auto& o = std::get<VMValue::Object>(val.data);
                            auto bIt = o.find("__buf_id__");
                            if (bIt != o.end()) {
                                int64_t bid = static_cast<int64_t>(toNumber(bIt->second));
                                if (auto b = getVMBuffer(bid)) {
                                    v = reinterpret_cast<intptr_t>(b->bytes.data());
                                }
                            }
                        } else {
                            v = static_cast<intptr_t>(toNumber(val));
                        }
                        std::memcpy(buf->bytes.data() + offset, &v, 8);
                        offset += 8;
                        break;
                    }
                    default:
                        break;
                }
            }
            VMValue::Object obj;
            obj["__type__"] = VMValue(std::string("Buffer"));
            obj["__buf_id__"] = VMValue(static_cast<double>(id));
            obj["length"] = VMValue(static_cast<double>(totalSize));
            return VMValue(obj);
        }
        if (name == "struct.unpack" || name == "struct_unpack") {
            if (args.size() < 2 || !std::holds_alternative<VMValue::Object>(args[1].data)) return VMValue(VMValue::Array{});
            std::string fmt = toString(args[0]);
            const auto& o = std::get<VMValue::Object>(args[1].data);
            auto idIt = o.find("__buf_id__");
            int64_t bid = idIt != o.end() ? static_cast<int64_t>(toNumber(idIt->second)) : 0;
            auto buf = getVMBuffer(bid);
            if (!buf) return VMValue(VMValue::Array{});
            size_t offset = args.size() >= 3 ? static_cast<size_t>(std::max(0.0, toNumber(args[2]))) : 0;
            VMValue::Array res;
            for (char c : fmt) {
                if (std::isspace(static_cast<unsigned char>(c))) continue;
                size_t sz = 0;
                switch (c) {
                    case 'b': case 'B': sz = 1; break;
                    case 'h': case 'H': sz = 2; break;
                    case 'i': case 'I': case 'l': case 'L': sz = 4; break;
                    case 'q': case 'Q': sz = 8; break;
                    case 'f': sz = 4; break;
                    case 'd': case 'p': sz = 8; break;
                    default: break;
                }
                if (offset + sz > buf->bytes.size()) break;
                switch (c) {
                    case 'b': {
                        int8_t v = 0;
                        std::memcpy(&v, buf->bytes.data() + offset, 1);
                        res.push_back(VMValue(static_cast<double>(v)));
                        offset += 1;
                        break;
                    }
                    case 'B': {
                        uint8_t v = 0;
                        std::memcpy(&v, buf->bytes.data() + offset, 1);
                        res.push_back(VMValue(static_cast<double>(v)));
                        offset += 1;
                        break;
                    }
                    case 'h': {
                        int16_t v = 0;
                        std::memcpy(&v, buf->bytes.data() + offset, 2);
                        res.push_back(VMValue(static_cast<double>(v)));
                        offset += 2;
                        break;
                    }
                    case 'H': {
                        uint16_t v = 0;
                        std::memcpy(&v, buf->bytes.data() + offset, 2);
                        res.push_back(VMValue(static_cast<double>(v)));
                        offset += 2;
                        break;
                    }
                    case 'i': case 'l': {
                        int32_t v = 0;
                        std::memcpy(&v, buf->bytes.data() + offset, 4);
                        res.push_back(VMValue(static_cast<double>(v)));
                        offset += 4;
                        break;
                    }
                    case 'I': case 'L': {
                        uint32_t v = 0;
                        std::memcpy(&v, buf->bytes.data() + offset, 4);
                        res.push_back(VMValue(static_cast<double>(v)));
                        offset += 4;
                        break;
                    }
                    case 'q': {
                        int64_t v = 0;
                        std::memcpy(&v, buf->bytes.data() + offset, 8);
                        res.push_back(VMValue(static_cast<double>(v)));
                        offset += 8;
                        break;
                    }
                    case 'Q': {
                        uint64_t v = 0;
                        std::memcpy(&v, buf->bytes.data() + offset, 8);
                        res.push_back(VMValue(static_cast<double>(v)));
                        offset += 8;
                        break;
                    }
                    case 'f': {
                        float v = 0;
                        std::memcpy(&v, buf->bytes.data() + offset, 4);
                        res.push_back(VMValue(static_cast<double>(v)));
                        offset += 4;
                        break;
                    }
                    case 'd': {
                        double v = 0;
                        std::memcpy(&v, buf->bytes.data() + offset, 8);
                        res.push_back(VMValue(v));
                        offset += 8;
                        break;
                    }
                    case 'p': {
                        intptr_t v = 0;
                        std::memcpy(&v, buf->bytes.data() + offset, 8);
                        res.push_back(VMValue(static_cast<double>(v)));
                        offset += 8;
                        break;
                    }
                    default:
                        break;
                }
            }
            return VMValue(res);
        }
        if (name == "print" || name == "println") {
            for (size_t i = 0; i < args.size(); ++i) {
                if (i) std::cout << " ";
                std::cout << toString(args[i]);
            }
            std::cout << std::endl;
            return VMValue();
        }
        if (name == "write" || name == "io.write") {
            for (size_t i = 0; i < args.size(); ++i) {
                if (i) std::cout << " ";
                std::cout << toString(args[i]);
            }
            std::cout << std::flush;
            return VMValue();
        }
        if (name == "eprint" || name == "eprintln") {
            for (size_t i = 0; i < args.size(); ++i) {
                if (i) std::cerr << " ";
                std::cerr << toString(args[i]);
            }
            std::cerr << std::endl;
            return VMValue();
        }
        if (name == "input" || name == "io.read_line" || name == "readline") {
            if (!args.empty()) {
                std::cout << toString(args[0]) << std::flush;
            }
            std::string line;
            if (!std::getline(std::cin, line)) {
                return VMValue(std::string(""));
            }
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            return VMValue(line);
        }
        if (name == "stdin_read" || name == "io.read_all") {
            std::ostringstream ss;
            ss << std::cin.rdbuf();
            return VMValue(ss.str());
        }
        if (name == "str") return VMValue(args.empty() ? "" : toString(args[0]));
        if (name == "num") return VMValue(args.empty() ? 0.0 : toNumber(args[0]));
        if (name == "bool") return VMValue(!args.empty() && isTruthy(args[0]));
        if (name == "type") {
            if (args.empty() || std::holds_alternative<std::monostate>(args[0].data)) return VMValue("null");
            if (std::holds_alternative<double>(args[0].data)) return VMValue("number");
            if (std::holds_alternative<std::string>(args[0].data)) return VMValue("string");
            if (std::holds_alternative<bool>(args[0].data)) return VMValue("bool");
            if (std::holds_alternative<VMValue::Array>(args[0].data)) return VMValue("array");
            if (std::holds_alternative<VMValue::Object>(args[0].data)) return VMValue("object");
            return VMValue("unknown");
        }
        if (name == "len") {
            if (args.empty()) return VMValue(0.0);
            if (std::holds_alternative<std::string>(args[0].data)) return VMValue(static_cast<double>(std::get<std::string>(args[0].data).size()));
            if (std::holds_alternative<VMValue::Array>(args[0].data)) return VMValue(static_cast<double>(std::get<VMValue::Array>(args[0].data).size()));
            if (std::holds_alternative<VMValue::Object>(args[0].data)) return VMValue(static_cast<double>(std::get<VMValue::Object>(args[0].data).size()));
            return VMValue(0.0);
        }
        if (name == "range") {
            double start = 0.0;
            double end = 0.0;
            double step = 1.0;
            if (args.size() == 1) {
                end = toNumber(args[0]);
            } else if (args.size() >= 2) {
                start = toNumber(args[0]);
                end = toNumber(args[1]);
                if (args.size() >= 3) step = toNumber(args[2]);
            }
            if (step == 0.0) return VMValue(VMValue::Array{});
            VMValue::Array result;
            if (step > 0.0) for (double value = start; value < end; value += step) result.push_back(VMValue(value));
            else for (double value = start; value > end; value += step) result.push_back(VMValue(value));
            return VMValue(result);
        }
        if (name == "push") {
            if (args.size() < 2 || !std::holds_alternative<VMValue::Array>(args[0].data)) return VMValue();
            VMValue::Array values = std::get<VMValue::Array>(args[0].data);
            values.push_back(args[1]);
            return VMValue(values);
        }
        if (name == "pop") {
            if (args.empty() || !std::holds_alternative<VMValue::Array>(args[0].data)) return VMValue();
            const auto& values = std::get<VMValue::Array>(args[0].data);
            if (values.empty()) return VMValue();
            return values.back();
        }
        if (name == "keys") {
            VMValue::Array res;
            if (!args.empty() && std::holds_alternative<VMValue::Object>(args[0].data)) {
                for (const auto& kv : std::get<VMValue::Object>(args[0].data)) {
                    res.push_back(VMValue(kv.first));
                }
            }
            return VMValue(res);
        }
        if (name == "values") {
            VMValue::Array res;
            if (!args.empty() && std::holds_alternative<VMValue::Object>(args[0].data)) {
                for (const auto& kv : std::get<VMValue::Object>(args[0].data)) {
                    res.push_back(kv.second);
                }
            }
            return VMValue(res);
        }
        if (name == "entries") {
            VMValue::Array res;
            if (!args.empty() && std::holds_alternative<VMValue::Object>(args[0].data)) {
                for (const auto& kv : std::get<VMValue::Object>(args[0].data)) {
                    VMValue::Array pair;
                    pair.push_back(VMValue(kv.first));
                    pair.push_back(kv.second);
                    res.push_back(VMValue(pair));
                }
            }
            return VMValue(res);
        }
        if (name == "has_key") {
            if (args.size() < 2 || !std::holds_alternative<VMValue::Object>(args[0].data)) return VMValue(false);
            const auto& obj = std::get<VMValue::Object>(args[0].data);
            return VMValue(obj.find(toString(args[1])) != obj.end());
        }
        if (name == "delete_key") {
            if (args.size() < 2 || !std::holds_alternative<VMValue::Object>(args[0].data)) return VMValue(args.empty() ? VMValue() : args[0]);
            VMValue::Object obj = std::get<VMValue::Object>(args[0].data);
            obj.erase(toString(args[1]));
            return VMValue(obj);
        }
        if (name == "merge") {
            VMValue::Object res;
            if (!args.empty() && std::holds_alternative<VMValue::Object>(args[0].data)) {
                res = std::get<VMValue::Object>(args[0].data);
            }
            if (args.size() >= 2 && std::holds_alternative<VMValue::Object>(args[1].data)) {
                for (const auto& kv : std::get<VMValue::Object>(args[1].data)) {
                    res[kv.first] = kv.second;
                }
            }
            return VMValue(res);
        }
        if (name == "sort") {
            if (args.empty() || !std::holds_alternative<VMValue::Array>(args[0].data)) return VMValue(VMValue::Array{});
            VMValue::Array arr = std::get<VMValue::Array>(args[0].data);
            std::sort(arr.begin(), arr.end(), [](const VMValue& a, const VMValue& b) {
                if (std::holds_alternative<double>(a.data) && std::holds_alternative<double>(b.data)) {
                    return std::get<double>(a.data) < std::get<double>(b.data);
                }
                return toString(a) < toString(b);
            });
            return VMValue(arr);
        }
        if (name == "reverse") {
            if (args.empty()) return VMValue();
            if (std::holds_alternative<VMValue::Array>(args[0].data)) {
                VMValue::Array arr = std::get<VMValue::Array>(args[0].data);
                std::reverse(arr.begin(), arr.end());
                return VMValue(arr);
            }
            if (std::holds_alternative<std::string>(args[0].data)) {
                std::string s = std::get<std::string>(args[0].data);
                std::reverse(s.begin(), s.end());
                return VMValue(s);
            }
            return args[0];
        }
        if (name == "index_of") {
            if (args.size() < 2) return VMValue(-1.0);
            if (std::holds_alternative<VMValue::Array>(args[0].data)) {
                const auto& arr = std::get<VMValue::Array>(args[0].data);
                std::string target = toString(args[1]);
                for (size_t i = 0; i < arr.size(); ++i) {
                    if (toString(arr[i]) == target) return VMValue(static_cast<double>(i));
                }
                return VMValue(-1.0);
            }
            if (std::holds_alternative<std::string>(args[0].data)) {
                const auto& s = std::get<std::string>(args[0].data);
                size_t p = s.find(toString(args[1]));
                return VMValue(p == std::string::npos ? -1.0 : static_cast<double>(p));
            }
            return VMValue(-1.0);
        }
        if (name == "shift") {
            if (args.empty() || !std::holds_alternative<VMValue::Array>(args[0].data)) return VMValue();
            const auto& arr = std::get<VMValue::Array>(args[0].data);
            return arr.empty() ? VMValue() : arr.front();
        }
        if (name == "unshift") {
            if (args.size() < 2 || !std::holds_alternative<VMValue::Array>(args[0].data)) return VMValue(VMValue::Array{});
            VMValue::Array arr = std::get<VMValue::Array>(args[0].data);
            arr.insert(arr.begin(), args[1]);
            return VMValue(arr);
        }
        if (name == "unique") {
            if (args.empty() || !std::holds_alternative<VMValue::Array>(args[0].data)) return VMValue(VMValue::Array{});
            const auto& arr = std::get<VMValue::Array>(args[0].data);
            VMValue::Array res;
            std::unordered_set<std::string> seen;
            for (const auto& item : arr) {
                std::string key = toString(item);
                if (seen.insert(key).second) res.push_back(item);
            }
            return VMValue(res);
        }
        if (name == "flat") {
            if (args.empty() || !std::holds_alternative<VMValue::Array>(args[0].data)) return VMValue(VMValue::Array{});
            const auto& arr = std::get<VMValue::Array>(args[0].data);
            VMValue::Array res;
            for (const auto& item : arr) {
                if (std::holds_alternative<VMValue::Array>(item.data)) {
                    for (const auto& sub : std::get<VMValue::Array>(item.data)) res.push_back(sub);
                } else {
                    res.push_back(item);
                }
            }
            return VMValue(res);
        }
        if (name == "zip") {
            VMValue::Array res;
            if (args.size() >= 2 && std::holds_alternative<VMValue::Array>(args[0].data) && std::holds_alternative<VMValue::Array>(args[1].data)) {
                const auto& a = std::get<VMValue::Array>(args[0].data);
                const auto& b = std::get<VMValue::Array>(args[1].data);
                size_t n = std::min(a.size(), b.size());
                for (size_t i = 0; i < n; ++i) {
                    res.push_back(VMValue(VMValue::Array{a[i], b[i]}));
                }
            }
            return VMValue(res);
        }
        if (name == "enumerate") {
            VMValue::Array res;
            if (!args.empty() && std::holds_alternative<VMValue::Array>(args[0].data)) {
                const auto& arr = std::get<VMValue::Array>(args[0].data);
                for (size_t i = 0; i < arr.size(); ++i) {
                    res.push_back(VMValue(VMValue::Array{VMValue(static_cast<double>(i)), arr[i]}));
                }
            }
            return VMValue(res);
        }
        if (name == "sum") {
            double total = 0.0;
            if (!args.empty() && std::holds_alternative<VMValue::Array>(args[0].data)) {
                for (const auto& item : std::get<VMValue::Array>(args[0].data)) {
                    total += toNumber(item);
                }
            }
            return VMValue(total);
        }
        if (name == "chars") {
            VMValue::Array res;
            if (!args.empty()) {
                std::string s = toString(args[0]);
                for (char ch : s) res.push_back(VMValue(std::string(1, ch)));
            }
            return VMValue(res);
        }
        if (name == "mutex.create") {
            int64_t id = ++vmMutexCounter_;
            {
                std::lock_guard<std::mutex> lock(vmMutexRegistryLock_);
                vmMutexRegistry_[id] = std::make_shared<std::mutex>();
            }
            VMValue::Object obj;
            obj["__type__"] = VMValue(std::string("Mutex"));
            obj["__mutex_id__"] = VMValue(static_cast<double>(id));
            return VMValue(obj);
        }
        if (name == "mutex.lock") {
            if (!args.empty() && std::holds_alternative<VMValue::Object>(args[0].data)) {
                auto it = std::get<VMValue::Object>(args[0].data).find("__mutex_id__");
                if (it != std::get<VMValue::Object>(args[0].data).end()) {
                    std::shared_ptr<std::mutex> mtx;
                    {
                        std::lock_guard<std::mutex> lock(vmMutexRegistryLock_);
                        auto mi = vmMutexRegistry_.find(static_cast<int64_t>(toNumber(it->second)));
                        if (mi != vmMutexRegistry_.end()) mtx = mi->second;
                    }
                    if (mtx) { mtx->lock(); return VMValue(true); }
                }
            }
            return VMValue(false);
        }
        if (name == "mutex.unlock") {
            if (!args.empty() && std::holds_alternative<VMValue::Object>(args[0].data)) {
                auto it = std::get<VMValue::Object>(args[0].data).find("__mutex_id__");
                if (it != std::get<VMValue::Object>(args[0].data).end()) {
                    std::shared_ptr<std::mutex> mtx;
                    {
                        std::lock_guard<std::mutex> lock(vmMutexRegistryLock_);
                        auto mi = vmMutexRegistry_.find(static_cast<int64_t>(toNumber(it->second)));
                        if (mi != vmMutexRegistry_.end()) mtx = mi->second;
                    }
                    if (mtx) { mtx->unlock(); return VMValue(true); }
                }
            }
            return VMValue(false);
        }
        if (name == "parse_int") {
            if (args.empty()) return VMValue();
            std::string s = toString(args[0]);
            int base = args.size() >= 2 ? static_cast<int>(toNumber(args[1])) : 10;
            try {
                size_t idx = 0;
                long long val = std::stoll(s, &idx, base);
                while (idx < s.size() && std::isspace(static_cast<unsigned char>(s[idx]))) ++idx;
                if (idx != s.size()) return VMValue();
                return VMValue(static_cast<double>(val));
            } catch (...) {
                return VMValue();
            }
        }
        if (name == "parse_float") {
            if (args.empty()) return VMValue();
            std::string s = toString(args[0]);
            try {
                size_t idx = 0;
                double val = std::stod(s, &idx);
                while (idx < s.size() && std::isspace(static_cast<unsigned char>(s[idx]))) ++idx;
                if (idx != s.size()) return VMValue();
                return VMValue(val);
            } catch (...) {
                return VMValue();
            }
        }
        if (name == "pad_start") {
            if (args.size() < 2) return VMValue(args.empty() ? "" : toString(args[0]));
            std::string s = toString(args[0]);
            size_t targetLen = static_cast<size_t>(std::max(0.0, toNumber(args[1])));
            std::string pad = args.size() >= 3 ? toString(args[2]) : " ";
            if (pad.empty() || s.size() >= targetLen) return VMValue(s);
            std::string prefix;
            while (prefix.size() + s.size() < targetLen) {
                prefix += pad;
            }
            if (prefix.size() + s.size() > targetLen) {
                prefix.resize(targetLen - s.size());
            }
            return VMValue(prefix + s);
        }
        if (name == "pad_end") {
            if (args.size() < 2) return VMValue(args.empty() ? "" : toString(args[0]));
            std::string s = toString(args[0]);
            size_t targetLen = static_cast<size_t>(std::max(0.0, toNumber(args[1])));
            std::string pad = args.size() >= 3 ? toString(args[2]) : " ";
            if (pad.empty() || s.size() >= targetLen) return VMValue(s);
            while (s.size() < targetLen) {
                s += pad;
            }
            if (s.size() > targetLen) {
                s.resize(targetLen);
            }
            return VMValue(s);
        }
        if (name == "trim_start") {
            if (args.empty()) return VMValue("");
            std::string s = toString(args[0]);
            size_t i = 0;
            while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
            return VMValue(s.substr(i));
        }
        if (name == "trim_end") {
            if (args.empty()) return VMValue("");
            std::string s = toString(args[0]);
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
            return VMValue(s);
        }
        if (name == "last_index_of") {
            if (args.size() < 2) return VMValue(-1.0);
            std::string s = toString(args[0]);
            std::string sub = toString(args[1]);
            size_t p = s.rfind(sub);
            return VMValue(p == std::string::npos ? -1.0 : static_cast<double>(p));
        }
        if (name == "to_fixed") {
            if (args.empty()) return VMValue("0");
            double v = toNumber(args[0]);
            int digits = args.size() >= 2 ? std::max(0, std::min(20, static_cast<int>(toNumber(args[1])))) : 2;
            std::ostringstream ss;
            ss << std::fixed << std::setprecision(digits) << v;
            return VMValue(ss.str());
        }
        if (name == "sign") {
            if (args.empty()) return VMValue(0.0);
            double v = toNumber(args[0]);
            return VMValue(v > 0.0 ? 1.0 : (v < 0.0 ? -1.0 : 0.0));
        }
        if (name == "trunc") return VMValue(args.empty() ? 0.0 : std::trunc(toNumber(args[0])));
        if (name == "cbrt") return VMValue(args.empty() ? 0.0 : std::cbrt(toNumber(args[0])));
        if (name == "is_nan") return VMValue(!args.empty() && std::isnan(toNumber(args[0])));
        if (name == "is_inf") return VMValue(!args.empty() && std::isinf(toNumber(args[0])));
        if (name == "join") {
            if (args.empty() || !std::holds_alternative<VMValue::Array>(args[0].data)) return VMValue("");
            const std::string separator = args.size() > 1 ? toString(args[1]) : "";
            const auto& values = std::get<VMValue::Array>(args[0].data);
            std::string result;
            for (std::size_t i = 0; i < values.size(); ++i) {
                if (i) result += separator;
                result += toString(values[i]);
            }
            return VMValue(result);
        }
        if (name == "split") {
            if (args.empty()) return VMValue(VMValue::Array{});
            const std::string text = toString(args[0]);
            const std::string separator = args.size() > 1 ? toString(args[1]) : "";
            VMValue::Array result;
            if (separator.empty()) {
                for (char ch : text) result.push_back(VMValue(std::string(1, ch)));
                return VMValue(result);
            }
            std::size_t start = 0;
            while (true) {
                const std::size_t found = text.find(separator, start);
                if (found == std::string::npos) {
                    result.push_back(VMValue(text.substr(start)));
                    break;
                }
                result.push_back(VMValue(text.substr(start, found - start)));
                start = found + separator.size();
            }
            return VMValue(result);
        }
        if (name == "upper") {
            std::string value = args.empty() ? "" : toString(args[0]);
            std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            return VMValue(value);
        }
        if (name == "lower") {
            std::string value = args.empty() ? "" : toString(args[0]);
            std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return VMValue(value);
        }
        if (name == "contains") {
            if (args.size() < 2) return VMValue(false);
            if (std::holds_alternative<std::string>(args[0].data)) {
                return VMValue(std::get<std::string>(args[0].data).find(toString(args[1])) != std::string::npos);
            }
            if (std::holds_alternative<VMValue::Array>(args[0].data)) {
                const auto& values = std::get<VMValue::Array>(args[0].data);
                for (const auto& value : values) {
                    if (toString(value) == toString(args[1])) return VMValue(true);
                }
            }
            return VMValue(false);
        }
        if (name == "trim") {
            std::string value = args.empty() ? "" : toString(args[0]);
            const auto start = std::find_if_not(value.begin(), value.end(), [](unsigned char c) { return std::isspace(c) != 0; });
            const auto end = std::find_if_not(value.rbegin(), value.rend(), [](unsigned char c) { return std::isspace(c) != 0; }).base();
            return VMValue(start >= end ? "" : std::string(start, end));
        }
        if (name == "replace") {
            if (args.size() < 3) return VMValue(args.empty() ? "" : toString(args[0]));
            std::string text = toString(args[0]);
            const std::string needle = toString(args[1]);
            const std::string replacement = toString(args[2]);
            if (needle.empty()) return VMValue(text);
            size_t start = 0;
            while ((start = text.find(needle, start)) != std::string::npos) {
                text.replace(start, needle.size(), replacement);
                start += replacement.size();
            }
            return VMValue(text);
        }
        if (name == "slice") {
            if (args.empty()) return VMValue();
            const VMValue& source = args[0];
            if (std::holds_alternative<VMValue::Object>(source.data)) {
                const auto& obj = std::get<VMValue::Object>(source.data);
                if (obj.find("__buf_id__") != obj.end()) {
                    return callDefaultBuiltin("buffer.slice", args);
                }
            }
            const int start = args.size() > 1 ? static_cast<int>(toNumber(args[1])) : 0;
            const int end = args.size() > 2 ? static_cast<int>(toNumber(args[2])) : sizeOf(source);
            if (std::holds_alternative<std::string>(source.data)) {
                const auto& text = std::get<std::string>(source.data);
                const int safeStart = std::max(0, start);
                const int safeEnd = std::max(safeStart, std::min(static_cast<int>(text.size()), end));
                return VMValue(text.substr(static_cast<std::size_t>(safeStart), static_cast<std::size_t>(safeEnd - safeStart)));
            }
            if (std::holds_alternative<VMValue::Array>(source.data)) {
                const auto& values = std::get<VMValue::Array>(source.data);
                const int safeStart = std::max(0, start);
                const int safeEnd = std::max(safeStart, std::min(static_cast<int>(values.size()), end));
                VMValue::Array result;
                for (int i = safeStart; i < safeEnd; ++i) result.push_back(values[static_cast<std::size_t>(i)]);
                return VMValue(result);
            }
            return VMValue();
        }
        if (name == "floor") return VMValue(args.empty() ? 0.0 : std::floor(toNumber(args[0])));
        if (name == "ceil") return VMValue(args.empty() ? 0.0 : std::ceil(toNumber(args[0])));
        if (name == "round") return VMValue(args.empty() ? 0.0 : std::round(toNumber(args[0])));
        if (name == "sqrt") return VMValue(args.empty() ? 0.0 : std::sqrt(toNumber(args[0])));
        if (name == "abs") return VMValue(args.empty() ? 0.0 : std::abs(toNumber(args[0])));
        if (name == "pow") return VMValue(args.size() < 2 ? 0.0 : std::pow(toNumber(args[0]), toNumber(args[1])));
        if (name == "sin") return VMValue(args.empty() ? 0.0 : std::sin(toNumber(args[0])));
        if (name == "cos") return VMValue(args.empty() ? 0.0 : std::cos(toNumber(args[0])));
        if (name == "tan") return VMValue(args.empty() ? 0.0 : std::tan(toNumber(args[0])));
        if (name == "log") return VMValue(args.empty() ? 0.0 : std::log(toNumber(args[0])));
        if (name == "min") {
            if (args.empty()) return VMValue(0.0);
            double result = toNumber(args[0]);
            for (std::size_t i = 1; i < args.size(); ++i) result = std::min(result, toNumber(args[i]));
            return VMValue(result);
        }
        if (name == "max") {
            if (args.empty()) return VMValue(0.0);
            double result = toNumber(args[0]);
            for (std::size_t i = 1; i < args.size(); ++i) result = std::max(result, toNumber(args[i]));
            return VMValue(result);
        }
        if (name == "clamp") {
            if (args.empty()) return VMValue(0.0);
            const double value = toNumber(args[0]);
            const double minValue = args.size() > 1 ? toNumber(args[1]) : 0.0;
            const double maxValue = args.size() > 2 ? toNumber(args[2]) : minValue;
            return VMValue(std::max(minValue, std::min(value, maxValue)));
        }
        if (name == "sleep" || name == "time.sleep") {
            const int duration = args.empty() ? 0 : static_cast<int>(toNumber(args[0]));
            std::this_thread::sleep_for(std::chrono::milliseconds(duration));
            return VMValue();
        }
        if (name == "clock.ms" || name == "time.now_ms") {
            const auto now = std::chrono::steady_clock::now().time_since_epoch();
            return VMValue(static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count()));
        }
        if (name == "time.unix_ms") {
            const auto now = std::chrono::system_clock::now().time_since_epoch();
            return VMValue(static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count()));
        }
        if (name == "__optional_get") {

            if (args.size() < 2 || isNull(args[0])) return VMValue();
            const std::string key = toString(args[1]);
            if (std::holds_alternative<VMValue::Object>(args[0].data)) {
                const auto& obj = std::get<VMValue::Object>(args[0].data);
                auto it = obj.find(key);
                if (it != obj.end()) return it->second;
                return VMValue();
            }
            if (std::holds_alternative<VMValue::Array>(args[0].data)) {
                const auto& arr = std::get<VMValue::Array>(args[0].data);
                try {
                    const int i = static_cast<int>(std::stod(key));
                    if (i >= 0 && i < static_cast<int>(arr.size())) return arr[i];
                } catch (...) {}
                return VMValue();
            }
            return VMValue();
        }
        if (name == "range_inclusive") {
            double s = args.size() > 0 ? toNumber(args[0]) : 0.0;
            double e = args.size() > 1 ? toNumber(args[1]) : 0.0;
            VMValue::Array arr;
            if (s <= e) {
                for (double i = s; i <= e; i += 1.0) arr.push_back(VMValue(i));
            } else {
                for (double i = s; i >= e; i -= 1.0) arr.push_back(VMValue(i));
            }
            return VMValue(arr);
        }
        if (name == "vec2") {
            VMValue::Object v;
            v["x"] = VMValue(args.size() > 0 ? toNumber(args[0]) : 0.0);
            v["y"] = VMValue(args.size() > 1 ? toNumber(args[1]) : 0.0);
            v["__type__"] = VMValue(std::string("vec2"));
            return VMValue(v);
        }
        if (name == "vec3") {
            VMValue::Object v;
            v["x"] = VMValue(args.size() > 0 ? toNumber(args[0]) : 0.0);
            v["y"] = VMValue(args.size() > 1 ? toNumber(args[1]) : 0.0);
            v["z"] = VMValue(args.size() > 2 ? toNumber(args[2]) : 0.0);
            v["__type__"] = VMValue(std::string("vec3"));
            return VMValue(v);
        }
        if (name == "vec_add" && args.size() >= 2 && std::holds_alternative<VMValue::Object>(args[0].data) && std::holds_alternative<VMValue::Object>(args[1].data)) {
            const auto& a = std::get<VMValue::Object>(args[0].data);
            const auto& b = std::get<VMValue::Object>(args[1].data);
            bool i3 = a.count("z") && b.count("z");
            VMValue::Object r;
            r["x"] = VMValue((a.count("x") ? toNumber(a.at("x")) : 0.0) + (b.count("x") ? toNumber(b.at("x")) : 0.0));
            r["y"] = VMValue((a.count("y") ? toNumber(a.at("y")) : 0.0) + (b.count("y") ? toNumber(b.at("y")) : 0.0));
            if (i3) r["z"] = VMValue(toNumber(a.at("z")) + toNumber(b.at("z")));
            return VMValue(r);
        }
        if (name == "vec_sub" && args.size() >= 2 && std::holds_alternative<VMValue::Object>(args[0].data) && std::holds_alternative<VMValue::Object>(args[1].data)) {
            const auto& a = std::get<VMValue::Object>(args[0].data);
            const auto& b = std::get<VMValue::Object>(args[1].data);
            bool i3 = a.count("z") && b.count("z");
            VMValue::Object r;
            r["x"] = VMValue((a.count("x") ? toNumber(a.at("x")) : 0.0) - (b.count("x") ? toNumber(b.at("x")) : 0.0));
            r["y"] = VMValue((a.count("y") ? toNumber(a.at("y")) : 0.0) - (b.count("y") ? toNumber(b.at("y")) : 0.0));
            if (i3) r["z"] = VMValue(toNumber(a.at("z")) - toNumber(b.at("z")));
            return VMValue(r);
        }
        if (name == "vec_mul" && args.size() >= 2 && std::holds_alternative<VMValue::Object>(args[0].data)) {
            const auto& a = std::get<VMValue::Object>(args[0].data);
            double s = toNumber(args[1]);
            VMValue::Object r;
            r["x"] = VMValue((a.count("x") ? toNumber(a.at("x")) : 0.0) * s);
            r["y"] = VMValue((a.count("y") ? toNumber(a.at("y")) : 0.0) * s);
            if (a.count("z")) r["z"] = VMValue(toNumber(a.at("z")) * s);
            return VMValue(r);
        }
        if (name == "vec_dot" && args.size() >= 2 && std::holds_alternative<VMValue::Object>(args[0].data) && std::holds_alternative<VMValue::Object>(args[1].data)) {
            const auto& a = std::get<VMValue::Object>(args[0].data);
            const auto& b = std::get<VMValue::Object>(args[1].data);
            double d = (a.count("x") ? toNumber(a.at("x")) : 0.0) * (b.count("x") ? toNumber(b.at("x")) : 0.0) +
                       (a.count("y") ? toNumber(a.at("y")) : 0.0) * (b.count("y") ? toNumber(b.at("y")) : 0.0);
            if (a.count("z") && b.count("z")) d += toNumber(a.at("z")) * toNumber(b.at("z"));
            return VMValue(d);
        }
        if (name == "vec_len" && !args.empty() && std::holds_alternative<VMValue::Object>(args[0].data)) {
            const auto& a = std::get<VMValue::Object>(args[0].data);
            double ax = a.count("x") ? toNumber(a.at("x")) : 0.0;
            double ay = a.count("y") ? toNumber(a.at("y")) : 0.0;
            double d = ax * ax + ay * ay;
            if (a.count("z")) { double az = toNumber(a.at("z")); d += az * az; }
            return VMValue(std::sqrt(d));
        }
        if (name == "vec_normalize" && !args.empty() && std::holds_alternative<VMValue::Object>(args[0].data)) {
            const auto& a = std::get<VMValue::Object>(args[0].data);
            double ax = a.count("x") ? toNumber(a.at("x")) : 0.0;
            double ay = a.count("y") ? toNumber(a.at("y")) : 0.0;
            double d = ax * ax + ay * ay;
            if (a.count("z")) { double az = toNumber(a.at("z")); d += az * az; }
            double len = std::max(std::sqrt(d), 1e-10);
            VMValue::Object r;
            r["x"] = VMValue(ax / len);
            r["y"] = VMValue(ay / len);
            if (a.count("z")) r["z"] = VMValue(toNumber(a.at("z")) / len);
            return VMValue(r);
        }
        if (name == "vec_dist" && args.size() >= 2 && std::holds_alternative<VMValue::Object>(args[0].data) && std::holds_alternative<VMValue::Object>(args[1].data)) {
            const auto& a = std::get<VMValue::Object>(args[0].data);
            const auto& b = std::get<VMValue::Object>(args[1].data);
            double dx = (a.count("x") ? toNumber(a.at("x")) : 0.0) - (b.count("x") ? toNumber(b.at("x")) : 0.0);
            double dy = (a.count("y") ? toNumber(a.at("y")) : 0.0) - (b.count("y") ? toNumber(b.at("y")) : 0.0);
            double dz = (a.count("z") && b.count("z")) ? (toNumber(a.at("z")) - toNumber(b.at("z"))) : 0.0;
            return VMValue(std::sqrt(dx * dx + dy * dy + dz * dz));
        }
        if (name == "vec_lerp" && args.size() >= 3 && std::holds_alternative<VMValue::Object>(args[0].data) && std::holds_alternative<VMValue::Object>(args[1].data)) {
            const auto& a = std::get<VMValue::Object>(args[0].data);
            const auto& b = std::get<VMValue::Object>(args[1].data);
            double t = toNumber(args[2]);
            double ax = a.count("x") ? toNumber(a.at("x")) : 0.0, bx = b.count("x") ? toNumber(b.at("x")) : 0.0;
            double ay = a.count("y") ? toNumber(a.at("y")) : 0.0, by = b.count("y") ? toNumber(b.at("y")) : 0.0;
            VMValue::Object r;
            r["x"] = VMValue(ax + (bx - ax) * t);
            r["y"] = VMValue(ay + (by - ay) * t);
            if (a.count("z") && b.count("z")) {
                double az = toNumber(a.at("z")), bz = toNumber(b.at("z"));
                r["z"] = VMValue(az + (bz - az) * t);
            }
            return VMValue(r);
        }
        if (name == "vec_cross" && args.size() >= 2 && std::holds_alternative<VMValue::Object>(args[0].data) && std::holds_alternative<VMValue::Object>(args[1].data)) {
            const auto& a = std::get<VMValue::Object>(args[0].data);
            const auto& b = std::get<VMValue::Object>(args[1].data);
            double ax = a.count("x") ? toNumber(a.at("x")) : 0.0, ay = a.count("y") ? toNumber(a.at("y")) : 0.0, az = a.count("z") ? toNumber(a.at("z")) : 0.0;
            double bx = b.count("x") ? toNumber(b.at("x")) : 0.0, by = b.count("y") ? toNumber(b.at("y")) : 0.0, bz = b.count("z") ? toNumber(b.at("z")) : 0.0;
            VMValue::Object r;
            r["x"] = VMValue(ay * bz - az * by);
            r["y"] = VMValue(az * bx - ax * bz);
            r["z"] = VMValue(ax * by - ay * bx);
            return VMValue(r);
        }
        if (name == "crypto.sha256" || name == "hash.sha256") {
            if (args.empty()) return VMValue(std::string(""));
            return VMValue(RayQuiroHash::sha256Hex(toString(args[0])));
        }
        if (name == "crypto.md5") {
            if (args.empty()) return VMValue(std::string(""));
            std::string s = toString(args[0]);
            std::vector<uint8_t> msg(s.begin(), s.end());
            uint64_t origLen = msg.size() * 8;
            msg.push_back(0x80);
            while ((msg.size() % 64) != 56) msg.push_back(0);
            for (int i=0;i<8;++i) msg.push_back((origLen>>(i*8))&0xFF);
            uint32_t a0=0x67452301,b0=0xefcdab89,c0=0x98badcfe,d0=0x10325476;
            static const uint32_t S[]={7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20,4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21};
            static const uint32_t T[]={0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391};
            auto lrot=[](uint32_t x,uint32_t n){return (x<<n)|(x>>(32-n));};
            for (size_t c=0;c<msg.size();c+=64){
                uint32_t M[16]; for(int i=0;i<16;++i) M[i]=msg[c+i*4]|(msg[c+i*4+1]<<8)|(msg[c+i*4+2]<<16)|(msg[c+i*4+3]<<24);
                uint32_t A=a0,B=b0,C=c0,D=d0;
                for(int i=0;i<64;++i){uint32_t F2,g;if(i<16){F2=(B&C)|(~B&D);g=i;}else if(i<32){F2=(D&B)|(~D&C);g=(5*i+1)%16;}else if(i<48){F2=B^C^D;g=(3*i+5)%16;}else{F2=C^(B|~D);g=(7*i)%16;}F2=F2+A+T[i]+M[g];A=D;D=C;C=B;B=B+lrot(F2,S[i]);}
                a0+=A;b0+=B;c0+=C;d0+=D;
            }
            std::ostringstream oss; oss<<std::hex<<std::setfill('0');
            auto le=[&](uint32_t v){for(int i=0;i<4;++i) oss<<std::setw(2)<<((v>>(i*8))&0xFF);};
            le(a0);le(b0);le(c0);le(d0);
            return VMValue(oss.str());
        }
        if (name == "crypto.base64_encode") {
            if (args.empty()) return VMValue(std::string(""));
            const std::string input = toString(args[0]);
            static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            std::string out; int val=0, bits=-6;
            for (unsigned char c : input) { val=(val<<8)+c; bits+=8; while(bits>=0){out.push_back(tbl[(val>>bits)&0x3F]);bits-=6;} }
            if (bits>-6) out.push_back(tbl[((val<<8)>>(bits+8))&0x3F]);
            while (out.size()%4) out.push_back('=');
            return VMValue(out);
        }
        if (name == "crypto.base64_decode") {
            if (args.empty()) return VMValue(std::string(""));
            const std::string input = toString(args[0]);
            static const int lut[256]={-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-2,-1,-1,-1,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,-1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1};
            std::string out; int val=0,bits=-8;
            for (unsigned char c : input) { int d=lut[c]; if(d==-1) break; if(d==-2) continue; val=(val<<6)+d; bits+=6; if(bits>=0){out.push_back((char)((val>>bits)&0xFF));bits-=8;} }
            return VMValue(out);
        }
        if (name == "crypto.uuid") {
            uint8_t bytes[16] = {};
            fillCsprngBytes(bytes, sizeof(bytes));
            bytes[6] = static_cast<uint8_t>((bytes[6] & 0x0F) | 0x40);
            bytes[8] = static_cast<uint8_t>((bytes[8] & 0x3F) | 0x80);
            std::ostringstream oss;
            oss << std::hex << std::setfill('0');
            for (size_t i = 0; i < 16; ++i) {
                if (i == 4 || i == 6 || i == 8 || i == 10) oss << "-";
                oss << std::setw(2) << static_cast<int>(bytes[i]);
            }
            return VMValue(oss.str());
        }
        if (name == "crypto.random_bytes") {
            int n = args.empty() ? 16 : static_cast<int>(toNumber(args[0]));
            if (n < 1) throw std::runtime_error("crypto.random_bytes length must be >= 1");
            if (n > 1048576) throw std::runtime_error("crypto.random_bytes length exceeds 1 MiB limit");
            std::vector<uint8_t> raw(static_cast<size_t>(n));
            fillCsprngBytes(raw.data(), raw.size());
            std::string rawStr(reinterpret_cast<const char*>(raw.data()), raw.size());
            return VMValue(RayQuiroHash::hexEncode(rawStr));
        }
        if (name == "crypto.hex_encode") {
            if (args.empty()) return VMValue(std::string(""));
            return VMValue(RayQuiroHash::hexEncode(toString(args[0])));
        }
        if (name == "crypto.hex_decode") {
            if (args.empty()) return VMValue(std::string(""));
            return VMValue(RayQuiroHash::hexDecode(toString(args[0])));
        }
        if (name == "crypto.constant_time_eq") {
            if (args.size() < 2) return VMValue(false);
            return VMValue(RayQuiroHash::constantTimeEqual(toString(args[0]), toString(args[1])));
        }
        if (name == "crypto.hmac_sha256") {
            if (args.size() < 2) return VMValue(std::string(""));
            std::string msg2 = toString(args[0]);
            std::string key2 = toString(args[1]);
            if (key2.size() > 64) {
                key2 = RayQuiroHash::hexDecode(RayQuiroHash::sha256Hex(key2));
            }
            while (key2.size() < 64) key2.push_back('\0');
            std::string opad(64, '\x5c'), ipad(64, '\x36');
            for (size_t i = 0; i < 64; ++i) {
                opad[i] ^= key2[i];
                ipad[i] ^= key2[i];
            }
            std::string innerBytes = RayQuiroHash::hexDecode(RayQuiroHash::sha256Hex(ipad + msg2));
            return VMValue(RayQuiroHash::sha256Hex(opad + innerBytes));
        }
        if (name == "regex.test") {
            if (args.size() < 2) return VMValue(false);
            try {
                std::regex re(toString(args[0]));
                return VMValue(std::regex_search(toString(args[1]), re));
            } catch (...) { return VMValue(false); }
        }
        if (name == "regex.match") {
            if (args.size() < 2) return VMValue();
            try {
                std::regex re(toString(args[0]));
                std::string target = toString(args[1]);
                std::smatch m;
                if (std::regex_search(target, m, re)) {
                    VMValue::Array items;
                    for (size_t i = 0; i < m.size(); ++i) items.push_back(VMValue(m[i].str()));
                    return VMValue(items);
                }
                return VMValue();
            } catch (...) { return VMValue(); }
        }
        if (name == "regex.replace") {
            if (args.size() < 3) return args.size() > 1 ? args[1] : VMValue(std::string(""));
            try {
                std::regex re(toString(args[0]));
                return VMValue(std::regex_replace(toString(args[1]), re, toString(args[2])));
            } catch (...) { return args.size() > 1 ? args[1] : VMValue(std::string("")); }
        }
        if (name == "regex.split") {
            if (args.size() < 2) return VMValue(VMValue::Array{});
            try {
                std::regex re(toString(args[0]));
                std::string target = toString(args[1]);
                std::sregex_token_iterator it(target.begin(), target.end(), re, -1);
                std::sregex_token_iterator end;
                VMValue::Array items;
                for (; it != end; ++it) items.push_back(VMValue(it->str()));
                return VMValue(items);
            } catch (...) {
                VMValue::Array items{args[1]};
                return VMValue(items);
            }
        }

        if (name == "datetime.now") {
            auto now = std::chrono::system_clock::now();
            auto t = std::chrono::system_clock::to_time_t(now);
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
            std::tm tm_buf{};
#ifdef _WIN32
            localtime_s(&tm_buf, &t);
#else
            localtime_r(&t, &tm_buf);
#endif
            VMValue::Object obj;
            obj["year"]      = VMValue(static_cast<double>(tm_buf.tm_year + 1900));
            obj["month"]     = VMValue(static_cast<double>(tm_buf.tm_mon + 1));
            obj["day"]       = VMValue(static_cast<double>(tm_buf.tm_mday));
            obj["hour"]      = VMValue(static_cast<double>(tm_buf.tm_hour));
            obj["minute"]    = VMValue(static_cast<double>(tm_buf.tm_min));
            obj["second"]    = VMValue(static_cast<double>(tm_buf.tm_sec));
            obj["ms"]        = VMValue(static_cast<double>(ms.count()));
            obj["timestamp"] = VMValue(static_cast<double>(t));
            return VMValue(obj);
        }
        if (name == "datetime.timestamp") {
            return VMValue(static_cast<double>(std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count()));
        }
        if (name == "datetime.format") {
            if (args.size() < 2) return VMValue(std::string(""));
            time_t t = static_cast<time_t>(toNumber(args[0]));
            std::string fmt = toString(args[1]);
            std::tm tm_buf{};
#ifdef _WIN32
            localtime_s(&tm_buf, &t);
#else
            localtime_r(&t, &tm_buf);
#endif
            char buf[256];
            std::strftime(buf, sizeof(buf), fmt.c_str(), &tm_buf);
            return VMValue(std::string(buf));
        }
        if (name == "path.join") {
            if (args.empty()) return VMValue(std::string(""));
            std::filesystem::path p(toString(args[0]));
            for (size_t i = 1; i < args.size(); ++i) p /= toString(args[i]);
            return VMValue(p.string());
        }
        if (name == "path.basename") {
            if (args.empty()) return VMValue(std::string(""));
            return VMValue(std::filesystem::path(toString(args[0])).filename().string());
        }
        if (name == "path.dirname") {
            if (args.empty()) return VMValue(std::string(""));
            return VMValue(std::filesystem::path(toString(args[0])).parent_path().string());
        }
        if (name == "path.ext") {
            if (args.empty()) return VMValue(std::string(""));
            return VMValue(std::filesystem::path(toString(args[0])).extension().string());
        }
        if (name == "path.exists") {
            if (args.empty()) return VMValue(false);
            return VMValue(std::filesystem::exists(toString(args[0])));
        }
        if (name == "path.abs") {
            if (args.empty()) return VMValue(std::string(""));
            std::error_code ec;
            auto p = std::filesystem::absolute(toString(args[0]), ec);
            return VMValue(ec ? toString(args[0]) : p.string());
        }
        if (name == "path.stem") {
            if (args.empty()) return VMValue(std::string(""));
            return VMValue(std::filesystem::path(toString(args[0])).stem().string());
        }
        if (name == "json.stringify") {
            if (args.empty()) return VMValue("null");
            return VMValue(jsonStringifyValue(args[0]));
        }
        if (name == "json.parse") {
            if (args.empty()) return VMValue();
            const std::string text = toString(args[0]);
            std::size_t pos = 0;
            VMValue result = jsonParseValue(text, pos);
            jsonSkipWs(text, pos);
            if (pos != text.size()) {
                throw std::runtime_error("Unexpected trailing characters in JSON.");
            }
            return result;
        }
        if (name == "assert") {
            if (args.empty() || !isTruthy(args[0])) {
                std::string msg = args.size() > 1 ? toString(args[1]) : "Assertion failed";
                throw std::runtime_error(msg);
            }
            return VMValue(true);
        }
        if (name == "assert_eq") {
            if (args.size() < 2) throw std::runtime_error("assert_eq requires at least 2 arguments");
            if (toString(args[0]) != toString(args[1])) {
                std::string msg = args.size() > 2 ? toString(args[2]) : ("Assertion failed: expected " + toString(args[1]) + ", got " + toString(args[0]));
                throw std::runtime_error(msg);
            }
            return VMValue(true);
        }
        if (name == "assert_ne") {
            if (args.size() < 2) throw std::runtime_error("assert_ne requires at least 2 arguments");
            if (toString(args[0]) == toString(args[1])) {
                std::string msg = args.size() > 2 ? toString(args[2]) : ("Assertion failed: values are equal: " + toString(args[0]));
                throw std::runtime_error(msg);
            }
            return VMValue(true);
        }
        if (name == "assert_true") {
            if (args.empty() || !isTruthy(args[0])) {
                std::string msg = args.size() > 1 ? toString(args[1]) : "Assertion failed: expected true";
                throw std::runtime_error(msg);
            }
            return VMValue(true);
        }
        if (name == "assert_false") {
            if (args.empty() || isTruthy(args[0])) {
                std::string msg = args.size() > 1 ? toString(args[1]) : "Assertion failed: expected false";
                throw std::runtime_error(msg);
            }
            return VMValue(true);
        }
        if (name == "assert_null") {
            if (args.empty() || !std::holds_alternative<std::monostate>(args[0].data)) {
                std::string msg = args.size() > 1 ? toString(args[1]) : "Assertion failed: expected null";
                throw std::runtime_error(msg);
            }
            return VMValue(true);
        }
        if (name == "audio.init" || name == "engine.init_audio") {
#if RAYQUIRO_HAS_RAYLIB
            InitAudioDevice();
#endif
            return VMValue();
        }
        if (name == "random" || name == "random.int") {
            static std::mt19937 engine(static_cast<unsigned int>(
                std::chrono::high_resolution_clock::now().time_since_epoch().count()));
            if (name == "random.int") {
                int min = 0;
                int max = 100;
                if (args.size() == 1) max = static_cast<int>(toNumber(args[0]));
                else if (args.size() >= 2) {
                    min = static_cast<int>(toNumber(args[0]));
                    max = static_cast<int>(toNumber(args[1]));
                }
                if (max < min) std::swap(max, min);
                std::uniform_int_distribution<int> distribution(min, max);
                return VMValue(static_cast<double>(distribution(engine)));
            }
            double min = 0.0;
            double max = 1.0;
            if (args.size() == 1) max = toNumber(args[0]);
            else if (args.size() >= 2) {
                min = toNumber(args[0]);
                max = toNumber(args[1]);
            }
            if (max < min) std::swap(max, min);
            std::uniform_real_distribution<double> distribution(min, max);
            return VMValue(distribution(engine));
        }

        if (name == "atan2") return VMValue(std::atan2(toNumber(args[0]), toNumber(args[1])));
        if (name == "hypot") return VMValue(std::hypot(toNumber(args[0]), toNumber(args[1])));
        if (name == "atan")  return VMValue(std::atan(toNumber(args[0])));
        if (name == "asin")  return VMValue(std::asin(toNumber(args[0])));
        if (name == "acos")  return VMValue(std::acos(toNumber(args[0])));
        if (name == "exp")   return VMValue(std::exp(toNumber(args[0])));
        if (name == "log2")  return VMValue(std::log2(toNumber(args[0])));
        if (name == "log10") return VMValue(std::log10(toNumber(args[0])));

        if (name == "startswith") {
            if (args.size() >= 2) {
                auto s = toString(args[0]); auto p = toString(args[1]);
                return VMValue(s.size() >= p.size() && s.substr(0, p.size()) == p);
            }
            return VMValue(false);
        }
        if (name == "endswith") {
            if (args.size() >= 2) {
                auto s = toString(args[0]); auto p = toString(args[1]);
                return VMValue(s.size() >= p.size() && s.substr(s.size() - p.size()) == p);
            }
            return VMValue(false);
        }
        if (name == "indexof") {
            if (args.size() >= 2) {
                auto s = toString(args[0]); auto n = toString(args[1]);
                auto pos = s.find(n);
                return VMValue(pos == std::string::npos ? -1.0 : static_cast<double>(pos));
            }
            return VMValue(-1.0);
        }
        if (name == "repeat") {
            if (args.size() >= 2) {
                auto s = toString(args[0]); int n = static_cast<int>(toNumber(args[1]));
                std::string r; for (int i = 0; i < n; ++i) r += s; return VMValue(r);
            }
            return VMValue(std::string(""));
        }
        if (name == "char_code") {
            if (!args.empty()) {
                auto s = toString(args[0]);
                return VMValue(s.empty() ? 0.0 : static_cast<double>(static_cast<unsigned char>(s[0])));
            }
            return VMValue(0.0);
        }
        if (name == "char_from" || name == "char") {
            if (!args.empty())
                return VMValue(std::string(1, static_cast<char>(static_cast<int>(toNumber(args[0])))));
            return VMValue(std::string(""));
        }

        if (name == "length") return callDefaultBuiltin("len", args);
        if (name == "to_string") return callDefaultBuiltin("str", args);

        if (name == "fs.exists") {
            if (args.empty()) return VMValue(false);
            std::error_code ec;
            return VMValue(std::filesystem::exists(std::filesystem::path(toString(args[0])), ec));
        }
        if (name == "fs.is_dir") {
            if (args.empty()) return VMValue(false);
            std::error_code ec;
            return VMValue(std::filesystem::is_directory(std::filesystem::path(toString(args[0])), ec));
        }
        if (name == "fs.is_file") {
            if (args.empty()) return VMValue(false);
            std::error_code ec;
            return VMValue(std::filesystem::is_regular_file(std::filesystem::path(toString(args[0])), ec));
        }
        if (name == "fs.walk") {
            std::filesystem::path root = args.empty() ? std::filesystem::current_path() : std::filesystem::path(toString(args[0]));
            VMValue::Array out;
            std::error_code ec;
            if (!std::filesystem::exists(root, ec)) return VMValue(out);
            for (std::filesystem::recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, ec), end;
                 !ec && it != end; it.increment(ec)) {
                out.push_back(VMValue(it->path().generic_string()));
            }
            return VMValue(out);
        }
        if (name == "fs.glob") {
            if (args.empty()) return VMValue(VMValue::Array{});
            std::string pattern = toString(args[0]);
            std::filesystem::path root = args.size() > 1 ? std::filesystem::path(toString(args[1])) : std::filesystem::current_path();
            VMValue::Array out;
            std::error_code ec;
            if (!std::filesystem::exists(root, ec)) return VMValue(out);
            for (std::filesystem::recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, ec), end;
                 !ec && it != end; it.increment(ec)) {
                std::error_code relEc;
                std::string rel = std::filesystem::relative(it->path(), root, relEc).generic_string();
                std::string base = it->path().filename().string();
                if (vmGlobMatch(pattern, base) || (!relEc && vmGlobMatch(pattern, rel))) {
                    out.push_back(VMValue(it->path().generic_string()));
                }
            }
            return VMValue(out);
        }
        if (name == "fs.temp_file") {
            std::string prefix = args.empty() ? "rqio_" : toString(args[0]);
            std::string suffix = args.size() > 1 ? toString(args[1]) : ".tmp";
            uint8_t rnd[8] = {};
            fillCsprngBytes(rnd, sizeof(rnd));
            std::string hex = RayQuiroHash::hexEncode(std::string(reinterpret_cast<const char*>(rnd), sizeof(rnd)));
            std::filesystem::path p = std::filesystem::temp_directory_path() / (prefix + hex + suffix);
            std::ofstream f(p, std::ios::binary | std::ios::app);
            if (!f) throw std::runtime_error("fs.temp_file failed to create: " + p.string());
            return VMValue(p.string());
        }
        if (name == "fs.chmod") {
            if (args.size() < 2) return VMValue(false);
            std::filesystem::path p(toString(args[0]));
            unsigned int mode = static_cast<unsigned int>(toNumber(args[1]));
            std::error_code ec;
            std::filesystem::permissions(p, static_cast<std::filesystem::perms>(mode), std::filesystem::perm_options::replace, ec);
            return VMValue(!ec);
        }
        if (name == "url.encode") {
            if (args.empty()) return VMValue(std::string(""));
            return VMValue(vmUrlEncode(toString(args[0])));
        }
        if (name == "url.decode") {
            if (args.empty()) return VMValue(std::string(""));
            return VMValue(vmUrlDecode(toString(args[0])));
        }
        if (name == "url.parse") {
            if (args.empty()) return VMValue(VMValue::Object{});
            return VMValue(vmUrlParse(toString(args[0])));
        }
        if (name == "fs.mkdir") {
            if (args.empty()) return VMValue(false);
            std::error_code ec;
            return VMValue(std::filesystem::create_directories(std::filesystem::path(toString(args[0])), ec));
        }
        if (name == "fs.remove") {
            if (args.empty()) return VMValue(0.0);
            std::error_code ec;
            auto removed = std::filesystem::remove_all(std::filesystem::path(toString(args[0])), ec);
            return VMValue(static_cast<double>(removed));
        }
        if (name == "fs.copy") {
            if (args.size() < 2) return VMValue(false);
            try {
                std::filesystem::path src = std::filesystem::path(toString(args[0]));
                std::filesystem::path dst = std::filesystem::path(toString(args[1]));
                auto parent = dst.parent_path();
                if (!parent.empty()) std::filesystem::create_directories(parent);
                std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing);
                return VMValue(true);
            } catch (...) {
                return VMValue(false);
            }
        }
        if (name == "fs.copy_tree") {
            if (args.size() < 2) return VMValue(false);
            try {
                std::filesystem::path src = std::filesystem::path(toString(args[0]));
                std::filesystem::path dst = std::filesystem::path(toString(args[1]));
                std::filesystem::copy(src, dst, std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);
                return VMValue(true);
            } catch (...) {
                return VMValue(false);
            }
        }
        if (name == "fs.read") {
            if (args.empty()) return VMValue("");
            try {
                std::ifstream input(std::filesystem::path(toString(args[0])), std::ios::binary);
                if (!input) return VMValue("");
                std::ostringstream buf;
                buf << input.rdbuf();
                return VMValue(buf.str());
            } catch (...) {
                return VMValue("");
            }
        }
        if (name == "fs.read_bytes") {
            if (args.empty()) return VMValue();
            try {
                std::ifstream input(std::filesystem::path(toString(args[0])), std::ios::binary);
                if (!input) return VMValue();
                auto buf = std::make_shared<VMRawBuffer>();
                buf->bytes.assign((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
                int64_t bid = ++vmBufferCounter_;
                {
                    std::lock_guard<std::mutex> lock(vmBufferRegistryMutex_);
                    vmBufferRegistry_[bid] = buf;
                }
                VMValue::Object bobj;
                bobj["__type__"] = VMValue(std::string("Buffer"));
                bobj["__buf_id__"] = VMValue(static_cast<double>(bid));
                bobj["length"] = VMValue(static_cast<double>(buf->bytes.size()));
                return VMValue(bobj);
            } catch (...) {
                return VMValue();
            }
        }
        if (name == "fs.write_bytes") {
            if (args.size() < 2 || !std::holds_alternative<VMValue::Object>(args[1].data)) return VMValue(false);
            try {
                const auto& obj = std::get<VMValue::Object>(args[1].data);
                auto it = obj.find("__buf_id__");
                if (it == obj.end()) return VMValue(false);
                std::shared_ptr<VMRawBuffer> buf;
                {
                    std::lock_guard<std::mutex> lock(vmBufferRegistryMutex_);
                    auto bi = vmBufferRegistry_.find(static_cast<int64_t>(toNumber(it->second)));
                    if (bi != vmBufferRegistry_.end()) buf = bi->second;
                }
                if (!buf) return VMValue(false);
                std::filesystem::path target = std::filesystem::path(toString(args[0]));
                if (!target.parent_path().empty()) std::filesystem::create_directories(target.parent_path());
                std::ofstream out(target, std::ios::binary);
                if (!out) return VMValue(false);
                out.write(reinterpret_cast<const char*>(buf->bytes.data()), static_cast<std::streamsize>(buf->bytes.size()));
                return VMValue(true);
            } catch (...) {
                return VMValue(false);
            }
        }
        if (name == "fs.append") {
            if (args.size() < 2) return VMValue(false);
            try {
                std::filesystem::path target = std::filesystem::path(toString(args[0]));
                if (!target.parent_path().empty()) std::filesystem::create_directories(target.parent_path());
                std::ofstream out(target, std::ios::binary | std::ios::app);
                if (!out) return VMValue(false);
                out << toString(args[1]);
                return VMValue(true);
            } catch (...) {
                return VMValue(false);
            }
        }
        if (name == "fs.rename" || name == "fs.move") {
            if (args.size() < 2) return VMValue(false);
            std::error_code ec;
            std::filesystem::rename(std::filesystem::path(toString(args[0])), std::filesystem::path(toString(args[1])), ec);
            return VMValue(!ec);
        }
        if (name == "fs.stat") {
            VMValue::Object st;
            if (args.empty()) {
                st["exists"] = VMValue(false);
                st["size"] = VMValue(0.0);
                st["is_file"] = VMValue(false);
                st["is_dir"] = VMValue(false);
                return VMValue(st);
            }
            std::error_code ec;
            std::filesystem::path p(toString(args[0]));
            bool ex = std::filesystem::exists(p, ec);
            bool isF = ex && std::filesystem::is_regular_file(p, ec);
            bool isD = ex && std::filesystem::is_directory(p, ec);
            double sz = isF ? static_cast<double>(std::filesystem::file_size(p, ec)) : 0.0;
            st["exists"] = VMValue(ex);
            st["size"] = VMValue(sz);
            st["is_file"] = VMValue(isF);
            st["is_dir"] = VMValue(isD);
            return VMValue(st);
        }
        if (name == "fs.write") {
            if (args.size() < 2) return VMValue(false);
            try {
                std::filesystem::path target = std::filesystem::path(toString(args[0]));
                auto parent = target.parent_path();
                if (!parent.empty()) std::filesystem::create_directories(parent);
                std::ofstream output(target, std::ios::binary | std::ios::trunc);
                if (!output) return VMValue(false);
                output << toString(args[1]);
                return VMValue(true);
            } catch (...) {
                return VMValue(false);
            }
        }
        if (name == "fs.readdir" || name == "fs.read_dir") {
            if (args.empty()) return VMValue(VMValue::Array{});
            std::string p = toString(args[0]);
            std::error_code ec;
            VMValue::Array arr;
            if (std::filesystem::exists(p, ec) && std::filesystem::is_directory(p, ec)) {
                for (const auto& entry : std::filesystem::directory_iterator(p, ec)) {
                    arr.push_back(VMValue(entry.path().filename().string()));
                }
            }
            return VMValue(arr);
        }

        if (name == "time.sleep" || name == "sleep") {
            int duration = args.empty() ? 0 : static_cast<int>(toNumber(args[0]));
            std::this_thread::sleep_for(std::chrono::milliseconds(duration));
            return VMValue();
        }
        if (name == "time.now_ms" || name == "clock.ms") {
            auto now = std::chrono::steady_clock::now().time_since_epoch();
            return VMValue(static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count()));
        }
        if (name == "time.unix_ms") {
            auto now = std::chrono::system_clock::now().time_since_epoch();
            return VMValue(static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count()));
        }

        if (name == "os.name") {
#ifdef _WIN32
            return VMValue("windows");
#elif defined(__APPLE__)
            return VMValue("macos");
#elif defined(__linux__)
            return VMValue("linux");
#else
            return VMValue("unknown");
#endif
        }
        if (name == "os.arch") {
#if defined(_M_X64) || defined(__x86_64__)
            return VMValue("x86_64");
#elif defined(_M_IX86) || defined(__i386__)
            return VMValue("x86");
#elif defined(_M_ARM64) || defined(__aarch64__)
            return VMValue("arm64");
#elif defined(_M_ARM) || defined(__arm__)
            return VMValue("arm");
#else
            return VMValue("unknown");
#endif
        }
        if (name == "os.cwd") {
            return VMValue(std::filesystem::current_path().string());
        }
        if (name == "os.chdir") {
            if (args.empty()) return VMValue(false);
            std::error_code ec;
            std::filesystem::current_path(std::filesystem::path(toString(args[0])), ec);
            return VMValue(!ec);
        }
        if (name == "os.home") {
#ifdef _WIN32
            const char* home = std::getenv("USERPROFILE");
            return VMValue(home ? std::string(home) : std::string());
#else
            const char* home = std::getenv("HOME");
            return VMValue(home ? std::string(home) : std::string());
#endif
        }
        if (name == "os.temp") {
            return VMValue(std::filesystem::temp_directory_path().string());
        }
        if (name == "os.sep") {
            return VMValue(std::string(1, std::filesystem::path::preferred_separator));
        }
        if (name == "os.exists") {
            if (args.empty()) return VMValue(false);
            std::error_code ec;
            return VMValue(std::filesystem::exists(std::filesystem::path(toString(args[0])), ec));
        }
        if (name == "os.is_dir") {
            if (args.empty()) return VMValue(false);
            std::error_code ec;
            auto p = std::filesystem::path(toString(args[0]));
            return VMValue(std::filesystem::exists(p, ec) && std::filesystem::is_directory(p, ec));
        }
        if (name == "os.is_file") {
            if (args.empty()) return VMValue(false);
            std::error_code ec;
            auto p = std::filesystem::path(toString(args[0]));
            return VMValue(std::filesystem::exists(p, ec) && std::filesystem::is_regular_file(p, ec));
        }

        if (name == "env.get") {
            if (args.empty()) return VMValue("");
            const char* val = std::getenv(toString(args[0]).c_str());
            return VMValue(val ? std::string(val) : std::string(""));
        }
        if (name == "env.has") {
            if (args.empty()) return VMValue(false);
            return VMValue(std::getenv(toString(args[0]).c_str()) != nullptr);
        }
        if (name == "env.set") {
            if (args.size() < 2) return VMValue(false);
#ifdef _WIN32
            return VMValue(_putenv_s(toString(args[0]).c_str(), toString(args[1]).c_str()) == 0);
#else
            return VMValue(setenv(toString(args[0]).c_str(), toString(args[1]).c_str(), 1) == 0);
#endif
        }
        if (name == "env.all") {
            VMValue::Object all;
#ifdef _WIN32
            for (char** env = _environ; env && *env != nullptr; ++env) {
                std::string entry = *env;
                size_t eq = entry.find('=');
                if (eq != std::string::npos) {
                    all[entry.substr(0, eq)] = VMValue(entry.substr(eq + 1));
                }
            }
#else
            extern char** environ;
            for (char** env = environ; env && *env != nullptr; ++env) {
                std::string entry = *env;
                size_t eq = entry.find('=');
                if (eq != std::string::npos) {
                    all[entry.substr(0, eq)] = VMValue(entry.substr(eq + 1));
                }
            }
#endif
            return VMValue(all);
        }
        if (name == "env.path_add") {
            if (args.empty()) return VMValue(false);
            std::string cand = std::filesystem::path(toString(args[0])).lexically_normal().string();
            const char* cur = std::getenv("PATH");
            std::string pathStr = cur ? cur : "";
            if (pathStr.find(cand) == std::string::npos) {
                pathStr = pathStr.empty() ? cand : pathStr + ";" + cand;
#ifdef _WIN32
                _putenv_s("PATH", pathStr.c_str());
#else
                setenv("PATH", pathStr.c_str(), 1);
#endif
            }
            return VMValue(true);
        }

        if (name == "process.run") {
            if (args.empty()) return VMValue(0.0);
            return VMValue(static_cast<double>(std::system(toString(args[0]).c_str())));
        }
        if (name == "process.cwd") {
            return VMValue(std::filesystem::current_path().string());
        }
        if (name == "process.pid") {
#ifdef _WIN32
            return VMValue(static_cast<double>(GetCurrentProcessId()));
#else
            return VMValue(static_cast<double>(getpid()));
#endif
        }
        if (name == "process.args") {
            VMValue::Array arr;
            for (const auto& a : vmProcessArgs()) arr.push_back(VMValue(a));
            return VMValue(arr);
        }
        if (name == "process.exit") {
            int code = args.empty() ? 0 : static_cast<int>(toNumber(args[0]));
            std::exit(code);
        }
        if (name == "process.exe_dir") {
            return VMValue(vmExeDir().string());
        }
        if (name == "process.exec") {
            if (args.empty()) throw std::runtime_error("process.exec requires a command");
            std::string cmd = toString(args[0]);
            std::vector<std::string> argv;
            if (args.size() > 1 && std::holds_alternative<VMValue::Array>(args[1].data)) {
                for (const auto& item : std::get<VMValue::Array>(args[1].data)) {
                    argv.push_back(toString(item));
                }
            }
            return vmProcessExec(cmd, argv);
        }

        if (name == "random.float") {
            double minVal = 0.0;
            double maxVal = args.empty() ? 1.0 : toNumber(args[0]);
            if (args.size() >= 2) {
                minVal = toNumber(args[0]);
                maxVal = toNumber(args[1]);
            }
            if (maxVal < minVal) std::swap(minVal, maxVal);
            std::uniform_real_distribution<double> dist(minVal, maxVal);
            return VMValue(dist(vmRng()));
        }
        if (name == "random.choice") {
            if (args.empty() || !std::holds_alternative<VMValue::Array>(args[0].data)) return VMValue();
            const auto& arr = std::get<VMValue::Array>(args[0].data);
            if (arr.empty()) return VMValue();
            std::uniform_int_distribution<size_t> dist(0, arr.size() - 1);
            return arr[dist(vmRng())];
        }
        if (name == "random.shuffle") {
            if (args.empty() || !std::holds_alternative<VMValue::Array>(args[0].data)) return VMValue(VMValue::Array{});
            VMValue::Array arr = std::get<VMValue::Array>(args[0].data);
            std::shuffle(arr.begin(), arr.end(), vmRng());
            return VMValue(arr);
        }
        if (name == "random.range") {
            if (args.empty()) return VMValue(0.0);
            int start = 0;
            int stop = 0;
            int step = 1;
            if (args.size() == 1) {
                stop = static_cast<int>(toNumber(args[0]));
            } else {
                start = static_cast<int>(toNumber(args[0]));
                stop = static_cast<int>(toNumber(args[1]));
                if (args.size() > 2) step = static_cast<int>(toNumber(args[2]));
            }
            if (step <= 0) step = 1;
            if (start >= stop) return VMValue(static_cast<double>(start));
            int count = (stop - start + step - 1) / step;
            std::uniform_int_distribution<int> dist(0, count - 1);
            return VMValue(static_cast<double>(start + dist(vmRng()) * step));
        }
        if (name == "random.bool" || name == "random.boolean") {
            double prob = args.empty() ? 0.5 : toNumber(args[0]);
            std::bernoulli_distribution dist(std::clamp(prob, 0.0, 1.0));
            return VMValue(dist(vmRng()));
        }
        if (name == "random.seed") {
            unsigned int s = args.empty() ? 0 : static_cast<unsigned int>(toNumber(args[0]));
            vmRng().seed(s);
            return VMValue();
        }

        if (name == "net.tcp_listen") {
            if (args.empty()) throw std::runtime_error("net.tcp_listen requires a port");
            int port = static_cast<int>(toNumber(args[0]));
            std::string host = args.size() > 1 ? toString(args[1]) : "127.0.0.1";
            vmEnsureWsa();
            SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (sock == INVALID_SOCKET) return VMValue(0.0);
            int opt = 1;
            setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
            sockaddr_in address{};
            address.sin_family = AF_INET;
            if (host == "localhost") {
                address.sin_addr.s_addr = htonl(0x7F000001u);
            } else if (host == "0.0.0.0" || host.empty()) {
                address.sin_addr.s_addr = htonl(INADDR_ANY);
            } else if (inet_pton(AF_INET, host.c_str(), &address.sin_addr) != 1) {
                closesocket(sock);
                return VMValue(0.0);
            }
            address.sin_port = htons(static_cast<u_short>(port));
            if (bind(sock, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR ||
                listen(sock, 16) == SOCKET_ERROR) {
                closesocket(sock);
                return VMValue(0.0);
            }
            return VMValue(static_cast<double>(vmRegisterSocket(sock)));
        }
        if (name == "net.tcp_accept") {
            if (args.empty()) return VMValue(0.0);
            int handle = static_cast<int>(toNumber(args[0]));
            SOCKET serverSock = vmLookupSocket(handle);
            if (serverSock == INVALID_SOCKET) return VMValue(0.0);
            int timeoutMs = args.size() > 1 ? static_cast<int>(toNumber(args[1])) : 0;
            if (timeoutMs > 0) {
                fd_set readSet;
                FD_ZERO(&readSet);
                FD_SET(serverSock, &readSet);
                struct timeval tv{};
                tv.tv_sec = timeoutMs / 1000;
                tv.tv_usec = (timeoutMs % 1000) * 1000;
                int ready = select(static_cast<int>(serverSock) + 1, &readSet, nullptr, nullptr, &tv);
                if (ready <= 0) return VMValue(0.0);
            }
            sockaddr_in clientAddr{};
            socklen_t clientLen = sizeof(clientAddr);
            SOCKET clientSock = accept(serverSock, reinterpret_cast<sockaddr*>(&clientAddr), &clientLen);
            if (clientSock == INVALID_SOCKET) return VMValue(0.0);
            return VMValue(static_cast<double>(vmRegisterSocket(clientSock)));
        }
        if (name == "net.tcp_connect") {
            if (args.size() < 2) return VMValue(0.0);
            std::string host = toString(args[0]);
            int port = static_cast<int>(toNumber(args[1]));
            int timeoutMs = args.size() > 2 ? static_cast<int>(toNumber(args[2])) : 10000;
            SOCKET sock = vmConnectTcp(host, port, timeoutMs);
            if (sock == INVALID_SOCKET) return VMValue(0.0);
            return VMValue(static_cast<double>(vmRegisterSocket(sock)));
        }
        if (name == "net.tcp_send") {
            if (args.size() < 2) return VMValue(false);
            int handle = static_cast<int>(toNumber(args[0]));
            SOCKET sock = vmLookupSocket(handle);
            if (sock == INVALID_SOCKET) throw std::runtime_error("Invalid TCP socket handle: " + std::to_string(handle));
            std::string text = toString(args[1]);
            size_t totalSent = 0;
            while (totalSent < text.size()) {
                int sent = send(sock, text.data() + totalSent, static_cast<int>(text.size() - totalSent), 0);
                if (sent <= 0) return VMValue(false);
                totalSent += static_cast<size_t>(sent);
            }
            return VMValue(true);
        }
        if (name == "net.tcp_recv") {
            if (args.empty()) return VMValue("");
            int handle = static_cast<int>(toNumber(args[0]));
            SOCKET sock = vmLookupSocket(handle);
            if (sock == INVALID_SOCKET) throw std::runtime_error("Invalid TCP socket handle: " + std::to_string(handle));
            int maxBytes = args.size() > 1 ? std::max(1, static_cast<int>(toNumber(args[1]))) : 65536;
            std::string result(static_cast<size_t>(maxBytes), '\0');
            int received = recv(sock, result.data(), maxBytes, 0);
            if (received <= 0) return VMValue("");
            result.resize(static_cast<size_t>(received));
            return VMValue(result);
        }
        if (name == "net.tcp_close") {
            if (args.empty()) return VMValue(false);
            int handle = static_cast<int>(toNumber(args[0]));
            return VMValue(vmCloseSocket(handle));
        }

        if (name == "http.request") {
            if (args.size() < 2) throw std::runtime_error("http.request requires method and url");
            std::string method = toString(args[0]);
            std::string url = toString(args[1]);
            VMValue::Object headers;
            if (args.size() > 2 && std::holds_alternative<VMValue::Object>(args[2].data)) {
                headers = std::get<VMValue::Object>(args[2].data);
            }
            std::string body = args.size() > 3 ? toString(args[3]) : "";
            int timeoutMs = args.size() > 4 ? static_cast<int>(toNumber(args[4])) : 15000;
            return vmHttpRequest(method, url, headers, body, timeoutMs);
        }
        if (name == "http.get" || name == "http.delete") {
            if (args.empty()) throw std::runtime_error(name + " requires a url");
            std::string url = toString(args[0]);
            VMValue::Object headers;
            if (args.size() > 1 && std::holds_alternative<VMValue::Object>(args[1].data)) {
                headers = std::get<VMValue::Object>(args[1].data);
            }
            int timeoutMs = args.size() > 2 ? static_cast<int>(toNumber(args[2])) : 15000;
            return vmHttpRequest(name == "http.delete" ? "DELETE" : "GET", url, headers, "", timeoutMs);
        }
        if (name == "http.post" || name == "http.put" || name == "http.patch") {
            if (args.empty()) throw std::runtime_error(name + " requires a url");
            std::string method = name == "http.put" ? "PUT" : (name == "http.patch" ? "PATCH" : "POST");
            std::string url = toString(args[0]);
            std::string body = args.size() > 1 ? toString(args[1]) : "";
            VMValue::Object headers;
            if (args.size() > 2 && std::holds_alternative<VMValue::Object>(args[2].data)) {
                headers = std::get<VMValue::Object>(args[2].data);
            }
            int timeoutMs = args.size() > 3 ? static_cast<int>(toNumber(args[3])) : 15000;
            return vmHttpRequest(method, url, headers, body, timeoutMs);
        }

#ifndef RQIO_LITE
        if (name == "app.init") {
            const std::string title = args.size() > 0 ? toString(args[0]) : "RayQuiro";
            const int width = args.size() > 1 ? static_cast<int>(toNumber(args[1])) : 900;
            const int height = args.size() > 2 ? static_cast<int>(toNumber(args[2])) : 600;
            RayQuiroApp::instance().init(title, width, height);
            return VMValue();
        }
        if (name == "app.run") {
            RayQuiroApp::instance().run();
            return VMValue();
        }
        if (name == "app.button") {
            const std::string txt = args.size() > 0 ? toString(args[0]) : "Button";
            const int x = args.size() > 1 ? static_cast<int>(toNumber(args[1])) : -1;
            const int y = args.size() > 2 ? static_cast<int>(toNumber(args[2])) : -1;
            const int w = args.size() > 3 ? static_cast<int>(toNumber(args[3])) : -1;
            const int h = args.size() > 4 ? static_cast<int>(toNumber(args[4])) : -1;
            RayQuiroApp::instance().add_button(txt, x, y, w, h);
            return VMValue();
        }
        if (name == "app.text" || name == "app.label") {
            const std::string txt = args.size() > 0 ? toString(args[0]) : "";
            const int x = args.size() > 1 ? static_cast<int>(toNumber(args[1])) : -1;
            const int y = args.size() > 2 ? static_cast<int>(toNumber(args[2])) : -1;
            const int w = args.size() > 3 ? static_cast<int>(toNumber(args[3])) : -1;
            const int h = args.size() > 4 ? static_cast<int>(toNumber(args[4])) : -1;
            RayQuiroApp::instance().add_text(txt, x, y, w, h);
            return VMValue();
        }
        if (name == "app.input") {
            const std::string ph = args.size() > 0 ? toString(args[0]) : "";
            const int x = args.size() > 1 ? static_cast<int>(toNumber(args[1])) : -1;
            const int y = args.size() > 2 ? static_cast<int>(toNumber(args[2])) : -1;
            const int w = args.size() > 3 ? static_cast<int>(toNumber(args[3])) : -1;
            const int h = args.size() > 4 ? static_cast<int>(toNumber(args[4])) : -1;
            RayQuiroApp::instance().add_input(ph, x, y, w, h);
            return VMValue();
        }
        if (name == "app.checkbox") {
            const std::string lbl = args.size() > 0 ? toString(args[0]) : "";
            const bool chk = args.size() > 1 ? isTruthy(args[1]) : false;
            const int x = args.size() > 2 ? static_cast<int>(toNumber(args[2])) : -1;
            const int y = args.size() > 3 ? static_cast<int>(toNumber(args[3])) : -1;
            const int w = args.size() > 4 ? static_cast<int>(toNumber(args[4])) : -1;
            const int h = args.size() > 5 ? static_cast<int>(toNumber(args[5])) : -1;
            RayQuiroApp::instance().add_checkbox(lbl, chk, x, y, w, h);
            return VMValue();
        }
        if (name == "app.style") {
            if (!args.empty()) RayQuiroApp::instance().set_style(toString(args[0]));
            return VMValue();
        }
        if (name == "app.theme" || name == "app.set_theme") {
            if (!args.empty()) RayQuiroApp::instance().set_theme(toString(args[0]));
            return VMValue();
        }
        if (name == "app.close" || name == "app.quit") {
            RayQuiroApp::instance().close();
            return VMValue();
        }
        if (name == "app.msg") {
            const std::string title = args.size() > 0 ? toString(args[0]) : "RayQuiro";
            const std::string text = args.size() > 1 ? toString(args[1]) : "";
            RayQuiroApp::show_message(title, text);
            return VMValue();
        }
        if (name == "ui.style") {
            if (!args.empty()) RayQuiroApp::instance().set_style(toString(args[0]));
            return VMValue();
        }
        if (name == "ui.set_theme" || name == "ui.theme") {
            if (!args.empty()) RayQuiroApp::instance().set_theme(toString(args[0]));
            return VMValue();
        }
#endif

        return std::nullopt;
    }
};

