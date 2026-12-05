#include "codegen.hpp"
#include <iomanip>
#include <sstream>

namespace yvpl {

CCodeGen::CCodeGen(const SemaInfo& sema) : sema_(sema) {}

std::string CCodeGen::cScalarName(ScalarKind sk) const {
    switch (sk) {
        case ScalarKind::Int: return "int32_t";
        case ScalarKind::Long: return "int64_t";
        case ScalarKind::Char: return "char";
        case ScalarKind::Double: return "double";
        case ScalarKind::Bool: return "bool";
        case ScalarKind::String: return "const char*";
        case ScalarKind::Void: return "void";
    }
    return "int32_t";
}

std::string CCodeGen::cTypeName(const TypePtr& t) const {
    if (!t) return "void";
    switch (t->kind) {
        case Type::Kind::Scalar: return cScalarName(t->scalar);
        case Type::Kind::Object: return "YvplObj_" + std::to_string(t->obj->id);
        case Type::Kind::Array:
            if (t->arr && t->arr->hasStaticLen) return "YvplArr_" + std::to_string(t->arr->id);
            return "YvplArray";
        case Type::Kind::DynObject: return "YvplDynObj";
        case Type::Kind::DynFunc: {
            auto it = dynFuncTypeNames_.find(t.get());
            if (it != dynFuncTypeNames_.end()) return it->second;
            return "void*";
        }
        case Type::Kind::Func: return "void*";
        default: return "int32_t";
    }
}

std::string CCodeGen::cParamDecl(const ResolvedParam& p) const {
    std::string ct = cTypeName(p.type);
    if (p.mode == PassMode::Inout) {
        return ct + "* restrict " + p.name;
    }
    if (p.mode == PassMode::In && p.type && p.type->isObject()) {
        return "const " + ct + "* " + p.name;
    }
    return ct + " " + p.name;
}

std::string CCodeGen::cFuncSignature(const FuncProtoPtr& fn) const {
    std::string ret = fn->returnType ? cTypeName(fn->returnType) : "void";
    std::ostringstream ss;
    ss << ret << " " << fn->cName << "(";
    if (fn->params.empty()) {
        ss << "void";
    } else {
        for (size_t i = 0; i < fn->params.size(); ++i) {
            if (i > 0) ss << ", ";
            ss << cParamDecl(fn->params[i]);
        }
    }
    ss << ")";
    return ss.str();
}

std::string CCodeGen::escapeCString(const std::string& s) const {
    std::ostringstream ss;
    ss << '"';
    for (unsigned char c : s) {
        switch (c) {
            case '\n': ss << "\\n"; break;
            case '\t': ss << "\\t"; break;
            case '\r': ss << "\\r"; break;
            case '\\': ss << "\\\\"; break;
            case '"':  ss << "\\\""; break;
            default: ss << static_cast<char>(c); break;
        }
    }
    ss << '"';
    return ss.str();
}

std::string CCodeGen::emitDefaultConst(const TypePtr& t, const ConstVal& cv) const {
    if (!t) return "0";
    if (t->isScalar()) {
        if (t->scalar == ScalarKind::Double) {
            if (cv.isDouble()) {
                std::ostringstream ss;
                ss << std::setprecision(15) << cv.asDouble();
                return ss.str();
            }
            if (cv.isInt()) return std::to_string(cv.asInt()) + ".0";
            return "0.0";
        }
        if (t->scalar == ScalarKind::Bool) {
            return (cv.isInt() && cv.asInt() != 0) ? "true" : "false";
        }
        if (cv.isInt()) return std::to_string(cv.asInt());
        return "0";
    }
    if (t->isObject()) {
        return "yvpl_init_obj_" + std::to_string(t->obj->id) + "()";
    }
    if (t->isArray()) {
        if (t->arr && t->arr->hasStaticLen) {
            return "(" + cTypeName(t) + "){ {0} }";
        }
        std::string elemC = cTypeName(t->arr ? t->arr->elemType : Type::makeScalar(ScalarKind::Int));
        return "yvpl_array_alloc(0, sizeof(" + elemC + "))";
    }
    return "0";
}

void CCodeGen::emitIndent() {
    for (int i = 0; i < indent_; ++i) out_ << "    ";
}

void CCodeGen::pushLocalScope() {
    localScopes_.emplace_back();
}

void CCodeGen::emitScopeCleanups(size_t fromDepth, const std::string& skipVar) {
    for (size_t d = localScopes_.size(); d > fromDepth; --d) {
        const auto& scope = localScopes_[d - 1];
        for (auto it = scope.rbegin(); it != scope.rend(); ++it) {
            if (!it->needsCleanup || it->isPointer) continue;
            if (!skipVar.empty() && it->name == skipVar) continue;
            emitIndent();
            if (it->type->isArray() && it->type->arr && !it->type->arr->hasStaticLen) {
                out_ << "yvpl_array_free(&" << it->name << ");\n";
            } else if (it->type->isDynObject()) {
                out_ << "yvpl_dyn_free(&" << it->name << ");\n";
            } else if (it->type->isObject() && it->type->obj && it->type->obj->hasDynamicResources()) {
                out_ << "yvpl_free_obj_" << it->type->obj->id << "(&" << it->name << ");\n";
            }
        }
    }
}

void CCodeGen::popLocalScope(bool emitFrees) {
    if (localScopes_.empty()) return;
    if (emitFrees) {
        emitScopeCleanups(localScopes_.size() - 1);
    }
    localScopes_.pop_back();
}

const CCodeGen::LocalVar* CCodeGen::lookupLocal(const std::string& name) const {
    for (auto it = localScopes_.rbegin(); it != localScopes_.rend(); ++it) {
        for (const auto& v : *it) {
            if (v.name == name) return &v;
        }
    }
    return nullptr;
}

std::string CCodeGen::generate(const Program& /*prog*/) {
    out_.str("");
    out_.clear();

    // Assign DynFunc wrapper names upfront
    for (const auto& df : sema_.allDynFuncs) {
        dynFuncTypeNames_[df.get()] = "YvplDynFn_" + std::to_string(nextDynFuncId_++);
    }

    emitHeader();
    emitArrayTypedefs();
    emitObjectTypedefs();
    emitFuncPrototypes();
    emitObjectHelpers();
    emitDynFuncTypes();
    emitGlobals();

    for (const auto& fn : sema_.allFuncs) {
        if (!fn->isGenericMeta) {
            emitFuncDef(fn);
        }
    }

    emitMainWrapper();
    return out_.str();
}

void CCodeGen::emitHeader() {
    out_ << "/* Generated by YVPLC (Value-Driven Paradigm Compiler) */\n";
    out_ << "#include \"yvpl_runtime.h\"\n";
    out_ << "#include <stddef.h>\n\n";
}

void CCodeGen::emitArrayTypedefs() {
    for (const auto& arr : sema_.allArrays) {
        if (!arr->hasStaticLen) continue;
        int64_t len = arr->staticLen > 0 ? arr->staticLen : 1;
        out_ << "typedef struct YvplArr_" << arr->id << " { "
             << cTypeName(arr->elemType) << " data[" << len << "]; } YvplArr_" << arr->id
             << "; /* " << arr->name << " */\n";
    }
    out_ << "\n";
}

void CCodeGen::emitObjectTypedefs() {
    // Forward typedefs first
    for (const auto& obj : sema_.allObjects) {
        out_ << "typedef struct YvplObj_" << obj->id << " YvplObj_" << obj->id << "; /* " << obj->name << " */\n";
    }
    out_ << "\n";

    // Struct definitions
    for (const auto& obj : sema_.allObjects) {
        out_ << "struct YvplObj_" << obj->id << " { /* " << obj->name << " */\n";
        int fieldCount = 0;
        for (const auto& f : obj->fields) {
            if (f.isStaticMethod) continue; // Zero bytes per instance!
            if (f.type && f.type->isFunc() && f.type->fn) {
                // Mutable per-instance function pointer!
                auto fn = f.type->fn;
                std::string ret = fn->returnType ? cTypeName(fn->returnType) : "void";
                out_ << "    " << ret << " (*" << f.name << ")(";
                if (fn->params.empty()) out_ << "void";
                else {
                    for (size_t i = 0; i < fn->params.size(); ++i) {
                        if (i > 0) out_ << ", ";
                        out_ << cParamDecl(fn->params[i]);
                    }
                }
                out_ << ");\n";
                ++fieldCount;
                continue;
            }
            out_ << "    " << cTypeName(f.type) << " " << f.name << ";\n";
            ++fieldCount;
        }
        if (fieldCount == 0) {
            out_ << "    char _empty;\n";
        }
        out_ << "};\n\n";
    }
}

void CCodeGen::emitFuncPrototypes() {
    for (const auto& fn : sema_.allFuncs) {
        if (fn->isGenericMeta) continue;
        out_ << "static " << cFuncSignature(fn) << ";\n";
    }
    out_ << "\n";
}

void CCodeGen::emitObjectHelpers() {
    for (const auto& obj : sema_.allObjects) {
        out_ << "static YvplObj_" << obj->id << " yvpl_init_obj_" << obj->id << "(void) {\n";
        out_ << "    YvplObj_" << obj->id << " _o;\n";
        out_ << "    memset(&_o, 0, sizeof(_o));\n";
        for (const auto& f : obj->fields) {
            if (f.isStaticMethod) continue;
            if (f.type && f.type->isFunc() && f.type->fn) {
                out_ << "    _o." << f.name << " = " << f.type->fn->cName << ";\n";
            } else {
                out_ << "    _o." << f.name << " = " << emitDefaultConst(f.type, f.defaultVal) << ";\n";
            }
        }
        out_ << "    return _o;\n";
        out_ << "}\n\n";

        if (obj->hasDynamicResources()) {
            out_ << "static void yvpl_free_obj_" << obj->id << "(YvplObj_" << obj->id << "* _o) {\n";
            for (const auto& f : obj->fields) {
                if (f.isStaticMethod) continue;
                if (f.type->isArray() && f.type->arr && !f.type->arr->hasStaticLen) {
                    out_ << "    yvpl_array_free(&_o->" << f.name << ");\n";
                } else if (f.type->isDynObject()) {
                    out_ << "    yvpl_dyn_free(&_o->" << f.name << ");\n";
                } else if (f.type->isObject() && f.type->obj && f.type->obj->hasDynamicResources()) {
                    out_ << "    yvpl_free_obj_" << f.type->obj->id << "(&_o->" << f.name << ");\n";
                }
            }
            out_ << "}\n\n";
        }
    }
}

void CCodeGen::emitDynFuncTypes() {
    for (const auto& df : sema_.allDynFuncs) {
        std::string tname = dynFuncTypeNames_[df.get()];
        auto base = df->dynBaseFunc;
        std::string ret = base->returnType ? cTypeName(base->returnType) : "void";

        out_ << "typedef struct " << tname << " {\n";
        out_ << "    " << ret << " (*call)(";
        if (base->params.empty()) out_ << "void";
        else {
            for (size_t i = 0; i < base->params.size(); ++i) {
                if (i > 0) out_ << ", ";
                out_ << cParamDecl(base->params[i]);
            }
        }
        out_ << ");\n";
        out_ << "} " << tname << ";\n\n";

        // Emit thin thunks for each variant (fills extra defaulted parameters!)
        for (const auto& var : df->dynFuncVariants) {
            out_ << "static " << ret << " " << tname << "_thunk_" << var->id << "(";
            if (base->params.empty()) out_ << "void";
            else {
                for (size_t i = 0; i < base->params.size(); ++i) {
                    if (i > 0) out_ << ", ";
                    out_ << cParamDecl(base->params[i]);
                }
            }
            out_ << ") {\n    ";
            if (ret != "void") out_ << "return ";
            out_ << var->cName << "(";
            for (size_t i = 0; i < var->params.size(); ++i) {
                if (i > 0) out_ << ", ";
                if (i < base->params.size()) {
                    out_ << base->params[i].name;
                } else {
                    out_ << emitDefaultConst(var->params[i].type, var->params[i].defaultVal);
                }
            }
            out_ << ");\n}\n\n";
        }
    }
}

void CCodeGen::emitGlobals() {
    for (const auto* decl : sema_.globalDecls) {
        auto it = sema_.declSymbols.find(decl);
        if (it == sema_.declSymbols.end()) continue;
        const auto& sym = it->second;
        if (sym.isPrototypeOnly) continue;
        if (sym.type->isScalar()) {
            out_ << "static " << (sym.isConst ? "const " : "") << cTypeName(sym.type)
                 << " " << sym.cName << " = " << emitDefaultConst(sym.type, sym.constVal) << ";\n";
        }
    }
    out_ << "\n";
}

void CCodeGen::emitFuncDef(const FuncProtoPtr& fn) {
    out_ << "static " << cFuncSignature(fn) << " {\n";
    indent_ = 1;
    localScopes_.clear();
    pushLocalScope();

    for (const auto& p : fn->params) {
        LocalVar lv;
        lv.name = p.name;
        lv.type = p.type;
        lv.isPointer = (p.mode == PassMode::Inout || (p.mode == PassMode::In && p.type && p.type->isObject()));
        lv.needsCleanup = false;
        localScopes_.back().push_back(std::move(lv));
    }

    for (const auto& st : fn->flattenedStmts) {
        emitStmt(st, fn);
    }

    popLocalScope(true);
    out_ << "}\n\n";
    indent_ = 0;
}

void CCodeGen::emitMainWrapper() {
    if (!sema_.mainFunc) return;
    out_ << "int main(void) {\n";
    if (sema_.mainFunc->returnType && sema_.mainFunc->returnType->isScalar() &&
        sema_.mainFunc->returnType->scalar == ScalarKind::Void) {
        out_ << "    " << sema_.mainFunc->cName << "();\n";
        out_ << "    return 0;\n";
    } else {
        out_ << "    return (int)" << sema_.mainFunc->cName << "();\n";
    }
    out_ << "}\n";
}

void CCodeGen::emitStmt(const StmtPtr& stmt, const FuncProtoPtr& curFunc) {
    if (!stmt) return;
    switch (stmt->kind) {
        case Stmt::Kind::Block: {
            emitIndent();
            out_ << "{\n";
            ++indent_;
            pushLocalScope();
            for (const auto& s : std::static_pointer_cast<BlockStmt>(stmt)->stmts) {
                emitStmt(s, curFunc);
            }
            popLocalScope(true);
            --indent_;
            emitIndent();
            out_ << "}\n";
            break;
        }
        case Stmt::Kind::Decl:
            emitDeclStmt(std::static_pointer_cast<DeclStmt>(stmt), curFunc);
            break;
        case Stmt::Kind::Expr: {
            auto es = std::static_pointer_cast<ExprStmt>(stmt);
            std::string code = emitExpr(es->expr, curFunc);
            if (!code.empty()) {
                emitIndent();
                out_ << code << ";\n";
            }
            break;
        }
        case Stmt::Kind::Return: {
            auto rs = std::static_pointer_cast<ReturnStmt>(stmt);
            if (rs->value) {
                std::string skipVar;
                if (rs->value->kind == Expr::Kind::Ident) {
                    skipVar = std::static_pointer_cast<IdentExpr>(rs->value)->name;
                } else if (rs->value->kind == Expr::Kind::Take) {
                    auto te = std::static_pointer_cast<TakeExpr>(rs->value);
                    if (te->operand && te->operand->kind == Expr::Kind::Ident) {
                        skipVar = std::static_pointer_cast<IdentExpr>(te->operand)->name;
                    }
                }
                std::string retC = curFunc->returnType ? cTypeName(curFunc->returnType) : "int32_t";
                emitIndent();
                out_ << "{\n";
                ++indent_;
                emitIndent();
                out_ << retC << " _yvpl_ret = " << emitExpr(rs->value, curFunc) << ";\n";
                emitScopeCleanups(0, skipVar);
                emitIndent();
                out_ << "return _yvpl_ret;\n";
                --indent_;
                emitIndent();
                out_ << "}\n";
            } else {
                emitScopeCleanups(0);
                emitIndent();
                out_ << "return;\n";
            }
            break;
        }
        case Stmt::Kind::If: {
            auto ifs = std::static_pointer_cast<IfStmt>(stmt);
            emitIndent();
            out_ << "if (" << emitExpr(ifs->cond, curFunc) << ") ";
            if (ifs->thenBranch->kind == Stmt::Kind::Block) {
                out_ << "{\n";
                ++indent_;
                pushLocalScope();
                for (const auto& s : std::static_pointer_cast<BlockStmt>(ifs->thenBranch)->stmts) {
                    emitStmt(s, curFunc);
                }
                popLocalScope(true);
                --indent_;
                emitIndent();
                out_ << "}";
            } else {
                out_ << "{\n";
                ++indent_;
                emitStmt(ifs->thenBranch, curFunc);
                --indent_;
                emitIndent();
                out_ << "}";
            }
            if (ifs->elseBranch) {
                out_ << " else ";
                if (ifs->elseBranch->kind == Stmt::Kind::Block) {
                    out_ << "{\n";
                    ++indent_;
                    pushLocalScope();
                    for (const auto& s : std::static_pointer_cast<BlockStmt>(ifs->elseBranch)->stmts) {
                        emitStmt(s, curFunc);
                    }
                    popLocalScope(true);
                    --indent_;
                    emitIndent();
                    out_ << "}\n";
                } else {
                    out_ << "{\n";
                    ++indent_;
                    emitStmt(ifs->elseBranch, curFunc);
                    --indent_;
                    emitIndent();
                    out_ << "}\n";
                }
            } else {
                out_ << "\n";
            }
            break;
        }
        case Stmt::Kind::While: {
            auto ws = std::static_pointer_cast<WhileStmt>(stmt);
            emitIndent();
            out_ << "while (" << emitExpr(ws->cond, curFunc) << ") {\n";
            ++indent_;
            pushLocalScope();
            if (ws->body->kind == Stmt::Kind::Block) {
                for (const auto& s : std::static_pointer_cast<BlockStmt>(ws->body)->stmts) {
                    emitStmt(s, curFunc);
                }
            } else {
                emitStmt(ws->body, curFunc);
            }
            popLocalScope(true);
            --indent_;
            emitIndent();
            out_ << "}\n";
            break;
        }
        case Stmt::Kind::For: {
            auto fs = std::static_pointer_cast<ForStmt>(stmt);
            emitIndent();
            out_ << "{\n";
            ++indent_;
            pushLocalScope();
            if (fs->init) emitStmt(fs->init, curFunc);
            emitIndent();
            out_ << "for (; " << (fs->cond ? emitExpr(fs->cond, curFunc) : "1")
                 << "; " << (fs->step ? emitExpr(fs->step, curFunc) : "") << ") {\n";
            ++indent_;
            pushLocalScope();
            if (fs->body->kind == Stmt::Kind::Block) {
                for (const auto& s : std::static_pointer_cast<BlockStmt>(fs->body)->stmts) {
                    emitStmt(s, curFunc);
                }
            } else {
                emitStmt(fs->body, curFunc);
            }
            popLocalScope(true);
            --indent_;
            emitIndent();
            out_ << "}\n";
            popLocalScope(true);
            --indent_;
            emitIndent();
            out_ << "}\n";
            break;
        }
        case Stmt::Kind::ForIn: {
            auto fi = std::static_pointer_cast<ForInStmt>(stmt);
            auto it = sema_.unrolledForIn.find(fi.get());
            if (it != sema_.unrolledForIn.end()) {
                for (const auto& s : it->second) {
                    emitStmt(s, curFunc);
                }
            }
            break;
        }
        case Stmt::Kind::Break:
            emitIndent();
            out_ << "break;\n";
            break;
        case Stmt::Kind::Continue:
            emitIndent();
            out_ << "continue;\n";
            break;
        default:
            break;
    }
}

void CCodeGen::emitDeclStmt(const std::shared_ptr<DeclStmt>& decl, const FuncProtoPtr& curFunc) {
    auto it = sema_.declSymbols.find(decl.get());
    if (it == sema_.declSymbols.end()) return;
    const auto& sym = it->second;
    if (sym.isPrototypeOnly) return;

    // Local prototype-only definitions (e.g. `const array Int3 = { type: int, len: 3 };` inside main)
    if (sym.type->isArray() && sym.type->arr && sym.type->arr->hasStaticLen &&
        decl->init && decl->init->kind == Expr::Kind::Patch && decl->isConst) {
        return;
    }

    LocalVar lv;
    lv.name = sym.cName;
    lv.type = sym.type;
    lv.isPointer = false;

    if (sym.type->isScalar()) {
        emitIndent();
        out_ << cTypeName(sym.type) << " " << sym.cName << " = ";
        if (decl->init) out_ << emitExpr(decl->init, curFunc);
        else out_ << emitDefaultConst(sym.type, sym.constVal);
        out_ << ";\n";
    } else if (sym.type->isDynObject()) {
        lv.needsCleanup = true;
        emitIndent();
        out_ << "YvplDynObj " << sym.cName << "; yvpl_dyn_init(&" << sym.cName << ");\n";
        if (sym.type->dynBaseObj) {
            for (const auto& f : sym.type->dynBaseObj->fields) {
                if (f.isStaticMethod) continue;
                emitIndent();
                if (f.type && f.type->isScalar() && f.type->scalar == ScalarKind::Double) {
                    out_ << "yvpl_dyn_set_f64(&" << sym.cName << ", \"" << f.name << "\", "
                         << emitDefaultConst(f.type, f.defaultVal) << ");\n";
                } else {
                    out_ << "yvpl_dyn_set_i32(&" << sym.cName << ", \"" << f.name << "\", "
                         << emitDefaultConst(f.type, f.defaultVal) << ");\n";
                }
            }
        }
    } else if (sym.type->isDynFunc()) {
        std::string tname = dynFuncTypeNames_[sym.type.get()];
        auto base = sym.type->dynBaseFunc;
        emitIndent();
        out_ << tname << " " << sym.cName << " = { " << tname << "_thunk_" << base->id << " };\n";
    } else if (sym.type->isObject()) {
        lv.needsCleanup = sym.type->obj && sym.type->obj->hasDynamicResources();
        emitIndent();
        out_ << cTypeName(sym.type) << " " << sym.cName << " = ";
        if (sym.constVal.isType()) {
            out_ << "yvpl_init_obj_" << sym.type->obj->id << "();\n";
        } else if (sema_.declAssignOp.count(decl.get())) {
            auto opFn = sema_.declAssignOp.at(decl.get());
            out_ << "yvpl_init_obj_" << sym.type->obj->id << "();\n";
            emitIndent();
            out_ << opFn->cName << "(&" << sym.cName << ", "
                 << emitArgForParam(decl->init, opFn->params[1], curFunc) << ");\n";
        } else if (decl->init && decl->init->kind == Expr::Kind::Patch) {
            out_ << "yvpl_init_obj_" << sym.type->obj->id << "();\n";
            auto pe = std::static_pointer_cast<PatchExpr>(decl->init);
            for (const auto& item : pe->items) {
                if (item.kind == PatchItem::Kind::Field && item.value) {
                    emitIndent();
                    out_ << sym.cName << "." << item.name << " = " << emitExpr(item.value, curFunc) << ";\n";
                }
            }
        } else if (decl->init) {
            out_ << emitExpr(decl->init, curFunc) << ";\n";
        } else {
            out_ << "yvpl_init_obj_" << sym.type->obj->id << "();\n";
        }
    } else if (sym.type->isArray()) {
        auto arr = sym.type->arr;
        if (arr->hasStaticLen) {
            emitIndent();
            out_ << cTypeName(sym.type) << " " << sym.cName;
            if (decl->init && decl->init->kind == Expr::Kind::ArrayLit) {
                auto al = std::static_pointer_cast<ArrayLitExpr>(decl->init);
                out_ << " = { { ";
                for (size_t i = 0; i < al->elements.size(); ++i) {
                    if (i > 0) out_ << ", ";
                    out_ << emitExpr(al->elements[i], curFunc);
                }
                out_ << " } };\n";
            } else if (decl->init && decl->init->kind != Expr::Kind::Patch) {
                out_ << " = " << emitExpr(decl->init, curFunc) << ";\n";
            } else {
                out_ << " = { {0} };\n";
            }
        } else {
            lv.needsCleanup = true;
            std::string elemC = cTypeName(arr->elemType);
            std::string lenC = arr->lenExpr ? emitExpr(arr->lenExpr, curFunc) : "0";
            emitIndent();
            out_ << "YvplArray " << sym.cName << " = yvpl_array_alloc(" << lenC << ", sizeof(" << elemC << "));\n";
        }
    }

    localScopes_.back().push_back(std::move(lv));
}

std::string CCodeGen::emitObjectPtrCast(const std::string& ptrExpr, const ObjectProtoPtr& srcObj,
                                        const ObjectProtoPtr& dstObj, bool isConst) {
    std::string qual = isConst ? "const " : "";
    std::string dstC = "YvplObj_" + std::to_string(dstObj->id);
    if (!srcObj || !dstObj || srcObj->id == dstObj->id) {
        return ptrExpr;
    }
    // Find first data field of dstObj in srcObj for zero-copy prefix/subobject pointer offset!
    std::string firstField;
    for (const auto& f : dstObj->fields) {
        if (!f.isStaticMethod) { firstField = f.name; break; }
    }
    if (firstField.empty()) {
        return "(" + qual + dstC + "*)(" + ptrExpr + ")";
    }
    std::string srcC = "YvplObj_" + std::to_string(srcObj->id);
    return "(" + qual + dstC + "*)(((" + qual + "char*)(" + ptrExpr + ")) + offsetof(" + srcC + ", " + firstField + "))";
}

std::string CCodeGen::emitArgForParam(const ExprPtr& arg, const ResolvedParam& param, const FuncProtoPtr& curFunc) {
    auto it = sema_.exprTypes.find(arg.get());
    TypePtr argT = (it != sema_.exprTypes.end()) ? it->second : nullptr;

    if (param.mode == PassMode::Inout) {
        std::string a = emitExpr(arg, curFunc);
        // Check if arg is already a pointer variable
        bool argIsPtr = false;
        if (arg->kind == Expr::Kind::Ident) {
            if (auto* lv = lookupLocal(std::static_pointer_cast<IdentExpr>(arg)->name)) {
                argIsPtr = lv->isPointer;
            }
        }
        std::string ptr = argIsPtr ? std::static_pointer_cast<IdentExpr>(arg)->name : ("&(" + a + ")");
        if (param.isStructuralPlus && argT && argT->isObject() && param.type && param.type->isObject()) {
            return emitObjectPtrCast(ptr, argT->obj, param.type->obj, false);
        }
        return ptr;
    }

    if (param.mode == PassMode::In && param.type && param.type->isObject()) {
        bool argIsPtr = false;
        if (arg->kind == Expr::Kind::Ident) {
            if (auto* lv = lookupLocal(std::static_pointer_cast<IdentExpr>(arg)->name)) {
                argIsPtr = lv->isPointer;
            }
        }
        std::string ptr;
        if (argIsPtr) {
            ptr = std::static_pointer_cast<IdentExpr>(arg)->name;
        } else if (arg->kind == Expr::Kind::Ident || arg->kind == Expr::Kind::Member || arg->kind == Expr::Kind::Index) {
            ptr = "&(" + emitExpr(arg, curFunc) + ")";
        } else {
            // Rvalue temporary: compound literal address
            std::string val = emitExpr(arg, curFunc);
            std::string ct = argT ? cTypeName(argT) : cTypeName(param.type);
            ptr = "&((" + ct + "){ " + val + " })";
            // If val is already a struct value (like function call or compound literal), C99 compound literal needs a helper or direct address:
            ptr = "&(" + val + ")";
        }
        if (param.isStructuralPlus && argT && argT->isObject()) {
            return emitObjectPtrCast(ptr, argT->obj, param.type->obj, true);
        }
        return ptr;
    }

    return emitExpr(arg, curFunc);
}

std::string CCodeGen::emitExpr(const ExprPtr& expr, const FuncProtoPtr& curFunc) {
    if (!expr) return "";
    switch (expr->kind) {
        case Expr::Kind::IntLit: {
            auto il = std::static_pointer_cast<IntLitExpr>(expr);
            return std::to_string(il->value) + (il->isLong ? "LL" : "");
        }
        case Expr::Kind::DoubleLit: {
            std::ostringstream ss;
            ss << std::setprecision(15) << std::static_pointer_cast<DoubleLitExpr>(expr)->value;
            std::string s = ss.str();
            if (s.find('.') == std::string::npos && s.find('e') == std::string::npos) s += ".0";
            return s;
        }
        case Expr::Kind::CharLit: {
            char c = std::static_pointer_cast<CharLitExpr>(expr)->value;
            return std::to_string(static_cast<int>(c));
        }
        case Expr::Kind::BoolLit:
            return std::static_pointer_cast<BoolLitExpr>(expr)->value ? "true" : "false";
        case Expr::Kind::StringLit:
            return escapeCString(std::static_pointer_cast<StringLitExpr>(expr)->value);
        case Expr::Kind::Ident: {
            std::string name = std::static_pointer_cast<IdentExpr>(expr)->name;
            auto it = sema_.exprTypes.find(expr.get());
            if (it != sema_.exprTypes.end() && it->second && it->second->isFunc() && it->second->fn) {
                return it->second->fn->cName;
            }
            if (auto* lv = lookupLocal(name)) {
                if (lv->isPointer) return "(*" + name + ")";
            }
            return name;
        }
        case Expr::Kind::Unary: {
            auto ue = std::static_pointer_cast<UnaryExpr>(expr);
            std::string opnd = emitExpr(ue->operand, curFunc);
            switch (ue->op) {
                case UnaryOp::Neg: return "(-(" + opnd + "))";
                case UnaryOp::Pos: return "(+(" + opnd + "))";
                case UnaryOp::Not: return "(!(" + opnd + "))";
                case UnaryOp::BitNot: return "(~(" + opnd + "))";
                case UnaryOp::PreInc: return "(++(" + opnd + "))";
                case UnaryOp::PreDec: return "(--(" + opnd + "))";
                case UnaryOp::PostInc: return "((" + opnd + ")++)";
                case UnaryOp::PostDec: return "((" + opnd + ")--)";
            }
            break;
        }
        case Expr::Kind::Binary: {
            auto be = std::static_pointer_cast<BinaryExpr>(expr);
            auto opIt = sema_.binaryOp.find(be.get());
            if (opIt != sema_.binaryOp.end()) {
                auto fn = opIt->second;
                return fn->cName + "(" + emitArgForParam(be->lhs, fn->params[0], curFunc) + ", " +
                       emitArgForParam(be->rhs, fn->params[1], curFunc) + ")";
            }
            const char* op = "+";
            switch (be->op) {
                case BinaryOp::Add: op = "+"; break;
                case BinaryOp::Sub: op = "-"; break;
                case BinaryOp::Mul: op = "*"; break;
                case BinaryOp::Div: op = "/"; break;
                case BinaryOp::Mod: op = "%"; break;
                case BinaryOp::Eq: op = "=="; break;
                case BinaryOp::Neq: op = "!="; break;
                case BinaryOp::Lt: op = "<"; break;
                case BinaryOp::Le: op = "<="; break;
                case BinaryOp::Gt: op = ">"; break;
                case BinaryOp::Ge: op = ">="; break;
                case BinaryOp::And: op = "&&"; break;
                case BinaryOp::Or: op = "||"; break;
                case BinaryOp::BitAnd: op = "&"; break;
                case BinaryOp::BitOr: op = "|"; break;
                case BinaryOp::BitXor: op = "^"; break;
                case BinaryOp::Shl: op = "<<"; break;
                case BinaryOp::Shr: op = ">>"; break;
            }
            return "(" + emitExpr(be->lhs, curFunc) + " " + op + " " + emitExpr(be->rhs, curFunc) + ")";
        }
        case Expr::Kind::Ternary: {
            auto te = std::static_pointer_cast<TernaryExpr>(expr);
            return "(" + emitExpr(te->cond, curFunc) + " ? " + emitExpr(te->thenExpr, curFunc) + " : " + emitExpr(te->elseExpr, curFunc) + ")";
        }
        case Expr::Kind::Cast: {
            auto ce = std::static_pointer_cast<CastExpr>(expr);
            auto it = sema_.exprTypes.find(expr.get());
            std::string ct = (it != sema_.exprTypes.end()) ? cTypeName(it->second) : "int32_t";
            return "((" + ct + ")(" + emitExpr(ce->operand, curFunc) + "))";
        }
        case Expr::Kind::As: {
            auto ae = std::static_pointer_cast<AsExpr>(expr);
            auto it = sema_.exprTypes.find(expr.get());
            if (it != sema_.exprTypes.end() && it->second->isObject()) {
                auto dstObj = it->second->obj;
                std::string src = emitExpr(ae->operand, curFunc);
                std::ostringstream ss;
                ss << "(YvplObj_" << dstObj->id << "){ ";
                bool first = true;
                for (const auto& f : dstObj->fields) {
                    if (f.isStaticMethod) continue;
                    if (!first) ss << ", ";
                    ss << "." << f.name << " = (" << src << ")." << f.name;
                    first = false;
                }
                ss << " }";
                return ss.str();
            }
            return emitExpr(ae->operand, curFunc);
        }
        case Expr::Kind::Take: {
            auto te = std::static_pointer_cast<TakeExpr>(expr);
            auto it = sema_.exprTypes.find(te->operand.get());
            TypePtr ot = (it != sema_.exprTypes.end()) ? it->second : nullptr;
            if (ot && ot->isArray() && ot->arr && !ot->arr->hasStaticLen) {
                return "yvpl_array_take(&(" + emitExpr(te->operand, curFunc) + "))";
            }
            if (ot && ot->isDynObject()) {
                return "yvpl_dyn_take(&(" + emitExpr(te->operand, curFunc) + "))";
            }
            return emitExpr(te->operand, curFunc);
        }
        case Expr::Kind::Assign: {
            auto ae = std::static_pointer_cast<AssignExpr>(expr);
            // Operator overloading: `s = "hi"`, `s += "!"`, `v[i] = x`
            auto opIt = sema_.assignOp.find(ae.get());
            if (opIt != sema_.assignOp.end()) {
                auto fn = opIt->second;
                if (ae->target->kind == Expr::Kind::Index && fn->params.size() == 3) {
                    auto ie = std::static_pointer_cast<IndexExpr>(ae->target);
                    return fn->cName + "(" + emitArgForParam(ie->object, fn->params[0], curFunc) + ", " +
                           emitArgForParam(ie->index, fn->params[1], curFunc) + ", " +
                           emitArgForParam(ae->value, fn->params[2], curFunc) + ")";
                }
                return fn->cName + "(" + emitArgForParam(ae->target, fn->params[0], curFunc) + ", " +
                       emitArgForParam(ae->value, fn->params[1], curFunc) + ")";
            }
            // Dynamic object structural patch: `p = Pos { int z : 10 };` or `p = Pos { -y };`
            if (sema_.isDynObjPatch.count(ae.get())) {
                std::string target = emitExpr(ae->target, curFunc);
                auto pe = std::static_pointer_cast<PatchExpr>(ae->value);
                std::ostringstream ss;
                ss << "(";
                bool first = true;
                for (const auto& item : pe->items) {
                    if (!first) ss << ", ";
                    if (item.kind == PatchItem::Kind::Remove) {
                        ss << "yvpl_dyn_remove(&" << target << ", \"" << item.name << "\")";
                    } else if (item.value) {
                        auto vt = sema_.exprTypes.find(item.value.get());
                        bool isDbl = (vt != sema_.exprTypes.end() && vt->second && vt->second->isScalar() && vt->second->scalar == ScalarKind::Double);
                        if (isDbl) {
                            ss << "yvpl_dyn_set_f64(&" << target << ", \"" << item.name << "\", " << emitExpr(item.value, curFunc) << ")";
                        } else {
                            ss << "yvpl_dyn_set_i32(&" << target << ", \"" << item.name << "\", " << emitExpr(item.value, curFunc) << ")";
                        }
                    }
                    first = false;
                }
                ss << ")";
                return ss.str();
            }

            // Dynamic function reassignment: `activeFormula = PiercingDebugDamage;`
            if (sema_.isDynFuncAssign.count(ae.get())) {
                auto lt = sema_.exprTypes.find(ae->target.get());
                auto rt = sema_.exprTypes.find(ae->value.get());
                if (lt != sema_.exprTypes.end() && rt != sema_.exprTypes.end() && rt->second->isFunc()) {
                    std::string tname = dynFuncTypeNames_[lt->second.get()];
                    return "(" + emitExpr(ae->target, curFunc) + ".call = " + tname + "_thunk_" + std::to_string(rt->second->fn->id) + ")";
                }
            }

            // Tier 3 heap array assignment (move vs copy)
            auto lt = sema_.exprTypes.find(ae->target.get());
            if (lt != sema_.exprTypes.end() && lt->second && lt->second->isArray() && lt->second->arr && !lt->second->arr->hasStaticLen) {
                std::string dst = emitExpr(ae->target, curFunc);
                std::string src = emitExpr(ae->value, curFunc);
                if (ae->value->kind == Expr::Kind::Take) {
                    return "yvpl_array_assign_move(&(" + dst + "), " + src + ")";
                }
                return "yvpl_array_assign_copy(&(" + dst + "), " + src + ")";
            }

            // Object patch reassignment: `p = { x: 0, y: 0 };`
            if (lt != sema_.exprTypes.end() && lt->second && lt->second->isObject() && ae->value->kind == Expr::Kind::Patch) {
                auto obj = lt->second->obj;
                auto pe = std::static_pointer_cast<PatchExpr>(ae->value);
                std::ostringstream ss;
                ss << "(" << emitExpr(ae->target, curFunc) << " = (YvplObj_" << obj->id << "){ ";
                bool first = true;
                for (const auto& item : pe->items) {
                    if (item.kind == PatchItem::Kind::Field && item.value) {
                        if (!first) ss << ", ";
                        ss << "." << item.name << " = " << emitExpr(item.value, curFunc);
                        first = false;
                    }
                }
                ss << " })";
                return ss.str();
            }

            const char* op = "=";
            switch (ae->op) {
                case AssignOp::Assign: op = "="; break;
                case AssignOp::AddAssign: op = "+="; break;
                case AssignOp::SubAssign: op = "-="; break;
                case AssignOp::MulAssign: op = "*="; break;
                case AssignOp::DivAssign: op = "/="; break;
                case AssignOp::ModAssign: op = "%="; break;
            }
            return "(" + emitExpr(ae->target, curFunc) + " " + op + " " + emitExpr(ae->value, curFunc) + ")";
        }
        case Expr::Kind::Member: {
            auto me = std::static_pointer_cast<MemberExpr>(expr);
            if (sema_.isDynObjMember.count(me.get())) {
                std::string obj = emitExpr(me->object, curFunc);
                auto mt = sema_.exprTypes.find(expr.get());
                if (mt != sema_.exprTypes.end() && mt->second && mt->second->isScalar() && mt->second->scalar == ScalarKind::Double) {
                    return "yvpl_dyn_get_f64(&(" + obj + "), \"" + me->member + "\")";
                }
                return "yvpl_dyn_get_i32(&(" + obj + "), \"" + me->member + "\")";
            }
            if (me->object->kind == Expr::Kind::Ident) {
                std::string oname = std::static_pointer_cast<IdentExpr>(me->object)->name;
                if (auto* lv = lookupLocal(oname)) {
                    if (lv->isPointer) return oname + "->" + me->member;
                }
            }
            return "(" + emitExpr(me->object, curFunc) + ")." + me->member;
        }
        case Expr::Kind::Index: {
            auto ie = std::static_pointer_cast<IndexExpr>(expr);
            auto opIt = sema_.indexOp.find(ie.get());
            if (opIt != sema_.indexOp.end()) {
                auto fn = opIt->second;
                return fn->cName + "(" + emitArgForParam(ie->object, fn->params[0], curFunc) + ", " +
                       emitArgForParam(ie->index, fn->params[1], curFunc) + ")";
            }
            auto ot = sema_.exprTypes.find(ie->object.get());
            std::string obj = emitExpr(ie->object, curFunc);
            std::string idx = emitExpr(ie->index, curFunc);
            if (ot != sema_.exprTypes.end() && ot->second && ot->second->isArray() && ot->second->arr) {
                if (ot->second->arr->hasStaticLen) {
                    return "(" + obj + ").data[" + idx + "]";
                }
                std::string elemC = cTypeName(ot->second->arr->elemType);
                return "((" + elemC + "*)(" + obj + ").ptr)[" + idx + "]";
            }
            return obj + "[" + idx + "]";
        }
        case Expr::Kind::Call: {
            auto ce = std::static_pointer_cast<CallExpr>(expr);
            // Built-ins
            if (sema_.isBuiltinCall.count(ce.get())) {
                std::string cname = std::static_pointer_cast<IdentExpr>(ce->callee)->name;
                if (cname == "readInput") return "yvpl_read_input()";
                if (cname == "assert") {
                    std::string cond = ce->args.empty() ? "true" : emitExpr(ce->args[0], curFunc);
                    return "yvpl_assert_fn(" + cond + ", \"assert\", " + std::to_string(ce->loc.line) + ")";
                }
                if (cname == "__sqrt" && ce->args.size() == 1) return "yvpl_sqrt(" + emitExpr(ce->args[0], curFunc) + ")";
                if (cname == "__pow" && ce->args.size() == 2) return "yvpl_pow(" + emitExpr(ce->args[0], curFunc) + ", " + emitExpr(ce->args[1], curFunc) + ")";
                if (cname == "__floor" && ce->args.size() == 1) return "yvpl_floor(" + emitExpr(ce->args[0], curFunc) + ")";
                if (cname == "__ceil" && ce->args.size() == 1) return "yvpl_ceil(" + emitExpr(ce->args[0], curFunc) + ")";
                if (cname == "__round" && ce->args.size() == 1) return "yvpl_round(" + emitExpr(ce->args[0], curFunc) + ")";
                if (cname == "__sin" && ce->args.size() == 1) return "yvpl_sin(" + emitExpr(ce->args[0], curFunc) + ")";
                if (cname == "__cos" && ce->args.size() == 1) return "yvpl_cos(" + emitExpr(ce->args[0], curFunc) + ")";
                if (cname == "__log" && ce->args.size() == 1) return "yvpl_log(" + emitExpr(ce->args[0], curFunc) + ")";
                if (cname == "__cstr_len" && ce->args.size() == 1) return "yvpl_cstr_len(" + emitExpr(ce->args[0], curFunc) + ")";
                if (cname == "__cstr_at" && ce->args.size() == 2) return "yvpl_cstr_at(" + emitExpr(ce->args[0], curFunc) + ", " + emitExpr(ce->args[1], curFunc) + ")";
                if (cname == "__print_chars" && ce->args.size() == 2) return "yvpl_print_chars(" + emitExpr(ce->args[0], curFunc) + ", " + emitExpr(ce->args[1], curFunc) + ")";
                if (cname == "print") {
                    std::ostringstream ss;
                    ss << "(";
                    for (size_t i = 0; i < ce->args.size(); ++i) {
                        if (i > 0) ss << ", ";
                        auto at = sema_.exprTypes.find(ce->args[i].get());
                        std::string a = emitExpr(ce->args[i], curFunc);
                        if (at != sema_.exprTypes.end() && at->second && at->second->isScalar()) {
                            switch (at->second->scalar) {
                                case ScalarKind::Int: ss << "yvpl_print_i32(" << a << ")"; break;
                                case ScalarKind::Long: ss << "yvpl_print_i64(" << a << ")"; break;
                                case ScalarKind::Double: ss << "yvpl_print_f64(" << a << ")"; break;
                                case ScalarKind::Bool: ss << "yvpl_print_bool(" << a << ")"; break;
                                case ScalarKind::Char: ss << "yvpl_print_char(" << a << ")"; break;
                                case ScalarKind::String: ss << "yvpl_print_str(" << a << ")"; break;
                                default: ss << "yvpl_print_i32(" << a << ")"; break;
                            }
                        } else {
                            ss << "yvpl_print_i32(" << a << ")";
                        }
                    }
                    if (!ce->args.empty()) ss << ", ";
                    ss << "yvpl_println())";
                    return ss.str();
                }
            }

            auto fnIt = sema_.resolvedCalls.find(ce.get());
            if (fnIt == sema_.resolvedCalls.end()) return "0";
            auto fn = fnIt->second;

            // Method call: `obj.method(args)`
            if (sema_.isMethodCall.count(ce.get())) {
                auto me = std::static_pointer_cast<MemberExpr>(ce->callee);
                auto objIt = sema_.exprTypes.find(me->object.get());
                bool isStatic = true;
                if (objIt != sema_.exprTypes.end() && objIt->second && objIt->second->isObject()) {
                    if (const auto* fi = objIt->second->obj->findField(me->member)) {
                        isStatic = fi->isStaticMethod;
                    }
                }
                std::ostringstream ss;
                if (isStatic) {
                    ss << fn->cName << "(";
                } else {
                    ss << "(" << emitExpr(me->object, curFunc) << ")." << me->member << "(";
                }
                std::vector<ExprPtr> allArgs;
                if (!fn->params.empty() && fn->params[0].isSelf) {
                    allArgs.push_back(me->object);
                }
                for (const auto& a : ce->args) allArgs.push_back(a);

                for (size_t i = 0; i < fn->params.size(); ++i) {
                    if (i > 0) ss << ", ";
                    if (i < allArgs.size()) {
                        ss << emitArgForParam(allArgs[i], fn->params[i], curFunc);
                    } else {
                        ss << emitDefaultConst(fn->params[i].type, fn->params[i].defaultVal);
                    }
                }
                ss << ")";
                return ss.str();
            }

            // Dynamic function call (`activeFormula(40, player)`)
            if (sema_.isDynFuncCall.count(ce.get())) {
                std::ostringstream ss;
                ss << "(" << emitExpr(ce->callee, curFunc) << ").call(";
                for (size_t i = 0; i < fn->params.size(); ++i) {
                    if (i > 0) ss << ", ";
                    if (i < ce->args.size()) {
                        ss << emitArgForParam(ce->args[i], fn->params[i], curFunc);
                    } else {
                        ss << emitDefaultConst(fn->params[i].type, fn->params[i].defaultVal);
                    }
                }
                ss << ")";
                return ss.str();
            }

            // Direct static Tier 1 function call
            std::ostringstream ss;
            ss << fn->cName << "(";
            for (size_t i = 0; i < fn->params.size(); ++i) {
                if (i > 0) ss << ", ";
                if (i < ce->args.size()) {
                    ss << emitArgForParam(ce->args[i], fn->params[i], curFunc);
                } else {
                    ss << emitDefaultConst(fn->params[i].type, fn->params[i].defaultVal);
                }
            }
            ss << ")";
            return ss.str();
        }
        case Expr::Kind::Patch: {
            auto pe = std::static_pointer_cast<PatchExpr>(expr);
            auto it = sema_.exprTypes.find(expr.get());
            if (it != sema_.exprTypes.end() && it->second && it->second->isObject()) {
                auto obj = it->second->obj;
                std::ostringstream ss;
                ss << "(YvplObj_" << obj->id << "){ ";
                bool first = true;
                for (const auto& f : obj->fields) {
                    if (f.isStaticMethod) continue;
                    if (!first) ss << ", ";
                    // Check if overridden in patch
                    ExprPtr overrideVal = nullptr;
                    for (const auto& item : pe->items) {
                        if (item.kind == PatchItem::Kind::Field && item.name == f.name && item.value) {
                            overrideVal = item.value;
                            break;
                        }
                    }
                    ss << "." << f.name << " = ";
                    if (overrideVal) ss << emitExpr(overrideVal, curFunc);
                    else ss << emitDefaultConst(f.type, f.defaultVal);
                    first = false;
                }
                ss << " }";
                return ss.str();
            }
            return "0";
        }
        default:
            return "0";
    }
    return "0";
}

} // namespace yvpl
