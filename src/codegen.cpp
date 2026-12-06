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
    if (!t) return "YvplNone";
    switch (t->kind) {
        case Type::Kind::Scalar: return cScalarName(t->scalar);
        case Type::Kind::None: return "YvplNone";
        case Type::Kind::Optional:
            if (t->optIsHeap && t->optInner && t->optInner->isObject()) {
                return "YvplObj_" + std::to_string(t->optInner->obj->id) + "*";
            }
            if (t->optInner && t->optInner->isScalar()) {
                switch (t->optInner->scalar) {
                    case ScalarKind::Int: return "YvplOpt_i32";
                    case ScalarKind::Long: return "YvplOpt_i64";
                    case ScalarKind::Double: return "YvplOpt_f64";
                    case ScalarKind::Bool: return "YvplOpt_bool";
                    case ScalarKind::Char: return "YvplOpt_char";
                    case ScalarKind::String: return "YvplOpt_cstr";
                    default: return "YvplOpt_i32";
                }
            }
            return "void*";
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
    if (!t) return "YVPL_NONE";
    if (t->isNone()) return "YVPL_NONE";
    if (t->isOptional()) {
        if (t->optIsHeap) return "NULL";
        return "(" + cTypeName(t) + "){ .has = false }";
    }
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
            if (it->type->isOptional() && it->type->optIsHeap && it->type->optInner && it->type->optInner->isObject()) {
                out_ << "yvpl_box_free_" << it->type->optInner->obj->id << "(&" << it->name << ");\n";
            } else if (it->type->isArray() && it->type->arr && !it->type->arr->hasStaticLen) {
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
        out_ << "static YvplArr_" << arr->id << " yvpl_take_arr_" << arr->id << "(YvplArr_" << arr->id << "* _p) { "
             << "YvplArr_" << arr->id << " _v = *_p; memset(_p, 0, sizeof(*_p)); return _v; }\n";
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
    // Forward declarations for recursive box helpers
    for (const auto& obj : sema_.allObjects) {
        std::string oid = std::to_string(obj->id);
        out_ << "static void yvpl_free_obj_" << oid << "(YvplObj_" << oid << "* _o);\n";
        out_ << "static YvplObj_" << oid << " yvpl_copy_obj_" << oid << "(const YvplObj_" << oid << "* _src);\n";
        out_ << "static YvplObj_" << oid << " yvpl_take_obj_" << oid << "(YvplObj_" << oid << "* _p);\n";
        out_ << "static YvplObj_" << oid << "* yvpl_box_new_" << oid << "(YvplObj_" << oid << " _v);\n";
        out_ << "static void yvpl_box_free_" << oid << "(YvplObj_" << oid << "** _p);\n";
        out_ << "static YvplObj_" << oid << "* yvpl_box_copy_" << oid << "(const YvplObj_" << oid << "* _src);\n";
        out_ << "static YvplObj_" << oid << "* yvpl_box_take_" << oid << "(YvplObj_" << oid << "** _p);\n";
        out_ << "static YvplObj_" << oid << " yvpl_box_unwrap_take_" << oid << "(YvplObj_" << oid << "** _p, int _line);\n";
        out_ << "static YvplObj_" << oid << " yvpl_box_unwrap_copy_" << oid << "(const YvplObj_" << oid << "* _p, int _line);\n";
    }
    out_ << "\n";

    for (const auto& obj : sema_.allObjects) {
        std::string oid = std::to_string(obj->id);
        out_ << "static YvplObj_" << oid << " yvpl_init_obj_" << oid << "(void) {\n";
        out_ << "    YvplObj_" << oid << " _o;\n";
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

        out_ << "static void yvpl_free_obj_" << oid << "(YvplObj_" << oid << "* _o) {\n";
        out_ << "    (void)_o;\n";
        for (const auto& f : obj->fields) {
            if (f.isStaticMethod) continue;
            if (f.type->isOptional() && f.type->optIsHeap && f.type->optInner && f.type->optInner->isObject()) {
                out_ << "    yvpl_box_free_" << f.type->optInner->obj->id << "(&_o->" << f.name << ");\n";
            } else if (f.type->isArray() && f.type->arr && !f.type->arr->hasStaticLen) {
                out_ << "    yvpl_array_free(&_o->" << f.name << ");\n";
            } else if (f.type->isDynObject()) {
                out_ << "    yvpl_dyn_free(&_o->" << f.name << ");\n";
            } else if (f.type->isObject() && f.type->obj && f.type->obj->hasDynamicResources()) {
                out_ << "    yvpl_free_obj_" << f.type->obj->id << "(&_o->" << f.name << ");\n";
            }
        }
        out_ << "}\n\n";

        out_ << "static YvplObj_" << oid << " yvpl_copy_obj_" << oid << "(const YvplObj_" << oid << "* _src) {\n";
        out_ << "    YvplObj_" << oid << " _dst = *_src;\n";
        for (const auto& f : obj->fields) {
            if (f.isStaticMethod) continue;
            if (f.type->isOptional() && f.type->optIsHeap && f.type->optInner && f.type->optInner->isObject()) {
                out_ << "    _dst." << f.name << " = yvpl_box_copy_" << f.type->optInner->obj->id << "(_src->" << f.name << ");\n";
            } else if (f.type->isArray() && f.type->arr && !f.type->arr->hasStaticLen) {
                out_ << "    _dst." << f.name << " = yvpl_array_copy(_src->" << f.name << ");\n";
            } else if (f.type->isDynObject()) {
                out_ << "    _dst." << f.name << " = yvpl_dyn_copy(&_src->" << f.name << ");\n";
            }
        }
        out_ << "    return _dst;\n";
        out_ << "}\n\n";

        out_ << "static YvplObj_" << oid << " yvpl_take_obj_" << oid << "(YvplObj_" << oid << "* _p) {\n";
        out_ << "    YvplObj_" << oid << " _v = *_p; memset(_p, 0, sizeof(*_p)); return _v;\n";
        out_ << "}\n";
        out_ << "static YvplObj_" << oid << "* yvpl_box_new_" << oid << "(YvplObj_" << oid << " _v) {\n";
        out_ << "    YvplObj_" << oid << "* _p = (YvplObj_" << oid << "*)malloc(sizeof(YvplObj_" << oid << "));\n";
        out_ << "    *_p = _v; return _p;\n";
        out_ << "}\n";
        out_ << "static void yvpl_box_free_" << oid << "(YvplObj_" << oid << "** _p) {\n";
        out_ << "    if (_p && *_p) { yvpl_free_obj_" << oid << "(*_p); free(*_p); *_p = NULL; }\n";
        out_ << "}\n";
        out_ << "static YvplObj_" << oid << "* yvpl_box_copy_" << oid << "(const YvplObj_" << oid << "* _src) {\n";
        out_ << "    if (!_src) return NULL;\n";
        out_ << "    return yvpl_box_new_" << oid << "(yvpl_copy_obj_" << oid << "(_src));\n";
        out_ << "}\n";
        out_ << "static YvplObj_" << oid << "* yvpl_box_take_" << oid << "(YvplObj_" << oid << "** _p) {\n";
        out_ << "    YvplObj_" << oid << "* _r = *_p; *_p = NULL; return _r;\n";
        out_ << "}\n";
        out_ << "static YvplObj_" << oid << " yvpl_box_unwrap_take_" << oid << "(YvplObj_" << oid << "** _p, int _line) {\n";
        out_ << "    YvplObj_" << oid << "* _ptr = (YvplObj_" << oid << "*)yvpl_unwrap_ptr(*_p, _line);\n";
        out_ << "    YvplObj_" << oid << " _v = *_ptr; free(_ptr); *_p = NULL; return _v;\n";
        out_ << "}\n";
        out_ << "static YvplObj_" << oid << " yvpl_box_unwrap_copy_" << oid << "(const YvplObj_" << oid << "* _p, int _line) {\n";
        out_ << "    const YvplObj_" << oid << "* _ptr = (const YvplObj_" << oid << "*)yvpl_unwrap_ptr((void*)_p, _line);\n";
        out_ << "    return yvpl_copy_obj_" << oid << "(_ptr);\n";
        out_ << "}\n\n";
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
        if (p.mode == PassMode::Take && p.type) {
            if (p.type->isObject() && p.type->obj && p.type->obj->hasDynamicResources()) lv.needsCleanup = true;
            else if (p.type->isArray() && p.type->arr && !p.type->arr->hasStaticLen) lv.needsCleanup = true;
            else if (p.type->isOptional() && p.type->optIsHeap) lv.needsCleanup = true;
            else if (p.type->isDynObject()) lv.needsCleanup = true;
        }
        localScopes_.back().push_back(std::move(lv));
    }

    for (const auto& st : fn->flattenedStmts) {
        emitStmt(st, fn);
    }

    popLocalScope(true);
    if (!fn->returnType || fn->returnType->isNone()) {
        emitIndent();
        out_ << "return YVPL_NONE;\n";
    }
    out_ << "}\n\n";
    indent_ = 0;
}

void CCodeGen::emitMainWrapper() {
    if (!sema_.mainFunc) return;
    out_ << "int main(void) {\n";
    if (!sema_.mainFunc->returnType || sema_.mainFunc->returnType->isNone() ||
        (sema_.mainFunc->returnType->isScalar() && sema_.mainFunc->returnType->scalar == ScalarKind::Void)) {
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
        case Stmt::Kind::DeclGroup: {
            auto grp = std::static_pointer_cast<DeclGroupStmt>(stmt);
            for (const auto& d : grp->decls) emitDeclStmt(d, curFunc);
            break;
        }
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
                std::string retExprStr = emitExpr(rs->value, curFunc);
                // Issue 1 fix: returning a borrowed pointer param (`in self`, `inout self`, `in Obj`)
                // with dynamic resources must deep-copy so caller and callee don't double-free!
                if (rs->value->kind == Expr::Kind::Ident && curFunc->returnType &&
                    curFunc->returnType->isObject() && curFunc->returnType->obj &&
                    curFunc->returnType->obj->hasDynamicResources()) {
                    std::string rname = std::static_pointer_cast<IdentExpr>(rs->value)->name;
                    if (auto* lv = lookupLocal(rname)) {
                        if (lv->isPointer) {
                            retExprStr = "yvpl_copy_obj_" + std::to_string(curFunc->returnType->obj->id) + "(" + rname + ")";
                        }
                    }
                }
                std::string retC = curFunc->returnType ? cTypeName(curFunc->returnType) : "int32_t";
                emitIndent();
                out_ << "{\n";
                ++indent_;
                emitIndent();
                out_ << retC << " _yvpl_ret = " << retExprStr << ";\n";
                emitScopeCleanups(0, skipVar);
                emitIndent();
                out_ << "return _yvpl_ret;\n";
                --indent_;
                emitIndent();
                out_ << "}\n";
            } else {
                emitScopeCleanups(0);
                emitIndent();
                if (!curFunc->returnType || curFunc->returnType->isNone()) {
                    out_ << "return YVPL_NONE;\n";
                } else {
                    out_ << "return;\n";
                }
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
                break;
            }
            auto rit = sema_.runtimeForIn.find(fi.get());
            if (rit != sema_.runtimeForIn.end()) {
                const auto& rfi = rit->second;
                int id = nextForInId_++;
                std::string iterPtr = "_yvpl_iter_" + std::to_string(id);
                std::string iterVal = "_yvpl_iter_val_" + std::to_string(id);
                std::string lenVar = "_yvpl_len_" + std::to_string(id);
                std::string idxVar = "_yvpl_idx_" + std::to_string(id);
                std::string iterC = cTypeName(rfi.iterType);
                std::string elemC = cTypeName(rfi.elemType);

                emitIndent();
                out_ << "{\n";
                ++indent_;
                pushLocalScope();

                bool isLValue = (fi->iterable->kind == Expr::Kind::Ident ||
                                 fi->iterable->kind == Expr::Kind::Member ||
                                 fi->iterable->kind == Expr::Kind::Index);
                if (isLValue) {
                    emitIndent();
                    out_ << (rfi.isInOut ? "" : "const ") << iterC << "* " << iterPtr << " = &(" << emitExpr(fi->iterable, curFunc) << ");\n";
                } else {
                    emitIndent();
                    out_ << iterC << " " << iterVal << " = " << emitExpr(fi->iterable, curFunc) << ";\n";
                    LocalVar iterLv;
                    iterLv.name = iterVal;
                    iterLv.type = rfi.iterType;
                    iterLv.isPointer = false;
                    iterLv.needsCleanup = (rfi.iterType->isArray() && rfi.iterType->arr && !rfi.iterType->arr->hasStaticLen) ||
                                          (rfi.iterType->isObject() && rfi.iterType->obj && rfi.iterType->obj->hasDynamicResources()) ||
                                          rfi.iterType->isDynObject();
                    localScopes_.back().push_back(std::move(iterLv));
                    emitIndent();
                    out_ << "const " << iterC << "* " << iterPtr << " = &" << iterVal << ";\n";
                }

                emitIndent();
                if (!rfi.isContainer && rfi.iterType->isArray() && rfi.iterType->arr) {
                    if (rfi.iterType->arr->hasStaticLen) {
                        out_ << "int64_t " << lenVar << " = " << rfi.iterType->arr->staticLen << ";\n";
                    } else {
                        out_ << "int64_t " << lenVar << " = " << iterPtr << "->len;\n";
                    }
                } else {
                    std::string selfArg = iterPtr;
                    if (rfi.sizeFn && !rfi.sizeFn->params.empty() && rfi.sizeFn->params[0].type && rfi.sizeFn->params[0].type->isObject()) {
                        selfArg = emitObjectPtrCast(iterPtr, rfi.iterType->obj, rfi.sizeFn->params[0].type->obj, true);
                    }
                    out_ << "int64_t " << lenVar << " = (int64_t)" << rfi.sizeFn->cName << "(" << selfArg << ");\n";
                }

                emitIndent();
                out_ << "for (int64_t " << idxVar << " = 0; " << idxVar << " < " << lenVar << "; ++" << idxVar << ") {\n";
                ++indent_;
                pushLocalScope();

                LocalVar lv;
                lv.name = rfi.varCName;
                lv.type = rfi.elemType;
                lv.isPointer = rfi.isInOut;
                lv.needsCleanup = !rfi.isInOut && (
                    (rfi.elemType->isArray() && rfi.elemType->arr && !rfi.elemType->arr->hasStaticLen) ||
                    (rfi.elemType->isObject() && rfi.elemType->obj && rfi.elemType->obj->hasDynamicResources()) ||
                    rfi.elemType->isDynObject() ||
                    (rfi.elemType->isOptional() && rfi.elemType->optIsHeap)
                );

                emitIndent();
                if (!rfi.isContainer && rfi.iterType->isArray() && rfi.iterType->arr) {
                    std::string elemAccess = rfi.iterType->arr->hasStaticLen
                        ? (iterPtr + "->data[" + idxVar + "]")
                        : ("((" + elemC + "*)" + iterPtr + "->ptr)[" + idxVar + "]");
                    if (rfi.isInOut) {
                        out_ << elemC << "* " << rfi.varCName << " = &(" << elemAccess << ");\n";
                    } else if (rfi.elemType->isObject() && rfi.elemType->obj && rfi.elemType->obj->hasDynamicResources()) {
                        out_ << elemC << " " << rfi.varCName << " = yvpl_copy_obj_" << rfi.elemType->obj->id << "(&(" << elemAccess << "));\n";
                    } else if (rfi.elemType->isArray() && rfi.elemType->arr && !rfi.elemType->arr->hasStaticLen) {
                        out_ << elemC << " " << rfi.varCName << " = yvpl_array_copy(" << elemAccess << ");\n";
                    } else {
                        out_ << elemC << " " << rfi.varCName << " = " << elemAccess << ";\n";
                    }
                } else {
                    std::string selfArg = iterPtr;
                    if (rfi.atFn && !rfi.atFn->params.empty() && rfi.atFn->params[0].type && rfi.atFn->params[0].type->isObject()) {
                        selfArg = emitObjectPtrCast(iterPtr, rfi.iterType->obj, rfi.atFn->params[0].type->obj, true);
                    }
                    out_ << elemC << " " << rfi.varCName << " = " << rfi.atFn->cName << "(" << selfArg << ", (int32_t)" << idxVar << ");\n";
                }
                localScopes_.back().push_back(std::move(lv));

                if (fi->body && fi->body->kind == Stmt::Kind::Block) {
                    for (const auto& s : std::static_pointer_cast<BlockStmt>(fi->body)->stmts) {
                        emitStmt(s, curFunc);
                    }
                } else if (fi->body) {
                    emitStmt(fi->body, curFunc);
                }

                popLocalScope(true);
                --indent_;
                emitIndent();
                out_ << "}\n";

                popLocalScope(true);
                --indent_;
                emitIndent();
                out_ << "}\n";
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
        case Stmt::Kind::InlineC: {
            auto ic = std::static_pointer_cast<InlineCStmt>(stmt);
            emitIndent();
            out_ << "{ " << ic->code << " }\n";
            break;
        }
        case Stmt::Kind::InlineAsm: {
            auto ia = std::static_pointer_cast<InlineAsmStmt>(stmt);
            emitIndent();
            out_ << "__asm__ volatile (" << ia->code << ");\n";
            break;
        }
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

    if (sym.type->isNone()) {
        emitIndent();
        out_ << "YvplNone " << sym.cName << " = YVPL_NONE;\n";
    } else if (sym.type->isOptional()) {
        lv.needsCleanup = sym.type->optIsHeap;
        emitIndent();
        out_ << cTypeName(sym.type) << " " << sym.cName << " = ";
        if (!decl->init) {
            out_ << emitDefaultConst(sym.type, {});
        } else {
            auto itT = sema_.exprTypes.find(decl->init.get());
            TypePtr initT = (itT != sema_.exprTypes.end()) ? itT->second : nullptr;
            if (initT && initT->isNone()) {
                out_ << emitDefaultConst(sym.type, {});
            } else if (sym.type->optIsHeap && sym.type->optInner && sym.type->optInner->isObject()) {
                std::string oid = std::to_string(sym.type->optInner->obj->id);
                if (initT && initT->isOptional()) {
                    if (decl->init->kind == Expr::Kind::Take) {
                        auto te = std::static_pointer_cast<TakeExpr>(decl->init);
                        out_ << "yvpl_box_take_" << oid << "(&(" << emitExpr(te->operand, curFunc) << "))";
                    } else {
                        out_ << "yvpl_box_copy_" << oid << "(" << emitExpr(decl->init, curFunc) << ")";
                    }
                } else {
                    out_ << "yvpl_box_new_" << oid << "(" << emitExpr(decl->init, curFunc) << ")";
                }
            } else {
                // Stack optional scalar (`int?`, `double?`, ...)
                if (initT && initT->isOptional()) {
                    out_ << emitExpr(decl->init, curFunc);
                } else {
                    out_ << "(" << cTypeName(sym.type) << "){ .has = true, .val = " << emitExpr(decl->init, curFunc) << " }";
                }
            }
        }
        out_ << ";\n";
    } else if (sym.type->isScalar()) {
        emitIndent();
        out_ << cTypeName(sym.type) << " " << sym.cName << " = ";
        if (decl->init) {
            auto itT = sema_.exprTypes.find(decl->init.get());
            if (itT != sema_.exprTypes.end() && itT->second && itT->second->isOptional()) {
                std::string o = emitExpr(decl->init, curFunc);
                out_ << "(yvpl_unwrap_check((" << o << ").has, " << decl->loc.line << "), (" << o << ").val)";
            } else {
                out_ << emitExpr(decl->init, curFunc);
            }
        } else {
            out_ << emitDefaultConst(sym.type, sym.constVal);
        }
        out_ << ";\n";
    } else if (sym.type->isDynObject()) {
        lv.needsCleanup = true;
        emitIndent();
        if (decl->init && decl->init->kind != Expr::Kind::Patch) {
            out_ << "YvplDynObj " << sym.cName << " = " << emitExpr(decl->init, curFunc) << ";\n";
        } else if (sema_.runtimeCloneSource.count(decl.get())) {
            out_ << "YvplDynObj " << sym.cName << " = yvpl_dyn_copy(&" << sema_.runtimeCloneSource.at(decl.get()) << ");\n";
            if (decl->init && decl->init->kind == Expr::Kind::Patch) {
                auto pe = std::static_pointer_cast<PatchExpr>(decl->init);
                for (const auto& item : pe->items) {
                    if (item.kind == PatchItem::Kind::Remove) {
                        emitIndent();
                        out_ << "yvpl_dyn_remove(&" << sym.cName << ", \"" << item.name << "\");\n";
                    } else if (item.kind == PatchItem::Kind::Field && item.value) {
                        auto vt = sema_.exprTypes.find(item.value.get());
                        bool isDbl = (vt != sema_.exprTypes.end() && vt->second && vt->second->isScalar() && vt->second->scalar == ScalarKind::Double);
                        emitIndent();
                        if (isDbl) {
                            out_ << "yvpl_dyn_set_f64(&" << sym.cName << ", \"" << item.name << "\", " << emitExpr(item.value, curFunc) << ");\n";
                        } else {
                            out_ << "yvpl_dyn_set_i32(&" << sym.cName << ", \"" << item.name << "\", " << emitExpr(item.value, curFunc) << ");\n";
                        }
                    }
                }
            }
        } else {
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
            if (decl->init && decl->init->kind == Expr::Kind::Patch) {
                auto pe = std::static_pointer_cast<PatchExpr>(decl->init);
                for (const auto& item : pe->items) {
                    if (item.kind == PatchItem::Kind::Field && item.value) {
                        auto vt = sema_.exprTypes.find(item.value.get());
                        bool isDbl = (vt != sema_.exprTypes.end() && vt->second && vt->second->isScalar() && vt->second->scalar == ScalarKind::Double);
                        emitIndent();
                        if (isDbl) {
                            out_ << "yvpl_dyn_set_f64(&" << sym.cName << ", \"" << item.name << "\", " << emitExpr(item.value, curFunc) << ");\n";
                        } else {
                            out_ << "yvpl_dyn_set_i32(&" << sym.cName << ", \"" << item.name << "\", " << emitExpr(item.value, curFunc) << ");\n";
                        }
                    }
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
            if (sema_.runtimeCloneSource.count(decl.get())) {
                out_ << "yvpl_copy_obj_" << sym.type->obj->id << "(&" << sema_.runtimeCloneSource.at(decl.get()) << ");\n";
            } else {
                out_ << "yvpl_init_obj_" << sym.type->obj->id << "();\n";
            }
            auto pe = std::static_pointer_cast<PatchExpr>(decl->init);
            for (const auto& item : pe->items) {
                if (item.kind == PatchItem::Kind::Field && item.value) {
                    emitIndent();
                    const auto* fi = sym.type->obj->findField(item.name);
                    auto vtIt = sema_.exprTypes.find(item.value.get());
                    TypePtr vt = (vtIt != sema_.exprTypes.end()) ? vtIt->second : nullptr;
                    if (fi && fi->type && fi->type->isOptional()) {
                        if (vt && vt->isNone()) {
                            out_ << sym.cName << "." << item.name << " = " << emitDefaultConst(fi->type, {}) << ";\n";
                        } else if (fi->type->optIsHeap && fi->type->optInner && fi->type->optInner->isObject()) {
                            std::string oid = std::to_string(fi->type->optInner->obj->id);
                            if (vt && vt->isOptional()) {
                                if (item.value->kind == Expr::Kind::Take) {
                                    auto te = std::static_pointer_cast<TakeExpr>(item.value);
                                    out_ << sym.cName << "." << item.name << " = yvpl_box_take_" << oid << "(&(" << emitExpr(te->operand, curFunc) << "));\n";
                                } else {
                                    out_ << sym.cName << "." << item.name << " = yvpl_box_copy_" << oid << "(" << emitExpr(item.value, curFunc) << ");\n";
                                }
                            } else {
                                out_ << sym.cName << "." << item.name << " = yvpl_box_new_" << oid << "(" << emitExpr(item.value, curFunc) << ");\n";
                            }
                        } else {
                            if (vt && vt->isOptional()) out_ << sym.cName << "." << item.name << " = " << emitExpr(item.value, curFunc) << ";\n";
                            else out_ << sym.cName << "." << item.name << " = (" << cTypeName(fi->type) << "){ .has = true, .val = " << emitExpr(item.value, curFunc) << " };\n";
                        }
                    } else {
                        out_ << sym.cName << "." << item.name << " = " << emitExpr(item.value, curFunc) << ";\n";
                    }
                }
            }
        } else if (decl->init) {
            auto itT = sema_.exprTypes.find(decl->init.get());
            if (itT != sema_.exprTypes.end() && itT->second && itT->second->isOptional()) {
                std::string oid = std::to_string(sym.type->obj->id);
                if (decl->init->kind == Expr::Kind::Take) {
                    auto te = std::static_pointer_cast<TakeExpr>(decl->init);
                    out_ << "yvpl_box_unwrap_take_" << oid << "(&(" << emitExpr(te->operand, curFunc) << "), " << decl->loc.line << ");\n";
                } else {
                    out_ << "yvpl_box_unwrap_copy_" << oid << "(" << emitExpr(decl->init, curFunc) << ", " << decl->loc.line << ");\n";
                }
            } else if (decl->init->kind == Expr::Kind::Take || decl->init->kind == Expr::Kind::Patch ||
                       decl->init->kind == Expr::Kind::Call || decl->init->kind == Expr::Kind::Binary) {
                out_ << emitExpr(decl->init, curFunc) << ";\n";
            } else if (sym.type->obj && sym.type->obj->hasDynamicResources()) {
                out_ << "yvpl_copy_obj_" << sym.type->obj->id << "(&(" << emitExpr(decl->init, curFunc) << "));\n";
            } else {
                out_ << emitExpr(decl->init, curFunc) << ";\n";
            }
        } else {
            if (sema_.runtimeCloneSource.count(decl.get())) {
                out_ << "yvpl_copy_obj_" << sym.type->obj->id << "(&" << sema_.runtimeCloneSource.at(decl.get()) << ");\n";
            } else {
                out_ << "yvpl_init_obj_" << sym.type->obj->id << "();\n";
            }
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

    // Issue 2 fix: `PassMode::Take` parameter moves & zeroes caller's lvalue in O(1)
    if (param.mode == PassMode::Take && arg->kind != Expr::Kind::Take) {
        bool isLValue = (arg->kind == Expr::Kind::Ident || arg->kind == Expr::Kind::Member || arg->kind == Expr::Kind::Index);
        if (isLValue && param.type) {
            std::string opnd = emitExpr(arg, curFunc);
            if (param.type->isObject() && param.type->obj) {
                return "yvpl_take_obj_" + std::to_string(param.type->obj->id) + "(&(" + opnd + "))";
            }
            if (param.type->isArray() && param.type->arr && !param.type->arr->hasStaticLen) {
                return "yvpl_array_take(&(" + opnd + "))";
            }
            if (param.type->isOptional() && param.type->optIsHeap && param.type->optInner && param.type->optInner->isObject()) {
                return "yvpl_box_take_" + std::to_string(param.type->optInner->obj->id) + "(&(" + opnd + "))";
            }
            if (param.type->isDynObject()) {
                return "yvpl_dyn_take(&(" + opnd + "))";
            }
        }
    }

    if (param.type && param.type->isOptional()) {
        if (argT && argT->isNone()) return emitDefaultConst(param.type, {});
        if (param.type->optIsHeap && param.type->optInner && param.type->optInner->isObject()) {
            std::string oid = std::to_string(param.type->optInner->obj->id);
            if (argT && argT->isOptional()) {
                if (arg->kind == Expr::Kind::Take) {
                    auto te = std::static_pointer_cast<TakeExpr>(arg);
                    return "yvpl_box_take_" + oid + "(&(" + emitExpr(te->operand, curFunc) + "))";
                }
                return emitExpr(arg, curFunc);
            }
            if (param.mode == PassMode::In && (arg->kind == Expr::Kind::Ident || arg->kind == Expr::Kind::Member)) {
                return "&(" + emitExpr(arg, curFunc) + ")";
            }
            return "yvpl_box_new_" + oid + "(" + emitExpr(arg, curFunc) + ")";
        } else {
            if (argT && argT->isOptional()) return emitExpr(arg, curFunc);
            return "(" + cTypeName(param.type) + "){ .has = true, .val = " + emitExpr(arg, curFunc) + " }";
        }
    }

    if (argT && argT->isOptional() && param.type && !param.type->isOptional()) {
        if (!argT->optIsHeap) {
            std::string o = emitExpr(arg, curFunc);
            return "(yvpl_unwrap_check((" + o + ").has, " + std::to_string(arg->loc.line) + "), (" + o + ").val)";
        }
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
        case Expr::Kind::NoneLit:
            return "YVPL_NONE";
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
            auto cvIt = sema_.exprConstVals.find(be.get());
            if (cvIt != sema_.exprConstVals.end() && cvIt->second.isInt()) {
                return cvIt->second.asInt() != 0 ? "true" : "false";
            }
            // Optional == none / != none comparisons
            if (be->op == BinaryOp::Eq || be->op == BinaryOp::Neq) {
                auto ltIt = sema_.exprTypes.find(be->lhs.get());
                auto rtIt = sema_.exprTypes.find(be->rhs.get());
                TypePtr lt = (ltIt != sema_.exprTypes.end()) ? ltIt->second : nullptr;
                TypePtr rt = (rtIt != sema_.exprTypes.end()) ? rtIt->second : nullptr;
                bool lOpt = (lt && lt->isOptional());
                bool rOpt = (rt && rt->isOptional());
                bool lNone = (lt && lt->isNone());
                bool rNone = (rt && rt->isNone());
                if ((lOpt && rNone) || (rOpt && lNone)) {
                    ExprPtr optE = lOpt ? be->lhs : be->rhs;
                    TypePtr optT = lOpt ? lt : rt;
                    std::string o = emitExpr(optE, curFunc);
                    if (optT->optIsHeap) {
                        return (be->op == BinaryOp::Eq) ? ("((" + o + ") == NULL)") : ("((" + o + ") != NULL)");
                    }
                    return (be->op == BinaryOp::Eq) ? ("(!(" + o + ").has)") : ("((" + o + ").has)");
                }
                if (lNone && rNone) {
                    return (be->op == BinaryOp::Eq) ? "true" : "false";
                }
            }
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
            bool isLValue = (te->operand->kind == Expr::Kind::Ident ||
                             te->operand->kind == Expr::Kind::Member ||
                             te->operand->kind == Expr::Kind::Index);
            if (!isLValue || !ot) {
                return emitExpr(te->operand, curFunc);
            }
            std::string opnd = emitExpr(te->operand, curFunc);
            if (ot->isScalar()) {
                switch (ot->scalar) {
                    case ScalarKind::Int:    return "yvpl_take_i32(&(" + opnd + "))";
                    case ScalarKind::Long:   return "yvpl_take_i64(&(" + opnd + "))";
                    case ScalarKind::Double: return "yvpl_take_f64(&(" + opnd + "))";
                    case ScalarKind::Bool:   return "yvpl_take_bool(&(" + opnd + "))";
                    case ScalarKind::Char:   return "yvpl_take_char(&(" + opnd + "))";
                    case ScalarKind::String: return "yvpl_take_cstr(&(" + opnd + "))";
                    default: return opnd;
                }
            }
            if (ot->isOptional()) {
                if (ot->optIsHeap && ot->optInner && ot->optInner->isObject()) {
                    return "yvpl_box_take_" + std::to_string(ot->optInner->obj->id) + "(&(" + opnd + "))";
                }
                if (ot->optInner && ot->optInner->isScalar()) {
                    switch (ot->optInner->scalar) {
                        case ScalarKind::Int:    return "yvpl_take_opt_i32(&(" + opnd + "))";
                        case ScalarKind::Long:   return "yvpl_take_opt_i64(&(" + opnd + "))";
                        case ScalarKind::Double: return "yvpl_take_opt_f64(&(" + opnd + "))";
                        case ScalarKind::Bool:   return "yvpl_take_opt_bool(&(" + opnd + "))";
                        case ScalarKind::Char:   return "yvpl_take_opt_char(&(" + opnd + "))";
                        case ScalarKind::String: return "yvpl_take_opt_cstr(&(" + opnd + "))";
                        default: return opnd;
                    }
                }
            }
            if (ot->isObject() && ot->obj) {
                return "yvpl_take_obj_" + std::to_string(ot->obj->id) + "(&(" + opnd + "))";
            }
            if (ot->isArray() && ot->arr) {
                if (ot->arr->hasStaticLen) {
                    return "yvpl_take_arr_" + std::to_string(ot->arr->id) + "(&(" + opnd + "))";
                }
                return "yvpl_array_take(&(" + opnd + "))";
            }
            if (ot->isDynObject()) {
                return "yvpl_dyn_take(&(" + opnd + "))";
            }
            return opnd;
        }
        case Expr::Kind::Assign: {
            auto ae = std::static_pointer_cast<AssignExpr>(expr);
            // Compound index assignment: `vec[i] += val` via `operator[]` + `operator[]=`
            auto idxCompIt = sema_.indexCompoundOp.find(ae.get());
            if (idxCompIt != sema_.indexCompoundOp.end() && ae->target->kind == Expr::Kind::Index) {
                auto ie = std::static_pointer_cast<IndexExpr>(ae->target);
                auto getFn = idxCompIt->second.first;
                auto setFn = idxCompIt->second.second;
                const char* binOp = "+";
                switch (ae->op) {
                    case AssignOp::AddAssign: binOp = "+"; break;
                    case AssignOp::SubAssign: binOp = "-"; break;
                    case AssignOp::MulAssign: binOp = "*"; break;
                    case AssignOp::DivAssign: binOp = "/"; break;
                    case AssignOp::ModAssign: binOp = "%"; break;
                    case AssignOp::BitAndAssign: binOp = "&"; break;
                    case AssignOp::BitOrAssign: binOp = "|"; break;
                    case AssignOp::BitXorAssign: binOp = "^"; break;
                    case AssignOp::ShlAssign: binOp = "<<"; break;
                    case AssignOp::ShrAssign: binOp = ">>"; break;
                    default: binOp = "+"; break;
                }
                std::string idxStr = emitArgForParam(ie->index, getFn->params[1], curFunc);
                std::string curVal = getFn->cName + "(" + emitArgForParam(ie->object, getFn->params[0], curFunc) + ", " + idxStr + ")";
                std::string newVal = "(" + curVal + " " + binOp + " " + emitExpr(ae->value, curFunc) + ")";
                return setFn->cName + "(" + emitArgForParam(ie->object, setFn->params[0], curFunc) + ", " + idxStr + ", " + newVal + ")";
            }

            // Dynamic object member assignment / compound assignment: `dyn.x = 5;` / `dyn.x += 5;`
            if (ae->target && ae->target->kind == Expr::Kind::Member) {
                auto me = std::static_pointer_cast<MemberExpr>(ae->target);
                if (sema_.isDynObjMember.count(me.get())) {
                    std::string objStr = emitExpr(me->object, curFunc);
                    auto ltIt = sema_.exprTypes.find(me.get());
                    bool isDbl = (ltIt != sema_.exprTypes.end() && ltIt->second && ltIt->second->isScalar() && ltIt->second->scalar == ScalarKind::Double);
                    std::string setter = isDbl ? "yvpl_dyn_set_f64" : "yvpl_dyn_set_i32";
                    std::string getter = isDbl ? "yvpl_dyn_get_f64" : "yvpl_dyn_get_i32";
                    std::string rhs = emitExpr(ae->value, curFunc);
                    if (ae->op == AssignOp::Assign) {
                        return setter + "(&(" + objStr + "), \"" + me->member + "\", " + rhs + ")";
                    }
                    const char* binOp = "+";
                    switch (ae->op) {
                        case AssignOp::AddAssign: binOp = "+"; break;
                        case AssignOp::SubAssign: binOp = "-"; break;
                        case AssignOp::MulAssign: binOp = "*"; break;
                        case AssignOp::DivAssign: binOp = "/"; break;
                        case AssignOp::ModAssign: binOp = "%"; break;
                        case AssignOp::BitAndAssign: binOp = "&"; break;
                        case AssignOp::BitOrAssign: binOp = "|"; break;
                        case AssignOp::BitXorAssign: binOp = "^"; break;
                        case AssignOp::ShlAssign: binOp = "<<"; break;
                        case AssignOp::ShrAssign: binOp = ">>"; break;
                        default: binOp = "+"; break;
                    }
                    return setter + "(&(" + objStr + "), \"" + me->member + "\", (" + getter + "(&(" + objStr + "), \"" + me->member + "\") " + binOp + " " + rhs + "))";
                }
            }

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

            // Optional target assignment (`opt = none;`, `opt = val;`, `opt = take other;`)
            auto optLt = sema_.exprTypes.find(ae->target.get());
            if (optLt != sema_.exprTypes.end() && optLt->second && optLt->second->isOptional()) {
                TypePtr lt = optLt->second;
                auto rtIt = sema_.exprTypes.find(ae->value.get());
                TypePtr rt = (rtIt != sema_.exprTypes.end()) ? rtIt->second : nullptr;
                std::string dst = emitExpr(ae->target, curFunc);
                if (lt->optIsHeap && lt->optInner && lt->optInner->isObject()) {
                    std::string oid = std::to_string(lt->optInner->obj->id);
                    if (rt && rt->isNone()) {
                        return "yvpl_box_free_" + oid + "(&(" + dst + "))";
                    }
                    std::string rhs;
                    if (rt && rt->isOptional()) {
                        if (ae->value->kind == Expr::Kind::Take) {
                            auto te = std::static_pointer_cast<TakeExpr>(ae->value);
                            rhs = "yvpl_box_take_" + oid + "(&(" + emitExpr(te->operand, curFunc) + "))";
                        } else {
                            rhs = "yvpl_box_copy_" + oid + "(" + emitExpr(ae->value, curFunc) + ")";
                        }
                    } else {
                        rhs = "yvpl_box_new_" + oid + "(" + emitExpr(ae->value, curFunc) + ")";
                    }
                    return "(yvpl_box_free_" + oid + "(&(" + dst + ")), (" + dst + ") = " + rhs + ")";
                } else {
                    if (rt && rt->isNone()) {
                        return "(" + dst + " = (" + cTypeName(lt) + "){ .has = false })";
                    }
                    if (rt && rt->isOptional()) {
                        return "(" + dst + " = " + emitExpr(ae->value, curFunc) + ")";
                    }
                    return "(" + dst + " = (" + cTypeName(lt) + "){ .has = true, .val = " + emitExpr(ae->value, curFunc) + " })";
                }
            }

            // Unwrap assignment: `Node head = take head.next;` or `head = take head.next;` or `int v = opt;`
            if (optLt != sema_.exprTypes.end() && optLt->second && !optLt->second->isOptional()) {
                auto rtIt = sema_.exprTypes.find(ae->value.get());
                TypePtr rt = (rtIt != sema_.exprTypes.end()) ? rtIt->second : nullptr;
                if (rt && rt->isOptional()) {
                    std::string dst = emitExpr(ae->target, curFunc);
                    if (rt->optIsHeap && rt->optInner && rt->optInner->isObject()) {
                        std::string oid = std::to_string(rt->optInner->obj->id);
                        std::string rhs;
                        if (ae->value->kind == Expr::Kind::Take) {
                            auto te = std::static_pointer_cast<TakeExpr>(ae->value);
                            rhs = "yvpl_box_unwrap_take_" + oid + "(&(" + emitExpr(te->operand, curFunc) + "), " + std::to_string(ae->loc.line) + ")";
                        } else {
                            rhs = "yvpl_box_unwrap_copy_" + oid + "(" + emitExpr(ae->value, curFunc) + ", " + std::to_string(ae->loc.line) + ")";
                        }
                        return "(" + dst + " = " + rhs + ")";
                    } else {
                        std::string o = emitExpr(ae->value, curFunc);
                        return "(" + dst + " = (yvpl_unwrap_check((" + o + ").has, " + std::to_string(ae->loc.line) + "), (" + o + ").val))";
                    }
                }
            }

            // Tier 3 heap array assignment (move vs copy)
            auto lt = sema_.exprTypes.find(ae->target.get());
            if (lt != sema_.exprTypes.end() && lt->second && lt->second->isArray() && lt->second->arr && !lt->second->arr->hasStaticLen) {
                std::string dst = emitExpr(ae->target, curFunc);
                std::string src = emitExpr(ae->value, curFunc);
                if (ae->value->kind == Expr::Kind::Take || ae->value->kind == Expr::Kind::Patch) {
                    return "yvpl_array_assign_move(&(" + dst + "), " + src + ")";
                }
                return "yvpl_array_assign_copy(&(" + dst + "), " + src + ")";
            }

            // Object patch reassignment: `p = { x: 0, y: 0 };` or `head = Node { val: 20, next: take head };`
            if (lt != sema_.exprTypes.end() && lt->second && lt->second->isObject() && ae->value->kind == Expr::Kind::Patch) {
                auto pe = std::static_pointer_cast<PatchExpr>(ae->value);
                if (!pe->baseProtos.empty()) {
                    return "(" + emitExpr(ae->target, curFunc) + " = " + emitExpr(ae->value, curFunc) + ")";
                }
                auto obj = lt->second->obj;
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
                case AssignOp::BitAndAssign: op = "&="; break;
                case AssignOp::BitOrAssign: op = "|="; break;
                case AssignOp::BitXorAssign: op = "^="; break;
                case AssignOp::ShlAssign: op = "<<="; break;
                case AssignOp::ShrAssign: op = ">>="; break;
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
                    if (lv->type && lv->type->isOptional() && lv->type->optIsHeap && lv->type->optInner && lv->type->optInner->isObject()) {
                        std::string oid = std::to_string(lv->type->optInner->obj->id);
                        std::string ptr = lv->isPointer ? ("(*" + oname + ")") : oname;
                        return "((YvplObj_" + oid + "*)yvpl_unwrap_ptr(" + ptr + ", " + std::to_string(me->loc.line) + "))->" + me->member;
                    }
                    if (lv->isPointer) return oname + "->" + me->member;
                }
            }
            auto objTIt = sema_.exprTypes.find(me->object.get());
            if (objTIt != sema_.exprTypes.end() && objTIt->second && objTIt->second->isOptional() &&
                objTIt->second->optIsHeap && objTIt->second->optInner && objTIt->second->optInner->isObject()) {
                std::string oid = std::to_string(objTIt->second->optInner->obj->id);
                return "((YvplObj_" + oid + "*)yvpl_unwrap_ptr(" + emitExpr(me->object, curFunc) + ", " + std::to_string(me->loc.line) + "))->" + me->member;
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
        case Expr::Kind::Func: {
            auto it = sema_.exprTypes.find(expr.get());
            if (it != sema_.exprTypes.end() && it->second && it->second->isFunc() && it->second->fn) {
                return it->second->fn->cName;
            }
            return "NULL";
        }
        case Expr::Kind::Patch: {
            auto pe = std::static_pointer_cast<PatchExpr>(expr);
            auto it = sema_.exprTypes.find(expr.get());
            if (it != sema_.exprTypes.end() && it->second && it->second->isArray() && it->second->arr) {
                auto arr = it->second->arr;
                std::string elemC = cTypeName(arr->elemType);
                std::string lenC = arr->lenExpr ? emitExpr(arr->lenExpr, curFunc) : std::to_string(arr->staticLen);
                return "yvpl_array_alloc(" + lenC + ", sizeof(" + elemC + "))";
            }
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
                    if (overrideVal) {
                        auto vtIt = sema_.exprTypes.find(overrideVal.get());
                        TypePtr vt = (vtIt != sema_.exprTypes.end()) ? vtIt->second : nullptr;
                        if (f.type && f.type->isOptional()) {
                            if (vt && vt->isNone()) {
                                ss << emitDefaultConst(f.type, {});
                            } else if (f.type->optIsHeap && f.type->optInner && f.type->optInner->isObject()) {
                                std::string oid = std::to_string(f.type->optInner->obj->id);
                                if (vt && vt->isOptional()) {
                                    if (overrideVal->kind == Expr::Kind::Take) {
                                        auto te = std::static_pointer_cast<TakeExpr>(overrideVal);
                                        ss << "yvpl_box_take_" << oid << "(&(" << emitExpr(te->operand, curFunc) << "))";
                                    } else {
                                        ss << "yvpl_box_copy_" << oid << "(" << emitExpr(overrideVal, curFunc) << ")";
                                    }
                                } else {
                                    ss << "yvpl_box_new_" << oid << "(" << emitExpr(overrideVal, curFunc) << ")";
                                }
                            } else {
                                if (vt && vt->isOptional()) ss << emitExpr(overrideVal, curFunc);
                                else ss << "(" << cTypeName(f.type) << "){ .has = true, .val = " << emitExpr(overrideVal, curFunc) << " }";
                            }
                        } else {
                            ss << emitExpr(overrideVal, curFunc);
                        }
                    } else {
                        ss << emitDefaultConst(f.type, f.defaultVal);
                    }
                    first = false;
                }
                ss << " }";
                return ss.str();
            }
            return "0";
        }
        case Expr::Kind::ArrayLit: {
            auto al = std::static_pointer_cast<ArrayLitExpr>(expr);
            auto it = sema_.exprTypes.find(expr.get());
            if (it != sema_.exprTypes.end() && it->second && it->second->isArray() && it->second->arr && it->second->arr->hasStaticLen) {
                std::ostringstream ss;
                ss << "(" << cTypeName(it->second) << "){ { ";
                for (size_t i = 0; i < al->elements.size(); ++i) {
                    if (i > 0) ss << ", ";
                    ss << emitExpr(al->elements[i], curFunc);
                }
                ss << " } }";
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
