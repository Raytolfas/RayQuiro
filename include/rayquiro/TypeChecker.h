#pragma once

#include "AST.h"
#include <algorithm>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct TypeDiagnostic {
    int line = 0;
    int col = 0;
    std::string message;
    bool isError = true;
};

struct FunctionTypeInfo {
    std::string returnType = "any";
    std::vector<std::pair<std::string, std::string>> params;
    size_t minParams = 0;
    bool isVariadic = false;
};

struct StructTypeInfo {
    std::string name;
    std::unordered_map<std::string, std::string> fields;
};

struct EnumTypeInfo {
    std::string name;
    std::vector<std::string> variants;
};

class TypeChecker {
public:
    TypeChecker() {
        initBuiltins();
    }

    void checkProgram(const ProgramNode* program) {
        if (!program) return;
        firstPassCollectTypes(program);
        pushScope();
        for (const auto& stmt : program->statements) {
            checkStmt(stmt.get());
        }
        popScope();
    }

    bool hasErrors() const {
        for (const auto& d : diagnostics_) {
            if (d.isError) return true;
        }
        return false;
    }

    const std::vector<TypeDiagnostic>& diagnostics() const {
        return diagnostics_;
    }

    std::string formatDiagnostics(const std::string& filename) const {
        std::ostringstream out;
        for (const auto& d : diagnostics_) {
            out << filename << ":" << (d.line > 0 ? d.line : 1) << ":" << (d.col > 0 ? d.col : 1)
                << ": " << (d.isError ? "error: " : "warning: ") << d.message << "\n";
        }
        return out.str();
    }

private:
    std::vector<TypeDiagnostic> diagnostics_;
    std::vector<std::unordered_map<std::string, std::string>> scopes_;
    std::vector<std::unordered_set<std::string>> constScopes_;
    std::unordered_map<std::string, FunctionTypeInfo> functions_;
    std::unordered_map<std::string, StructTypeInfo> structs_;
    std::unordered_map<std::string, EnumTypeInfo> enums_;
    std::string currentFuncReturnType_;
    int currentLine_ = 0;
    int currentCol_ = 1;

    void addError(const std::string& message, int line = 0, int col = 0) {
        TypeDiagnostic diag;
        diag.line = line > 0 ? line : currentLine_;
        diag.col = col > 0 ? col : currentCol_;
        diag.message = message;
        diag.isError = true;
        diagnostics_.push_back(diag);
    }

    void addWarning(const std::string& message, int line = 0, int col = 0) {
        TypeDiagnostic diag;
        diag.line = line > 0 ? line : currentLine_;
        diag.col = col > 0 ? col : currentCol_;
        diag.message = message;
        diag.isError = false;
        diagnostics_.push_back(diag);
    }

    void pushScope() {
        scopes_.push_back({});
        constScopes_.push_back({});
    }

    void popScope() {
        if (!scopes_.empty()) scopes_.pop_back();
        if (!constScopes_.empty()) constScopes_.pop_back();
    }

    void setVarType(const std::string& name, const std::string& type, bool isConst = false) {
        if (scopes_.empty()) pushScope();
        scopes_.back()[name] = type;
        if (isConst) {
            constScopes_.back().insert(name);
        } else {
            constScopes_.back().erase(name);
        }
    }

    bool isConstVar(const std::string& name) const {
        for (size_t i = scopes_.size(); i > 0; --i) {
            if (scopes_[i - 1].find(name) != scopes_[i - 1].end()) {
                return constScopes_[i - 1].find(name) != constScopes_[i - 1].end();
            }
        }
        return false;
    }

    std::string getVarType(const std::string& name) const {
        for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
            auto found = it->find(name);
            if (found != it->end()) return found->second;
        }
        return "any";
    }

    bool hasVar(const std::string& name) const {
        for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
            if (it->find(name) != it->end()) return true;
        }
        return false;
    }

    bool isNumericType(const std::string& t) const {
        return t == "number" || t == "int" || t == "float";
    }

    bool isAssignable(const std::string& target, const std::string& source) const {
        if (target.empty() || source.empty()) return true;
        if (target == "any" || source == "any") return true;
        if (target == source) return true;
        if (isNumericType(target) && isNumericType(source)) return true;
        if (target == "array" && (source == "array" || source.find("[]") != std::string::npos)) return true;
        if (target == "object" && (source == "object" || structs_.find(source) != structs_.end())) return true;
        if ((target == "void" || target == "null") && (source == "void" || source == "null")) return true;
        return false;
    }

    void initBuiltins() {
        functions_["print"] = FunctionTypeInfo{"void", {{"value", "any"}}, 0, true};
        functions_["println"] = FunctionTypeInfo{"void", {{"value", "any"}}, 0, true};
        functions_["write"] = FunctionTypeInfo{"void", {{"value", "any"}}, 0, true};
        functions_["eprint"] = FunctionTypeInfo{"void", {{"value", "any"}}, 0, true};
        functions_["eprintln"] = FunctionTypeInfo{"void", {{"value", "any"}}, 0, true};
        functions_["input"] = FunctionTypeInfo{"string", {{"prompt", "any"}}, 0, true};
        functions_["stdin_read"] = FunctionTypeInfo{"string", {}, 0, false};
        functions_["len"] = FunctionTypeInfo{"number", {{"target", "any"}}, 1, false};
        functions_["sqrt"] = FunctionTypeInfo{"number", {{"x", "number"}}, 1, false};
        functions_["pow"] = FunctionTypeInfo{"number", {{"base", "number"}, {"exp", "number"}}, 2, false};
        functions_["abs"] = FunctionTypeInfo{"number", {{"x", "number"}}, 1, false};
        functions_["min"] = FunctionTypeInfo{"number", {{"a", "number"}, {"b", "number"}}, 2, true};
        functions_["max"] = FunctionTypeInfo{"number", {{"a", "number"}, {"b", "number"}}, 2, true};
        functions_["floor"] = FunctionTypeInfo{"number", {{"x", "number"}}, 1, false};
        functions_["ceil"] = FunctionTypeInfo{"number", {{"x", "number"}}, 1, false};
        functions_["round"] = FunctionTypeInfo{"number", {{"x", "number"}}, 1, false};
        functions_["clamp"] = FunctionTypeInfo{"number", {{"val", "number"}, {"min", "number"}, {"max", "number"}}, 3, false};
        functions_["assert"] = FunctionTypeInfo{"void", {{"cond", "bool"}}, 1, true};
        functions_["assert_true"] = FunctionTypeInfo{"void", {{"cond", "bool"}}, 1, true};
        functions_["assert_false"] = FunctionTypeInfo{"void", {{"cond", "bool"}}, 1, true};
        functions_["assert_eq"] = FunctionTypeInfo{"void", {{"actual", "any"}, {"expected", "any"}}, 2, true};
        functions_["assert_ne"] = FunctionTypeInfo{"void", {{"actual", "any"}, {"expected", "any"}}, 2, true};
        functions_["assert_null"] = FunctionTypeInfo{"void", {{"actual", "any"}}, 1, true};
        functions_["vec2"] = FunctionTypeInfo{"object", {{"x", "number"}, {"y", "number"}}, 2, false};
        functions_["vec3"] = FunctionTypeInfo{"object", {{"x", "number"}, {"y", "number"}, {"z", "number"}}, 3, false};
        functions_["json.parse"] = FunctionTypeInfo{"any", {{"text", "string"}}, 1, false};
        functions_["json.stringify"] = FunctionTypeInfo{"string", {{"value", "any"}}, 1, false};
        functions_["buffer.from_string"] = FunctionTypeInfo{"any", {{"text", "string"}}, 1, false};
        functions_["log.info"] = FunctionTypeInfo{"void", {{"value", "any"}}, 0, true};
    }

    void collectDeclaration(Stmt* rawStmt) {
        if (!rawStmt) return;
        if (auto exp = dynamic_cast<ExportStmt*>(rawStmt)) {
            collectDeclaration(exp->declaration.get());
            return;
        }
        if (auto fs = dynamic_cast<FunctionStmt*>(rawStmt)) {
            if (functions_.find(fs->name) != functions_.end()) {
                addWarning("Duplicate function declaration '" + fs->name + "'", fs->line, fs->col);
            }
            FunctionTypeInfo info;
            info.returnType = fs->returnType.empty() ? "any" : fs->returnType;
            bool seenOptional = false;
            for (const auto& p : fs->params) {
                info.params.push_back({p.name, p.typeAnnotation.empty() ? "any" : p.typeAnnotation});
                if (p.isVariadic) {
                    info.isVariadic = true;
                    seenOptional = true;
                } else if (p.defaultValue) {
                    seenOptional = true;
                } else if (!seenOptional) {
                    ++info.minParams;
                }
            }
            functions_[fs->name] = info;
        } else if (auto ss = dynamic_cast<StructStmt*>(rawStmt)) {
            StructTypeInfo info;
            info.name = ss->name;
            for (const auto& f : ss->fields) {
                info.fields[f.first] = "any";
            }
            structs_[ss->name] = info;
        } else if (auto es = dynamic_cast<EnumStmt*>(rawStmt)) {
            EnumTypeInfo info;
            info.name = es->name;
            for (const auto& v : es->variants) {
                info.variants.push_back(v.name);
            }
            enums_[es->name] = info;
        }
    }

    void firstPassCollectTypes(const ProgramNode* program) {
        for (const auto& s : program->statements) {
            collectDeclaration(s.get());
        }
    }

    void checkStmt(Stmt* stmt) {
        if (!stmt) return;
        if (stmt->line > 0) currentLine_ = stmt->line;
        currentCol_ = stmt->col > 0 ? stmt->col : 1;

        if (auto exp = dynamic_cast<ExportStmt*>(stmt)) {
            checkStmt(exp->declaration.get());
            return;
        }

        if (auto vs = dynamic_cast<VarStmt*>(stmt)) {
            std::string inferred = "any";
            if (vs->initializer) {
                inferred = inferExprType(vs->initializer.get());
            }
            if (!vs->typeAnnotation.empty()) {
                if (vs->initializer) {
                    if (!isAssignable(vs->typeAnnotation, inferred)) {
                        addError("Cannot assign value of type '" + inferred + "' to variable '" + vs->name + "' declared as '" + vs->typeAnnotation + "'");
                    }
                }
                setVarType(vs->name, vs->typeAnnotation, vs->isConst);
            } else {
                setVarType(vs->name, inferred, vs->isConst);
            }
            return;
        }

        if (auto ad = dynamic_cast<ArrayDestructureStmt*>(stmt)) {
            inferExprType(ad->init.get());
            for (const auto& n : ad->names) {
                if (!n.empty()) setVarType(n, "any", ad->isConst);
            }
            return;
        }

        if (auto od = dynamic_cast<ObjectDestructureStmt*>(stmt)) {
            inferExprType(od->init.get());
            for (const auto& [key, local] : od->bindings) {
                (void)key;
                setVarType(local, "any", od->isConst);
            }
            return;
        }

        if (auto fs = dynamic_cast<FunctionStmt*>(stmt)) {
            std::string prevReturn = currentFuncReturnType_;
            currentFuncReturnType_ = fs->returnType.empty() ? "any" : fs->returnType;
            pushScope();
            for (const auto& p : fs->params) {
                std::string pType = p.typeAnnotation.empty() ? "any" : p.typeAnnotation;
                if (p.defaultValue) {
                    std::string defType = inferExprType(p.defaultValue.get());
                    if (!isAssignable(pType, defType)) {
                        addError("Default value for parameter '" + p.name + "' expects '" + pType + "', got '" + defType + "'");
                    }
                }
                setVarType(p.name, pType, false);
            }
            if (fs->body) {
                for (const auto& s : fs->body->statements) {
                    checkStmt(s.get());
                }
            }
            popScope();
            currentFuncReturnType_ = prevReturn;
            return;
        }

        if (auto rs = dynamic_cast<ReturnStmt*>(stmt)) {
            for (size_t i = 0; i < rs->values.size(); ++i) {
                std::string retType = inferExprType(rs->values[i].get());
                if (i == 0 && rs->values.size() == 1 && !currentFuncReturnType_.empty() && currentFuncReturnType_ != "any") {
                    if (!isAssignable(currentFuncReturnType_, retType)) {
                        addError("Return type mismatch: expected '" + currentFuncReturnType_ + "', got '" + retType + "'");
                    }
                }
            }
            if (rs->values.empty() && !currentFuncReturnType_.empty() && currentFuncReturnType_ != "any" && currentFuncReturnType_ != "void") {
                addError("Function requires return value of type '" + currentFuncReturnType_ + "'");
            }
            return;
        }

        if (auto bs = dynamic_cast<BlockStmt*>(stmt)) {
            pushScope();
            for (const auto& s : bs->statements) {
                checkStmt(s.get());
            }
            popScope();
            return;
        }

        if (auto is = dynamic_cast<IfStmt*>(stmt)) {
            inferExprType(is->condition.get());
            checkStmt(is->thenBranch.get());
            if (is->elseBranch) checkStmt(is->elseBranch.get());
            return;
        }

        if (auto ws = dynamic_cast<WhileStmt*>(stmt)) {
            inferExprType(ws->condition.get());
            checkStmt(ws->body.get());
            if (ws->increment) checkStmt(ws->increment.get());
            return;
        }

        if (auto fis = dynamic_cast<ForInStmt*>(stmt)) {
            inferExprType(fis->iterable.get());
            pushScope();
            setVarType(fis->keyVar, "any", false);
            if (!fis->valVar.empty()) setVarType(fis->valVar, "any", false);
            checkStmt(fis->body.get());
            popScope();
            return;
        }

        if (auto es = dynamic_cast<ExprStmt*>(stmt)) {
            inferExprType(es->expr.get());
            return;
        }

        if (auto ts = dynamic_cast<ThrowStmt*>(stmt)) {
            inferExprType(ts->value.get());
            return;
        }

        if (auto sp = dynamic_cast<SpawnStmt*>(stmt)) {
            inferExprType(sp->callExpr.get());
            return;
        }

        if (auto ds = dynamic_cast<DeferStmt*>(stmt)) {
            checkStmt(ds->statement.get());
            return;
        }

        if (auto tst = dynamic_cast<TestStmt*>(stmt)) {
            checkStmt(tst->body.get());
            return;
        }

        if (auto ls = dynamic_cast<LogStmt*>(stmt)) {
            inferExprType(ls->message.get());
            return;
        }

        if (auto ss = dynamic_cast<StructStmt*>(stmt)) {
            for (const auto& f : ss->fields) {
                inferExprType(f.second.get());
            }
            return;
        }

        if (auto sw = dynamic_cast<SwitchStmt*>(stmt)) {
            inferExprType(sw->subject.get());
            for (const auto& c : sw->cases) {
                if (c.value) inferExprType(c.value.get());
                for (const auto& s : c.body) checkStmt(s.get());
            }
            return;
        }

        if (auto ms = dynamic_cast<MatchStmt*>(stmt)) {
            inferExprType(ms->subject.get());
            for (const auto& arm : ms->arms) {
                if (arm.pattern) inferExprType(arm.pattern.get());
                if (arm.guard) inferExprType(arm.guard.get());
                checkStmt(arm.body.get());
            }
            return;
        }

        if (auto tcs = dynamic_cast<TryCatchStmt*>(stmt)) {
            if (tcs->tryBody) checkStmt(tcs->tryBody.get());
            if (tcs->catchBody) {
                pushScope();
                if (!tcs->errorParam.empty()) setVarType(tcs->errorParam, "any", false);
                checkStmt(tcs->catchBody.get());
                popScope();
            }
            if (tcs->finallyBody) checkStmt(tcs->finallyBody.get());
            return;
        }
    }

    std::string inferExprType(Expr* expr) {
        if (!expr) return "any";

        if (auto lit = dynamic_cast<LiteralExpr*>(expr)) {
            switch (lit->kind) {
                case LiteralExpr::Kind::Number: return "number";
                case LiteralExpr::Kind::String: return "string";
                case LiteralExpr::Kind::Bool: return "bool";
                case LiteralExpr::Kind::Null: return "null";
            }
            return "any";
        }

        if (auto id = dynamic_cast<IdentifierExpr*>(expr)) {
            if (enums_.find(id->name) != enums_.end()) return id->name;
            if (structs_.find(id->name) != structs_.end()) return id->name;
            if (hasVar(id->name)) return getVarType(id->name);
            return "any";
        }

        if (auto assign = dynamic_cast<AssignExpr*>(expr)) {
            if (hasVar(assign->name) && isConstVar(assign->name)) {
                addError("Cannot reassign const variable '" + assign->name + "'");
            }
            std::string valType = inferExprType(assign->value.get());
            if (hasVar(assign->name)) {
                std::string targetType = getVarType(assign->name);
                if (!isAssignable(targetType, valType)) {
                    addError("Cannot assign value of type '" + valType + "' to variable '" + assign->name + "' of type '" + targetType + "'");
                }
            }
            return valType;
        }

        if (auto ca = dynamic_cast<CompoundAssignExpr*>(expr)) {
            if (hasVar(ca->name) && isConstVar(ca->name)) {
                addError("Cannot mutate const variable '" + ca->name + "'");
            }
            return inferExprType(ca->value.get());
        }

        if (auto si = dynamic_cast<SetIndexExpr*>(expr)) {
            inferExprType(si->object.get());
            inferExprType(si->index.get());
            return inferExprType(si->value.get());
        }

        if (auto post = dynamic_cast<PostfixExpr*>(expr)) {
            if (hasVar(post->name) && isConstVar(post->name)) {
                addError("Cannot apply '" + post->op + "' to const variable '" + post->name + "'");
            }
            return "number";
        }

        if (auto arr = dynamic_cast<ArrayExpr*>(expr)) {
            for (const auto& e : arr->elements) inferExprType(e.get());
            return "array";
        }

        if (auto obj = dynamic_cast<ObjectExpr*>(expr)) {
            for (const auto& f : obj->fields) inferExprType(f.second.get());
            return "object";
        }

        if (auto idx = dynamic_cast<IndexExpr*>(expr)) {
            inferExprType(idx->target.get());
            inferExprType(idx->index.get());
            return "any";
        }

        if (auto aw = dynamic_cast<AwaitExpr*>(expr)) {
            return inferExprType(aw->operand.get());
        }

        if (auto lam = dynamic_cast<LambdaExpr*>(expr)) {
            std::string prevReturn = currentFuncReturnType_;
            currentFuncReturnType_ = "any";
            pushScope();
            for (const auto& p : lam->params) {
                if (p.defaultValue) inferExprType(p.defaultValue.get());
                setVarType(p.name, p.typeAnnotation.empty() ? "any" : p.typeAnnotation, false);
            }
            if (lam->body) {
                for (const auto& s : lam->body->statements) checkStmt(s.get());
            }
            popScope();
            currentFuncReturnType_ = prevReturn;
            return "function";
        }

        if (auto ter = dynamic_cast<TernaryExpr*>(expr)) {
            inferExprType(ter->condition.get());
            std::string thenType = inferExprType(ter->thenExpr.get());
            std::string elseType = inferExprType(ter->elseExpr.get());
            return thenType == elseType ? thenType : "any";
        }

        if (auto bin = dynamic_cast<BinaryExpr*>(expr)) {
            std::string leftType = inferExprType(bin->left.get());
            std::string rightType = inferExprType(bin->right.get());

            if (bin->op == "+") {
                if (leftType == "string" || rightType == "string") return "string";
                if (isNumericType(leftType) && isNumericType(rightType)) return "number";
                return "any";
            }

            if (bin->op == "-" || bin->op == "*" || bin->op == "/" || bin->op == "%" ||
                bin->op == "&" || bin->op == "|" || bin->op == "^" || bin->op == "<<" || bin->op == ">>") {
                if (leftType != "any" && !isNumericType(leftType)) {
                    addError("Operator '" + bin->op + "' cannot be applied to type '" + leftType + "'");
                }
                if (rightType != "any" && !isNumericType(rightType)) {
                    addError("Operator '" + bin->op + "' cannot be applied to type '" + rightType + "'");
                }
                return "number";
            }

            if (bin->op == "<" || bin->op == "<=" || bin->op == ">" || bin->op == ">=") {
                if (leftType != "any" && !isNumericType(leftType)) {
                    addError("Comparison operator '" + bin->op + "' cannot be applied to type '" + leftType + "'");
                }
                if (rightType != "any" && !isNumericType(rightType)) {
                    addError("Comparison operator '" + bin->op + "' cannot be applied to type '" + rightType + "'");
                }
                return "bool";
            }

            if (bin->op == "==" || bin->op == "!=" || bin->op == "&&" || bin->op == "||") {
                return "bool";
            }

            return "any";
        }

        if (auto un = dynamic_cast<UnaryExpr*>(expr)) {
            std::string rightType = inferExprType(un->right.get());
            if (un->op == "!") return "bool";
            if (un->op == "-" || un->op == "+" || un->op == "~") {
                if (rightType != "any" && !isNumericType(rightType)) {
                    addError("Unary operator '" + un->op + "' cannot be applied to type '" + rightType + "'");
                }
                return "number";
            }
            if (un->op == "typeof") return "string";
            return "any";
        }

        if (auto call = dynamic_cast<CallExpr*>(expr)) {
            auto fit = functions_.find(call->callee);
            if (fit != functions_.end()) {
                const auto& finfo = fit->second;
                if (call->args.size() < finfo.minParams) {
                    addError("Function '" + call->callee + "' expects at least " + std::to_string(finfo.minParams) +
                             " argument(s), got " + std::to_string(call->args.size()));
                } else if (!finfo.isVariadic && call->args.size() > finfo.params.size()) {
                    addError("Function '" + call->callee + "' expects at most " + std::to_string(finfo.params.size()) +
                             " argument(s), got " + std::to_string(call->args.size()));
                }
                for (size_t i = 0; i < call->args.size(); ++i) {
                    std::string argType = inferExprType(call->args[i].get());
                    if (i < finfo.params.size()) {
                        const std::string& paramType = finfo.params[i].second;
                        if (!paramType.empty() && paramType != "any") {
                            if (!isAssignable(paramType, argType)) {
                                addError("Argument " + std::to_string(i + 1) + " of '" + call->callee + "' expects type '" + paramType + "', got '" + argType + "'");
                            }
                        }
                    }
                }
                return finfo.returnType;
            }
            for (const auto& a : call->args) {
                inferExprType(a.get());
            }
            return "any";
        }

        if (auto dcall = dynamic_cast<DynCallExpr*>(expr)) {
            inferExprType(dcall->callee.get());
            for (const auto& a : dcall->args) {
                inferExprType(a.get());
            }
            return "any";
        }

        if (auto sinst = dynamic_cast<StructInstExpr*>(expr)) {
            for (const auto& f : sinst->fields) {
                inferExprType(f.second.get());
            }
            return sinst->typeName;
        }

        if (auto tmpl = dynamic_cast<TemplateLiteralExpr*>(expr)) {
            for (const auto& e : tmpl->exprs) {
                inferExprType(e.get());
            }
            return "string";
        }

        if (auto nce = dynamic_cast<NullCoalesceExpr*>(expr)) {
            std::string lt = inferExprType(nce->left.get());
            std::string rt = inferExprType(nce->right.get());
            return lt != "null" && lt != "any" ? lt : rt;
        }

        if (auto oce = dynamic_cast<OptionalChainExpr*>(expr)) {
            inferExprType(oce->object.get());
            if (oce->index) inferExprType(oce->index.get());
            return "any";
        }

        if (auto re = dynamic_cast<RangeExpr*>(expr)) {
            inferExprType(re->start.get());
            inferExprType(re->end.get());
            return "array";
        }

        if (auto sl = dynamic_cast<SliceExpr*>(expr)) {
            std::string targetType = inferExprType(sl->target.get());
            if (sl->start) inferExprType(sl->start.get());
            if (sl->end) inferExprType(sl->end.get());
            return targetType == "string" ? "string" : "array";
        }

        return "any";
    }
};
