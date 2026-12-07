#include "sema.hpp"
#include <algorithm>
#include <iostream>
#include <unordered_set>

namespace yvpl {

Sema::Sema(DiagnosticEngine& diag) : diag_(diag) {
    pushScope(); // global scope

    // Register built-in `const` root scalar primitives
    auto addScalar = [&](const std::string& name, ScalarKind sk, ConstVal def) {
        VarSymbol sym;
        sym.name = name;
        sym.cName = name;
        sym.type = Type::makeScalar(sk, def);
        sym.isConst = true;
        sym.isFixed = true;
        sym.isPrototypeOnly = true;
        sym.constVal.data = sym.type;
        declareVar(std::move(sym));
    };

    ConstVal zeroInt; zeroInt.data = int64_t(0);
    ConstVal zeroDbl; zeroDbl.data = double(0.0);
    addScalar("int", ScalarKind::Int, zeroInt);
    addScalar("long", ScalarKind::Long, zeroInt);
    addScalar("char", ScalarKind::Char, zeroInt);
    addScalar("double", ScalarKind::Double, zeroDbl);
    addScalar("bool", ScalarKind::Bool, zeroInt);
    ConstVal emptyStr; emptyStr.data = std::string("");
    addScalar("cstr", ScalarKind::String, emptyStr);

    // Register built-in `const` root structural primitives
    auto addRoot = [&](const std::string& name, Type::Kind tk) {
        VarSymbol sym;
        sym.name = name;
        sym.cName = name;
        sym.type = Type::makeRoot(tk);
        sym.isConst = true;
        sym.isFixed = true;
        sym.isPrototypeOnly = true;
        sym.constVal.data = sym.type;
        declareVar(std::move(sym));
    };
    addRoot("object", Type::Kind::RootObject);
    addRoot("array", Type::Kind::RootArray);
    addRoot("func", Type::Kind::RootFunc);
    addRoot("stmt", Type::Kind::RootStmt);
    addRoot("scalar", Type::Kind::ConstraintScalar);
    addRoot("structural", Type::Kind::ConstraintStructural);

    // Register 3rd fundamental category: `none` (neither scalar nor structural)
    {
        VarSymbol nsym;
        nsym.name = "none";
        nsym.cName = "none";
        nsym.type = Type::makeNone();
        nsym.isConst = true;
        nsym.isFixed = true;
        nsym.isPrototypeOnly = true;
        nsym.constVal.data = nsym.type;
        declareVar(std::move(nsym));
    }
}

void Sema::pushScope() {
    scopes_.emplace_back();
}

void Sema::popScope() {
    if (!scopes_.empty()) scopes_.pop_back();
}

VarSymbol* Sema::lookupVar(const std::string& name) {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        auto found = it->vars.find(name);
        if (found != it->vars.end()) return &found->second;
    }
    return nullptr;
}

VarSymbol& Sema::declareVar(VarSymbol sym) {
    auto& s = scopes_.back().vars[sym.name];
    s = std::move(sym);
    return s;
}

ObjectProtoPtr Sema::registerObject(ObjectProtoPtr obj) {
    if (obj->id == 0) {
        obj->id = nextObjId_++;
        if (obj->name.empty()) obj->name = "AnonObj_" + std::to_string(obj->id);
        info_.allObjects.push_back(obj);
    }
    return obj;
}

ArrayProtoPtr Sema::registerArray(ArrayProtoPtr arr) {
    if (arr->id == 0) {
        arr->id = nextArrId_++;
        if (arr->name.empty()) arr->name = "Arr_" + std::to_string(arr->id);
        info_.allArrays.push_back(arr);
    }
    return arr;
}

FuncProtoPtr Sema::registerFunc(FuncProtoPtr fn) {
    if (fn->id == 0) {
        fn->id = nextFuncId_++;
        if (fn->name.empty()) fn->name = "anon_fn_" + std::to_string(fn->id);
        if (fn->cName.empty()) {
            if (fn->ownerObj) {
                fn->cName = "yvpl_m_" + fn->ownerObj->name + "_" + fn->name + "_" + std::to_string(fn->id);
            } else {
                fn->cName = "yvpl_fn_" + fn->name + "_" + std::to_string(fn->id);
            }
        }
        info_.allFuncs.push_back(fn);
    }
    return fn;
}

bool Sema::analyze(Program& prog) {
    analyzeTopLevel(prog);
    // Analyze all registered non-generic concrete functions
    for (size_t i = 0; i < info_.allFuncs.size(); ++i) {
        auto fn = info_.allFuncs[i];
        if (!fn->isGenericMeta) {
            analyzeFuncBody(fn);
        }
    }
    return !diag_.hasErrors();
}

void Sema::analyzeTopLevel(Program& prog) {
    for (const auto& stmt : prog.topLevel) {
        if (stmt->kind == Stmt::Kind::Decl) {
            auto decl = std::static_pointer_cast<DeclStmt>(stmt);
            analyzeDeclStmt(decl, nullptr, true);
        } else if (stmt->kind == Stmt::Kind::DeclGroup) {
            auto grp = std::static_pointer_cast<DeclGroupStmt>(stmt);
            for (const auto& d : grp->decls) analyzeDeclStmt(d, nullptr, true);
        } else {
            diag_.error(stmt->loc, "only declarations are allowed at top level");
        }
    }
    if (auto* mainSym = lookupVar("main")) {
        if (mainSym->type && mainSym->type->isFunc()) {
            info_.mainFunc = mainSym->type->fn;
        }
    }
}

static void scanExprForConditionalTake(const ExprPtr& e, std::unordered_map<std::string, bool>& dynObjVars) {
    if (!e) return;
    switch (e->kind) {
        case Expr::Kind::Take: {
            auto te = std::static_pointer_cast<TakeExpr>(e);
            if (te->operand && te->operand->kind == Expr::Kind::Ident) {
                dynObjVars[std::static_pointer_cast<IdentExpr>(te->operand)->name] = true;
            }
            break;
        }
        case Expr::Kind::Assign: {
            auto a = std::static_pointer_cast<AssignExpr>(e);
            scanExprForConditionalTake(a->value, dynObjVars);
            break;
        }
        case Expr::Kind::Call: {
            auto c = std::static_pointer_cast<CallExpr>(e);
            for (const auto& a : c->args) scanExprForConditionalTake(a, dynObjVars);
            break;
        }
        case Expr::Kind::Patch: {
            auto p = std::static_pointer_cast<PatchExpr>(e);
            for (const auto& it : p->items) scanExprForConditionalTake(it.value, dynObjVars);
            break;
        }
        default: break;
    }
}

void Sema::scanForDynamicReassignments(const std::vector<StmtPtr>& stmts,
                                       std::unordered_map<std::string, bool>& dynObjVars,
                                       std::unordered_map<std::string, std::vector<std::string>>& dynFuncVars,
                                       bool inBranch) {
    for (const auto& st : stmts) {
        if (!st) continue;
        switch (st->kind) {
            case Stmt::Kind::Block:
                scanForDynamicReassignments(std::static_pointer_cast<BlockStmt>(st)->stmts, dynObjVars, dynFuncVars, inBranch);
                break;
            case Stmt::Kind::If: {
                auto ifs = std::static_pointer_cast<IfStmt>(st);
                if (ifs->thenBranch) scanForDynamicReassignments({ifs->thenBranch}, dynObjVars, dynFuncVars, true);
                if (ifs->elseBranch) scanForDynamicReassignments({ifs->elseBranch}, dynObjVars, dynFuncVars, true);
                break;
            }
            case Stmt::Kind::While: {
                auto ws = std::static_pointer_cast<WhileStmt>(st);
                if (ws->body) scanForDynamicReassignments({ws->body}, dynObjVars, dynFuncVars, true);
                break;
            }
            case Stmt::Kind::For: {
                auto fs = std::static_pointer_cast<ForStmt>(st);
                if (fs->body) scanForDynamicReassignments({fs->body}, dynObjVars, dynFuncVars, true);
                break;
            }
            case Stmt::Kind::ForIn: {
                auto fi = std::static_pointer_cast<ForInStmt>(st);
                if (fi->body) scanForDynamicReassignments({fi->body}, dynObjVars, dynFuncVars, true);
                break;
            }
            case Stmt::Kind::Decl: {
                auto ds = std::static_pointer_cast<DeclStmt>(st);
                if (inBranch && ds->init) scanExprForConditionalTake(ds->init, dynObjVars);
                break;
            }
            case Stmt::Kind::Expr: {
                auto es = std::static_pointer_cast<ExprStmt>(st);
                if (inBranch && es->expr) scanExprForConditionalTake(es->expr, dynObjVars);
                if (es->expr && es->expr->kind == Expr::Kind::Assign) {
                    auto asgn = std::static_pointer_cast<AssignExpr>(es->expr);
                    if (asgn->target && asgn->target->kind == Expr::Kind::Ident) {
                        std::string vname = std::static_pointer_cast<IdentExpr>(asgn->target)->name;
                        if (asgn->value && asgn->value->kind == Expr::Kind::Patch) {
                            auto pe = std::static_pointer_cast<PatchExpr>(asgn->value);
                            // Check if it adds/removes fields (structural mutation at runtime!)
                            for (const auto& item : pe->items) {
                                if (item.kind == PatchItem::Kind::Remove || !item.protoNames.empty()) {
                                    dynObjVars[vname] = true;
                                }
                            }
                        } else if (asgn->value && asgn->value->kind == Expr::Kind::Ident) {
                            std::string rhsName = std::static_pointer_cast<IdentExpr>(asgn->value)->name;
                            dynFuncVars[vname].push_back(rhsName);
                        } else if (asgn->value && asgn->value->kind == Expr::Kind::Func) {
                            dynFuncVars[vname].push_back("__inline_patch__");
                        }
                    }
                }
                break;
            }
            default:
                break;
        }
    }
}

static bool isDerivedFrom(const ObjectProto* derived, const ObjectProto* ancestor) {
    if (!derived || !ancestor) return false;
    if (derived == ancestor) return true;
    for (const auto& anc : derived->ancestors) {
        if (isDerivedFrom(anc.get(), ancestor)) return true;
    }
    return false;
}

static bool canAccessField(const FieldInfo& fi, const FuncProtoPtr& curFunc) {
    if (fi.access == AccessLevel::Public) return true;
    if (!curFunc || !curFunc->ownerObj || !fi.ownerObj) return false;
    if (fi.access == AccessLevel::Private) {
        return curFunc->ownerObj.get() == fi.ownerObj;
    }
    // AccessLevel::Protected: accessible by declaring prototype and any prototype derived from it
    return isDerivedFrom(curFunc->ownerObj.get(), fi.ownerObj);
}

static const char* accessLabel(AccessLevel a) {
    return (a == AccessLevel::Protected) ? "protected" : "private";
}

ObjectProtoPtr Sema::composeObjects(const std::vector<ObjectProtoPtr>& bases, const std::string& name, const SourceLoc& loc) {
    auto res = std::make_shared<ObjectProto>();
    res->name = name;
    for (const auto& b : bases) {
        res->ancestors.push_back(b);
        for (const auto& f : b->fields) {
            FieldInfo copy = f;
            if (copy.isSelfTyped) {
                copy.type = Type::makeOptional(Type::makeObject(res));
            }
            if (auto* existing = res->findFieldMut(copy.name)) {
                *existing = std::move(copy); // right overrides left
            } else {
                res->fields.push_back(std::move(copy));
            }
        }
    }
    return res;
}

ObjectProtoPtr Sema::applyObjectPatch(const ObjectProtoPtr& base, const std::shared_ptr<PatchExpr>& patch,
                                      const std::string& name, bool /*isConstBinding*/) {
    auto res = std::make_shared<ObjectProto>();
    res->name = name;
    if (base) {
        res->fields = base->fields;
        for (auto& f : res->fields) {
            if (f.isSelfTyped) {
                f.type = Type::makeOptional(Type::makeObject(res));
            }
        }
        res->ancestors.push_back(base);
    }

    for (const auto& item : patch->items) {
        if (item.kind == PatchItem::Kind::Remove) {
            if (const auto* existing = res->findField(item.name)) {
                if (existing->access == AccessLevel::Private) {
                    diag_.error(item.loc, "cannot remove private field '" + item.name + "'");
                    continue;
                }
            }
            auto it = std::remove_if(res->fields.begin(), res->fields.end(),
                                     [&](const FieldInfo& f) { return f.name == item.name; });
            if (it == res->fields.end()) {
                diag_.error(item.loc, "cannot remove field '" + item.name + "': field does not exist in prototype");
            } else {
                res->fields.erase(it, res->fields.end());
            }
            continue;
        }

        // Field declaration or override
        if (item.protoNames.empty()) {
            // Override existing field value: `x: 10`
            auto* existing = res->findFieldMut(item.name);
            if (!existing) {
                diag_.error(item.loc, "field '" + item.name + "' does not exist in base prototype");
                continue;
            }
            if (existing->access == AccessLevel::Private) {
                diag_.error(item.loc, "cannot override private field '" + item.name + "'");
                continue;
            }
            if (item.value) {
                existing->defaultExpr = item.value;
                EvalContext ctx;
                existing->defaultVal = evalExprConst(item.value, ctx);
            }
            continue;
        }

        // New or re-typed field: resolve protoNames
        TypePtr fieldType;
        bool isSelfTypedField = false;
        if (item.protoNames.size() > 1) {
            std::vector<ObjectProtoPtr> subBases;
            for (const auto& pn : item.protoNames) {
                auto* sym = lookupVar(pn);
                if (!sym || !sym->type || !sym->type->isObject()) {
                    diag_.error(item.loc, "'" + pn + "' is not an object prototype");
                } else {
                    subBases.push_back(sym->type->obj);
                }
            }
            auto composed = registerObject(composeObjects(subBases, name + "_" + item.name, item.loc));
            fieldType = Type::makeObject(composed);
        } else {
            const std::string& pn = item.protoNames[0];
            if (!item.isOptional && (pn == name || pn == "self")) {
                // Issue 7 fix: clear error for infinite-size non-optional recursive field
                diag_.error(item.loc, "recursive field '" + item.name + "' has infinite size; use 'self? " + item.name + "' instead");
                continue;
            }
            if (item.isOptional && (pn == name || pn == "self")) {
                // Self-referential optional field: `Node? next` or `self? next`
                fieldType = Type::makeOptional(Type::makeObject(res));
                isSelfTypedField = (pn == "self");
            } else {
                auto* sym = lookupVar(pn);
                if (!sym || !sym->type) {
                    diag_.error(item.loc, "unknown prototype or type '" + pn + "'");
                    continue;
                }
                if (item.isOptional) {
                    fieldType = Type::makeOptional(sym->type);
                } else if (sym->type->kind == Type::Kind::RootFunc) {
                    if (item.value && item.value->kind == Expr::Kind::Func) {
                        auto fn = buildFuncProto(nullptr, std::static_pointer_cast<FuncExpr>(item.value), item.name, res);
                        fieldType = Type::makeFunc(fn);
                    } else {
                        fieldType = sym->type;
                    }
                } else if (sym->type->kind == Type::Kind::RootArray) {
                    if (item.value && item.value->kind == Expr::Kind::Patch) {
                        auto ap = buildArrayProto(nullptr, std::static_pointer_cast<PatchExpr>(item.value), name + "_" + item.name, nullptr);
                        fieldType = Type::makeArray(ap);
                    } else {
                        fieldType = sym->type;
                    }
                } else if (sym->type->kind == Type::Kind::RootObject) {
                    if (item.value && item.value->kind == Expr::Kind::Patch) {
                        auto sub = applyObjectPatch(nullptr, std::static_pointer_cast<PatchExpr>(item.value), name + "_" + item.name, item.isConst);
                        fieldType = Type::makeObject(registerObject(sub));
                    } else {
                        fieldType = sym->type;
                    }
                } else if (sym->type->isScalar() && item.value && item.value->kind == Expr::Kind::Patch) {
                    diag_.error(item.loc, "scalar primitive '" + pn + "' is atomic and cannot be structurally patched");
                    continue;
                } else {
                    fieldType = sym->type;
                }
            }
        }

        FieldInfo fi;
        fi.name = item.name;
        fi.type = fieldType;
        fi.isConst = item.isConst;
        fi.access = item.access;
        fi.isStaticMethod = (item.isConst && fieldType && fieldType->isFunc());
        fi.isSelfTyped = isSelfTypedField;
        fi.ownerObj = res.get();
        fi.defaultExpr = item.value;
        if (fieldType && fieldType->isFunc()) {
            fi.defaultVal.data = fieldType;
        } else if (item.value && item.value->kind != Expr::Kind::Patch) {
            EvalContext ctx;
            fi.defaultVal = evalExprConst(item.value, ctx);
        } else if (fieldType && fieldType->isScalar()) {
            fi.defaultVal = fieldType->scalarDefault;
        }

        if (auto* existing = res->findFieldMut(item.name)) {
            if (existing->access == AccessLevel::Private) {
                diag_.error(item.loc, "cannot override private field '" + item.name + "'");
                continue;
            }
            *existing = std::move(fi);
        } else {
            res->fields.push_back(std::move(fi));
        }
    }

    return res;
}

ArrayProtoPtr Sema::buildArrayProto(const ArrayProtoPtr& base, const std::shared_ptr<PatchExpr>& patch,
                                    const std::string& name, FuncProtoPtr curFunc) {
    auto res = std::make_shared<ArrayProto>();
    res->name = name;
    if (base) {
        res->elemType = base->elemType;
        res->hasStaticLen = base->hasStaticLen;
        res->staticLen = base->staticLen;
        res->lenExpr = base->lenExpr;
    }

    if (patch) {
        for (const auto& item : patch->items) {
            if (item.name == "type" && item.value) {
                if (item.value->kind == Expr::Kind::Ident) {
                    std::string tn = std::static_pointer_cast<IdentExpr>(item.value)->name;
                    auto* sym = lookupVar(tn);
                    if (sym && sym->type) {
                        if (sym->constVal.isType()) {
                            res->elemType = sym->constVal.asType();
                        } else {
                            res->elemType = sym->type;
                        }
                    } else {
                        diag_.error(item.loc, "unknown element type '" + tn + "' for array");
                    }
                }
            } else if (item.name == "len" && item.value) {
                res->lenExpr = item.value;
                EvalContext ctx;
                ConstVal lenVal = evalExprConst(item.value, ctx);
                if (lenVal.isInt() && !ctx.aborted && lenVal.asInt() > 0) {
                    res->hasStaticLen = true;
                    res->staticLen = lenVal.asInt();
                } else {
                    res->hasStaticLen = false;
                    res->staticLen = 0;
                    if (curFunc) {
                        analyzeExpr(item.value, curFunc);
                    }
                }
            }
        }
    }
    if (!res->elemType) {
        res->elemType = Type::makeScalar(ScalarKind::Int);
    }
    return registerArray(res);
}

static void expandBaseStmts(std::vector<StmtPtr>& stmts, const std::vector<StmtPtr>& baseStmts) {
    std::vector<StmtPtr> out;
    for (const auto& s : stmts) {
        if (!s) continue;
        if (s->kind == Stmt::Kind::Base) {
            for (const auto& bs : baseStmts) out.push_back(bs);
        } else if (s->kind == Stmt::Kind::Block) {
            auto blk = std::static_pointer_cast<BlockStmt>(s);
            auto copy = std::make_shared<BlockStmt>(blk->loc, blk->stmts);
            expandBaseStmts(copy->stmts, baseStmts);
            out.push_back(copy);
        } else {
            out.push_back(s);
        }
    }
    stmts = std::move(out);
}

FuncProtoPtr Sema::buildFuncProto(const FuncProtoPtr& base, const std::shared_ptr<FuncExpr>& fexpr,
                                  const std::string& name, ObjectProtoPtr ownerObj) {
    auto fn = std::make_shared<FuncProto>();
    fn->name = name;
    fn->ownerObj = ownerObj ? ownerObj : (base ? base->ownerObj : nullptr);

    if (base) {
        fn->params = base->params;
        fn->slots = base->slots;
        fn->returnType = base->returnType;
        fn->capturedEnv = base->capturedEnv;
    }

    if (fexpr) {
        // Merge parameters (override default or append new)
        for (const auto& pd : fexpr->params) {
            ResolvedParam rp;
            rp.mode = pd.mode;
            rp.isStructuralPlus = pd.isStructuralPlus;
            rp.name = pd.name;
            rp.defaultExpr = pd.defaultValue;
            if (pd.defaultValue) {
                EvalContext ctx;
                rp.defaultVal = evalExprConst(pd.defaultValue, ctx);
            }

            if (pd.name == "self" && pd.typeName.empty() && fn->ownerObj) {
                rp.isSelf = true;
                rp.type = Type::makeObject(fn->ownerObj);
                rp.isStructuralPlus = true; // prefix inheritance for inherited methods!
            } else if (pd.name == "self" && !pd.typeName.empty() && fn->ownerObj && fn->params.empty()) {
                rp.isSelf = true;
                if (pd.typeName == fn->ownerObj->name || pd.typeName == "self") {
                    rp.type = Type::makeObject(fn->ownerObj);
                    rp.isStructuralPlus = true;
                } else {
                    auto* tsym = lookupVar(pd.typeName);
                    rp.type = (tsym && tsym->type) ? tsym->type : Type::makeObject(fn->ownerObj);
                }
            } else if (pd.name == "self" && pd.typeName.empty() && !fn->ownerObj) {
                // Issue 6 fix: reject `self` outside an object method
                diag_.error(pd.loc, "'self' parameter can only be used inside an object method");
                rp.type = Type::makeScalar(ScalarKind::Int);
            } else if (pd.typeName.empty()) {
                // Generic/meta parameter like `in T`
                fn->isGenericMeta = true;
                rp.type = Type::makeRoot(Type::Kind::Meta);
            } else if (fn->ownerObj && (pd.typeName == fn->ownerObj->name || pd.typeName == "self")) {
                rp.type = pd.isOptional ? Type::makeOptional(Type::makeObject(fn->ownerObj)) : Type::makeObject(fn->ownerObj);
            } else {
                auto* tsym = lookupVar(pd.typeName);
                if (!tsym || !tsym->type) {
                    diag_.error(pd.loc, "unknown parameter type '" + pd.typeName + "'");
                    rp.type = Type::makeScalar(ScalarKind::Int);
                } else if (tsym->type->isRootStructural() || tsym->type->isConstraint()) {
                    // e.g. `(object Template)`, `(scalar a)`, `(structural s)` -> compile-time generic/meta function!
                    fn->isGenericMeta = true;
                    rp.type = tsym->type;
                } else {
                    rp.type = pd.isOptional ? Type::makeOptional(tsym->type) : tsym->type;
                }
            }

            bool replaced = false;
            for (auto& ep : fn->params) {
                if (ep.name == rp.name) {
                    ep = rp;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) {
                fn->params.push_back(std::move(rp));
            }
        }

        // Merge slots
        for (const auto& si : fexpr->slots) {
            if (si.kind == FuncSlotItem::Kind::Before || si.kind == FuncSlotItem::Kind::After) {
                bool found = false;
                for (auto& existing : fn->slots) {
                    if (existing.label == si.label) {
                        if (si.kind == FuncSlotItem::Kind::Before) {
                            for (const auto& st : si.stmts) existing.beforeStmts.push_back(st);
                        } else {
                            for (const auto& st : si.stmts) existing.afterStmts.push_back(st);
                        }
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    diag_.error(si.loc, "cannot attach hook to unknown slot '" + si.label + "'");
                }
            } else {
                // Normal or Unlabeled slot: override existing or append new
                bool found = false;
                for (auto& existing : fn->slots) {
                    if (existing.label == si.label) {
                        std::vector<StmtPtr> prevStmts;
                        for (const auto& s : existing.beforeStmts) prevStmts.push_back(s);
                        for (const auto& s : existing.stmts) prevStmts.push_back(s);
                        for (const auto& s : existing.afterStmts) prevStmts.push_back(s);

                        std::vector<StmtPtr> newStmts = si.stmts;
                        expandBaseStmts(newStmts, prevStmts);
                        existing.stmts = std::move(newStmts);
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    ResolvedSlot rs;
                    rs.label = si.label;
                    rs.stmts = si.stmts;
                    fn->slots.push_back(std::move(rs));
                }
            }
        }
    }

    fn->rebuildFlattened();
    return registerFunc(fn);
}

void Sema::analyzeDeclStmt(const std::shared_ptr<DeclStmt>& decl, FuncProtoPtr curFunc, bool isTopLevel) {
    // Resolve prototype(s)
    std::vector<VarSymbol*> protoSyms;
    for (const auto& pn : decl->protoNames) {
        auto* sym = lookupVar(pn);
        if (!sym || !sym->type) {
            diag_.error(decl->loc, "unknown prototype or type '" + pn + "'");
            return;
        }
        protoSyms.push_back(sym);
    }

    VarSymbol sym;
    sym.name = decl->name;
    sym.cName = decl->name;
    sym.isConst = decl->isConst;
    sym.isFixed = decl->isFixed;
    sym.tier = Tier::Tier1_Static;

    // Case 1: Composition `(Pos, Stats) Entity = { ... };`
    if (protoSyms.size() > 1) {
        std::vector<ObjectProtoPtr> bases;
        for (auto* ps : protoSyms) {
            if (!ps->type->isObject()) {
                diag_.error(decl->loc, "prototype composition requires object prototypes, got '" + ps->type->displayName() + "'");
                return;
            }
            bases.push_back(ps->type->obj);
        }
        auto composed = composeObjects(bases, decl->name, decl->loc);
        if (decl->init) {
            if (decl->init->kind == Expr::Kind::Patch) {
                composed = applyObjectPatch(composed, std::static_pointer_cast<PatchExpr>(decl->init), decl->name, decl->isConst);
            } else {
                diag_.error(decl->init->loc, "expected patch block '{ ... }' for composed object");
            }
        }
        composed = registerObject(composed);
        sym.type = Type::makeObject(composed);
        sym.constVal.data = sym.type;
        sym.isPrototypeOnly = isTopLevel;
        info_.declSymbols[decl.get()] = sym;
        declareVar(std::move(sym));
        return;
    }

    // Single prototype
    VarSymbol* protoSym = protoSyms[0];
    TypePtr protoType = protoSym->type;

    if (protoType->isConstraint()) {
        diag_.error(decl->loc, "'" + protoSym->name + "' is a compile-time generic constraint and cannot be instantiated directly");
        return;
    }

    // Optional variable declaration: `int? x = none;`, `Node? cur = take head.next;`
    if (decl->isOptional) {
        TypePtr optT = Type::makeOptional(protoType);
        sym.type = optT;
        if (decl->init) {
            TypePtr initT = analyzeExpr(decl->init, curFunc);
            if (initT && !initT->isNone() && !typesExactMatch(initT, optT) && !typesExactMatch(initT, protoType)) {
                diag_.error(decl->init->loc, "cannot initialize '" + optT->displayName() + "' from '" + initT->displayName() + "'");
            }
        }
        sym.isPrototypeOnly = false;
        info_.declSymbols[decl.get()] = sym;
        if (isTopLevel) info_.globalDecls.push_back(decl.get());
        declareVar(std::move(sym));
        return;
    }

    // Case 2: Root structural primitive (`object`, `array`, `func`, `stmt`)
    if (protoType->isRootStructural()) {
        // Plain alias: `const func fn;` or `const object obj;`
        if (!decl->init) {
            sym.type = protoType;
            sym.constVal.data = protoType;
            sym.isPrototypeOnly = true;
            info_.declSymbols[decl.get()] = sym;
            declareVar(std::move(sym));
            return;
        }

        if (protoType->kind == Type::Kind::RootObject) {
            if (decl->init->kind == Expr::Kind::Patch) {
                auto obj = applyObjectPatch(nullptr, std::static_pointer_cast<PatchExpr>(decl->init), decl->name, decl->isConst);
                obj = registerObject(obj);
                if (!isTopLevel && currentDynObjVars_.count(decl->name)) {
                    // Issue 4 fix: conditional `take` or dynamic patch promotes local object to Tier 3 `YvplDynObj`!
                    if (decl->isFixed) {
                        diag_.error(decl->loc, "'fixed' constraint violated for '" + decl->name + "': object shape changes dynamically across branches");
                    }
                    sym.type = Type::makeDynObject(obj);
                    sym.tier = Tier::Tier3_Runtime;
                    sym.isPrototypeOnly = false;
                } else {
                    sym.type = Type::makeObject(obj);
                    sym.declaredParentType = protoType; // parent is blank `object`!
                    sym.constVal.data = sym.type;
                    sym.isPrototypeOnly = isTopLevel;
                }
                info_.declSymbols[decl.get()] = sym;
                declareVar(std::move(sym));
                return;
            }
            // Could be a compile-time function returning an object prototype, e.g. `fixed const object IntVec = Vector(int);`
            EvalContext ctx;
            ConstVal cv = evalExprConst(decl->init, ctx);
            if (cv.isType() && cv.asType()->isObject() && !ctx.aborted) {
                auto obj = cv.asType()->obj;
                obj->name = decl->name;
                obj = registerObject(obj);
                sym.type = Type::makeObject(obj);
                sym.constVal.data = sym.type;
                sym.isPrototypeOnly = isTopLevel;
                info_.declSymbols[decl.get()] = sym;
                declareVar(std::move(sym));
                return;
            }
            if (decl->isFixed) {
                diag_.error(decl->loc, "'fixed' constraint violated for '" + decl->name + "': " +
                            (ctx.abortReason.empty() ? "initializer could not be resolved at compile time" : ctx.abortReason));
                return;
            }
            diag_.error(decl->init->loc, "could not resolve object initializer for '" + decl->name + "'");
            return;
        }

        if (protoType->kind == Type::Kind::RootArray) {
            if (decl->init->kind == Expr::Kind::Patch) {
                auto arr = buildArrayProto(nullptr, std::static_pointer_cast<PatchExpr>(decl->init), decl->name, curFunc);
                if (!arr->hasStaticLen) {
                    sym.tier = Tier::Tier3_Runtime;
                    if (decl->isFixed) {
                        diag_.error(decl->loc, "'fixed' constraint violated for array '" + decl->name + "': length is not statically known at compile time");
                    }
                }
                sym.type = Type::makeArray(arr);
                sym.constVal.data = sym.type;
                sym.isPrototypeOnly = isTopLevel && arr->hasStaticLen;
                info_.declSymbols[decl.get()] = sym;
                declareVar(std::move(sym));
                return;
            }
            diag_.error(decl->init->loc, "expected array configuration '{ type: T, len: N }'");
            return;
        }

        if (protoType->kind == Type::Kind::RootFunc) {
            if (decl->init->kind == Expr::Kind::Func) {
                auto fn = buildFuncProto(nullptr, std::static_pointer_cast<FuncExpr>(decl->init), decl->name, nullptr);
                sym.type = Type::makeFunc(fn);
                sym.constVal.data = sym.type;
                sym.isPrototypeOnly = isTopLevel;
                info_.declSymbols[decl.get()] = sym;
                declareVar(std::move(sym));
                return;
            }
            // Could be a compile-time metaprogramming call like `fixed func resetPos3D = buildReset(Pos3D);`
            EvalContext ctx;
            ConstVal cv = evalExprConst(decl->init, ctx);
            if (cv.isType() && cv.asType()->isFunc() && !ctx.aborted) {
                auto fn = cv.asType()->fn;
                fn->name = decl->name;
                fn->cName = "yvpl_fn_" + decl->name + "_" + std::to_string(fn->id);
                fn->isGenericMeta = false;
                fn->rebuildFlattened();
                sym.type = Type::makeFunc(fn);
                sym.constVal.data = sym.type;
                sym.isPrototypeOnly = isTopLevel;
                info_.declSymbols[decl.get()] = sym;
                declareVar(std::move(sym));
                return;
            }
            if (decl->isFixed) {
                diag_.error(decl->loc, "'fixed' constraint violated for '" + decl->name + "': " +
                            (ctx.abortReason.empty() ? "function initializer could not be resolved at compile time" : ctx.abortReason));
                return;
            }
            diag_.error(decl->init->loc, "expected function literal or compile-time function builder for '" + decl->name + "'");
            return;
        }
    }

    if (protoType->isNone()) {
        sym.type = Type::makeNone();
        if (decl->init) analyzeExpr(decl->init, curFunc);
        sym.isPrototypeOnly = false;
        info_.declSymbols[decl.get()] = sym;
        declareVar(std::move(sym));
        return;
    }

    // Case 3: Scalar primitive declaration (or scalar clone like `const int MaxHP = 100; MaxHP hp;`)
    if (protoType->isScalar()) {
        if (decl->init && decl->init->kind == Expr::Kind::Patch) {
            diag_.error(decl->loc, "scalar primitive '" + protoSym->name + "' is atomic and cannot be structurally patched");
            return;
        }
        sym.type = protoType;
        if (decl->init) {
            TypePtr initT = analyzeExpr(decl->init, curFunc);
            bool isOptUnwrap = (initT && initT->isOptional() && typesExactMatch(initT->optInner, protoType));
            if (initT && !initT->isScalar() && !isOptUnwrap) {
                diag_.error(decl->init->loc, "cannot initialize scalar '" + decl->name + "' with non-scalar type '" + initT->displayName() + "'");
            }
            EvalContext ctx;
            ConstVal cv = evalExprConst(decl->init, ctx);
            if (cv.isKnown() && !ctx.aborted) {
                sym.constVal = cv;
                if (decl->isConst && isTopLevel) {
                    sym.type = Type::makeScalar(protoType->scalar, cv);
                }
            } else if (decl->isFixed) {
                diag_.error(decl->loc, "'fixed' constraint violated for '" + decl->name + "': " +
                            (ctx.abortReason.empty() ? "initializer depends on runtime state" : ctx.abortReason));
            }
        } else {
            sym.constVal = protoType->scalarDefault;
        }
        sym.isPrototypeOnly = false;
        info_.declSymbols[decl.get()] = sym;
        if (isTopLevel) info_.globalDecls.push_back(decl.get());
        declareVar(std::move(sym));
        return;
    }

    // Case 4: Cloning an existing Object prototype
    if (protoType->isObject()) {
        auto baseObj = protoType->obj;
        if (decl->init && decl->init->kind == Expr::Kind::Patch) {
            auto patch = std::static_pointer_cast<PatchExpr>(decl->init);
            bool hasStructuralEdit = false;
            for (const auto& item : patch->items) {
                if (item.kind == PatchItem::Kind::Remove || !item.protoNames.empty()) {
                    hasStructuralEdit = true;
                    break;
                }
            }
            if (hasStructuralEdit) {
                auto derived = applyObjectPatch(baseObj, patch, decl->name, decl->isConst);
                derived = registerObject(derived);
                sym.type = Type::makeObject(derived);
                sym.declaredParentType = protoType; // parent is `baseObj`!
                sym.constVal.data = sym.type;
                sym.isPrototypeOnly = isTopLevel;
                info_.declSymbols[decl.get()] = sym;
                declareVar(std::move(sym));
                return;
            }
            // Value initialization patch: `Entity player = { x: 10, hp: 120 };`
            for (const auto& item : patch->items) {
                auto* fi = baseObj->findField(item.name);
                if (!fi) {
                    diag_.error(item.loc, "unknown field '" + item.name + "' in '" + baseObj->name + "'");
                } else {
                    if (!canAccessField(*fi, curFunc)) {
                        diag_.error(item.loc, std::string("cannot initialize ") + accessLabel(fi->access) + " field '" + item.name + "' of '" + baseObj->name + "'");
                    }
                    if (item.value) analyzeExpr(item.value, curFunc);
                }
            }
            if (!protoSym->isPrototypeOnly && !protoSym->isConst && !protoSym->isFixed) {
                if (decl->isFixed) {
                    diag_.error(decl->loc, "'fixed' constraint violated for '" + decl->name + "': cloned from mutable runtime variable '" + protoSym->name + "'");
                }
                info_.runtimeCloneSource[decl.get()] = protoSym->cName;
            }
            sym.type = protoType;
        } else if (decl->init) {
            TypePtr initT = analyzeExpr(decl->init, curFunc);
            bool isOptUnwrap = (initT && initT->isOptional() && typesExactMatch(initT->optInner, protoType));
            if (initT && !typesExactMatch(initT, protoType) && !isOptUnwrap) {
                // Check for C++-style operator= (`__op_assign`)
                const auto* opField = baseObj->findField("__op_assign");
                if (opField && opField->type && opField->type->isFunc() && opField->type->fn &&
                    opField->type->fn->params.size() == 2 &&
                    typesExactMatch(initT, opField->type->fn->params[1].type)) {
                    analyzeFuncBody(opField->type->fn);
                    info_.declAssignOp[decl.get()] = opField->type->fn;
                } else {
                    diag_.error(decl->init->loc, "implicit slicing or type mismatch: cannot initialize '" +
                                protoType->displayName() + "' from '" + initT->displayName() +
                                "' (use explicit 'as " + baseObj->name + "' if projection is intended)");
                }
            }
            if (decl->isFixed) {
                EvalContext ctx;
                ConstVal cv = evalExprConst(decl->init, ctx);
                if (!cv.isKnown() || ctx.aborted) {
                    diag_.error(decl->loc, "'fixed' constraint violated for '" + decl->name + "': " +
                                (ctx.abortReason.empty() ? "initializer depends on runtime state" : ctx.abortReason));
                } else {
                    sym.constVal = cv;
                }
            }
            sym.type = protoType;
        } else {
            // Plain clone: `Pos p;` or `IntVec nums;` or `a b;` (mutable runtime clone!)
            if (!isTopLevel && currentDynObjVars_.count(decl->name)) {
                if (decl->isFixed) {
                    diag_.error(decl->loc, "'fixed' constraint violated for '" + decl->name + "': variable is dynamically extended/mutated in shape at runtime");
                }
                sym.type = Type::makeDynObject(baseObj);
                sym.tier = Tier::Tier3_Runtime;
            } else {
                if (!protoSym->isPrototypeOnly && !protoSym->isConst && !protoSym->isFixed) {
                    if (decl->isFixed) {
                        diag_.error(decl->loc, "'fixed' constraint violated for '" + decl->name + "': cloned from mutable runtime variable '" + protoSym->name + "'");
                    }
                    info_.runtimeCloneSource[decl.get()] = protoSym->cName;
                }
                sym.type = protoType;
            }
        }
        sym.isPrototypeOnly = false;
        info_.declSymbols[decl.get()] = sym;
        if (isTopLevel) info_.globalDecls.push_back(decl.get());
        declareVar(std::move(sym));
        return;
    }

    // Case 4b: Cloning a Tier 3 DynObject (e.g. `a b = take a;` inside conditional branch)
    if (protoType->isDynObject()) {
        sym.type = Type::makeDynObject(protoType->dynBaseObj);
        sym.tier = Tier::Tier3_Runtime;
        sym.isPrototypeOnly = false;
        if (decl->init) {
            analyzeExpr(decl->init, curFunc);
        } else {
            info_.runtimeCloneSource[decl.get()] = protoSym->cName;
        }
        info_.declSymbols[decl.get()] = sym;
        declareVar(std::move(sym));
        return;
    }

    // Case 5: Cloning an existing Array prototype (e.g. `Int3 tri = [10, 20, 30];`)
    if (protoType->isArray()) {
        auto arr = protoType->arr;
        sym.type = protoType;
        if (!arr->hasStaticLen) {
            sym.tier = Tier::Tier3_Runtime;
            if (decl->isFixed) {
                diag_.error(decl->loc, "'fixed' constraint violated for '" + decl->name + "': array length is dynamic");
            }
        }
        if (decl->init) {
            if (decl->init->kind == Expr::Kind::ArrayLit) {
                auto al = std::static_pointer_cast<ArrayLitExpr>(decl->init);
                if (arr->hasStaticLen && static_cast<int64_t>(al->elements.size()) != arr->staticLen) {
                    diag_.error(al->loc, "array literal has " + std::to_string(al->elements.size()) +
                                " elements, expected " + std::to_string(arr->staticLen));
                }
                for (const auto& el : al->elements) {
                    analyzeExpr(el, curFunc);
                }
            } else {
                analyzeExpr(decl->init, curFunc);
            }
        }
        info_.declSymbols[decl.get()] = sym;
        if (isTopLevel) info_.globalDecls.push_back(decl.get());
        declareVar(std::move(sym));
        return;
    }

    // Case 6: Cloning / Patching an existing Function prototype
    if (protoType->isFunc()) {
        auto baseFn = protoType->fn;
        if (decl->init && decl->init->kind == Expr::Kind::Func) {
            auto derived = buildFuncProto(baseFn, std::static_pointer_cast<FuncExpr>(decl->init), decl->name, nullptr);
            sym.type = Type::makeFunc(derived);
            sym.constVal.data = sym.type;
            sym.isPrototypeOnly = isTopLevel;
            info_.declSymbols[decl.get()] = sym;
            declareVar(std::move(sym));
            return;
        }
        if (decl->init && decl->init->kind == Expr::Kind::Patch) {
            auto pe = std::static_pointer_cast<PatchExpr>(decl->init);
            if (pe->items.empty()) {
                // Empty `{}` function clone (e.g. `Attack Copy = {};`)
                auto emptyF = std::make_shared<FuncExpr>(pe->loc, false, std::vector<ParamDecl>{}, std::vector<FuncSlotItem>{});
                auto derived = buildFuncProto(baseFn, emptyF, decl->name, nullptr);
                sym.type = Type::makeFunc(derived);
                sym.constVal.data = sym.type;
                sym.isPrototypeOnly = isTopLevel;
                info_.declSymbols[decl.get()] = sym;
                declareVar(std::move(sym));
                return;
            }
        }

        // Function variable (possibly reassigned in a runtime branch, e.g. `CalculateDamage activeFormula;`)
        if (!isTopLevel && currentDynFuncVars_.count(decl->name)) {
            if (decl->isFixed) {
                diag_.error(decl->loc, "'fixed' constraint violated for '" + decl->name + "': function value is dynamically reassigned at runtime");
            }
            auto dynT = Type::makeDynFunc(baseFn);
            info_.allDynFuncs.push_back(dynT);
            sym.type = dynT;
            sym.tier = Tier::Tier2_Union;
            sym.isPrototypeOnly = false;
            info_.declSymbols[decl.get()] = sym;
            declareVar(std::move(sym));
            return;
        }

        // Plain alias/clone of a function
        auto cloned = buildFuncProto(baseFn, nullptr, decl->name, nullptr);
        sym.type = Type::makeFunc(cloned);
        sym.constVal.data = sym.type;
        sym.isPrototypeOnly = isTopLevel;
        info_.declSymbols[decl.get()] = sym;
        declareVar(std::move(sym));
        return;
    }

    diag_.error(decl->loc, "unsupported prototype '" + protoSym->name + "' in declaration");
}

void Sema::analyzeFuncBody(const FuncProtoPtr& fn) {
    if (!fn || analyzedFuncs_[fn.get()]) return;
    analyzedFuncs_[fn.get()] = true;

    fn->rebuildFlattened();

    // Save outer dynamic-var maps and scan this function's body
    auto savedDynObj = currentDynObjVars_;
    auto savedDynFunc = currentDynFuncVars_;
    currentDynObjVars_.clear();
    currentDynFuncVars_.clear();
    scanForDynamicReassignments(fn->flattenedStmts, currentDynObjVars_, currentDynFuncVars_);

    pushScope();

    // Inject captured compile-time environment (e.g., `T -> int` for `IntVec.push`)
    for (const auto& [k, v] : fn->capturedEnv) {
        VarSymbol cap;
        cap.name = k;
        cap.cName = k;
        cap.isConst = true;
        cap.constVal = v;
        if (v.isType()) {
            cap.type = v.asType();
            cap.isPrototypeOnly = true;
        } else if (v.isInt()) {
            cap.type = Type::makeScalar(ScalarKind::Int, v);
        }
        declareVar(std::move(cap));
    }

    // Declare parameters in function scope
    bool hasSelfParam = false;
    for (auto& p : fn->params) {
        if (p.name == "self") hasSelfParam = true;
        VarSymbol ps;
        ps.name = p.name;
        ps.cName = p.name;
        ps.type = p.type;
        ps.isParam = true;
        ps.passMode = p.mode;
        ps.isConst = (p.mode == PassMode::In);
        ps.isStructuralPlus = p.isStructuralPlus;
        declareVar(std::move(ps));
    }

    // Issue 4 fix: even in static object methods without a `self` param, bind `self` as the enclosing prototype
    if (fn->ownerObj && !hasSelfParam) {
        VarSymbol sp;
        sp.name = "self";
        sp.cName = "self";
        sp.type = Type::makeObject(fn->ownerObj);
        sp.isConst = true;
        sp.isPrototypeOnly = true;
        sp.constVal.data = sp.type;
        declareVar(std::move(sp));
    }

    for (const auto& st : fn->flattenedStmts) {
        analyzeStmt(st, fn);
    }

    if (!fn->returnType) {
        fn->returnType = Type::makeNone();
    }

    popScope();
    currentDynObjVars_ = std::move(savedDynObj);
    currentDynFuncVars_ = std::move(savedDynFunc);
}

void Sema::analyzeStmt(const StmtPtr& stmt, FuncProtoPtr curFunc) {
    if (!stmt) return;
    switch (stmt->kind) {
        case Stmt::Kind::Block: {
            pushScope();
            for (const auto& s : std::static_pointer_cast<BlockStmt>(stmt)->stmts) {
                analyzeStmt(s, curFunc);
            }
            popScope();
            break;
        }
        case Stmt::Kind::Decl:
            analyzeDeclStmt(std::static_pointer_cast<DeclStmt>(stmt), curFunc, false);
            break;
        case Stmt::Kind::DeclGroup: {
            auto grp = std::static_pointer_cast<DeclGroupStmt>(stmt);
            for (const auto& d : grp->decls) analyzeDeclStmt(d, curFunc, false);
            break;
        }
        case Stmt::Kind::Expr:
            analyzeExpr(std::static_pointer_cast<ExprStmt>(stmt)->expr, curFunc);
            break;
        case Stmt::Kind::Return: {
            auto rs = std::static_pointer_cast<ReturnStmt>(stmt);
            if (rs->value) {
                TypePtr rt = analyzeExpr(rs->value, curFunc);
                if (curFunc && rt && !curFunc->returnType) {
                    curFunc->returnType = rt;
                }
            } else if (curFunc && !curFunc->returnType) {
                curFunc->returnType = Type::makeNone();
            }
            break;
        }
        case Stmt::Kind::If: {
            auto ifs = std::static_pointer_cast<IfStmt>(stmt);
            analyzeExpr(ifs->cond, curFunc);
            analyzeStmt(ifs->thenBranch, curFunc);
            if (ifs->elseBranch) analyzeStmt(ifs->elseBranch, curFunc);
            break;
        }
        case Stmt::Kind::While: {
            auto ws = std::static_pointer_cast<WhileStmt>(stmt);
            analyzeExpr(ws->cond, curFunc);
            analyzeStmt(ws->body, curFunc);
            break;
        }
        case Stmt::Kind::For: {
            auto fs = std::static_pointer_cast<ForStmt>(stmt);
            pushScope();
            if (fs->init) analyzeStmt(fs->init, curFunc);
            if (fs->cond) analyzeExpr(fs->cond, curFunc);
            if (fs->step) analyzeExpr(fs->step, curFunc);
            if (fs->body) analyzeStmt(fs->body, curFunc);
            popScope();
            break;
        }
        case Stmt::Kind::ForIn: {
            auto fi = std::static_pointer_cast<ForInStmt>(stmt);
            if (fi->iterable && fi->iterable->kind == Expr::Kind::Member) {
                auto me = std::static_pointer_cast<MemberExpr>(fi->iterable);
                if (me->member == "fields") {
                    TypePtr objT = analyzeExpr(me->object, curFunc);
                    if (objT && objT->isObject() && objT->obj) {
                        std::vector<StmtPtr> unrolled;
                        for (const auto& field : objT->obj->fields) {
                            if (field.isStaticMethod) continue;
                            if (!canAccessField(field, curFunc)) continue;
                            EvalContext ctx;
                            ctx.frames.emplace_back();
                            ConstVal fm;
                            fm.data = FieldMetaVal{field.name, field.type};
                            ctx.frames.back()[fi->varName] = std::move(fm);
                            StmtPtr spliced = spliceStmt(fi->body, ctx);
                            analyzeStmt(spliced, curFunc);
                            unrolled.push_back(std::move(spliced));
                        }
                        info_.unrolledForIn[fi.get()] = std::move(unrolled);
                        break;
                    }
                }
            }

            // Runtime for-in over arrays (`for (x in arr)` / `for (inout x in arr)`)
            // or structural containers with `.size()` and `.at(i)` / `operator[]` (`Vector`, `String`, `Deque`, ...)
            TypePtr iterT = analyzeExpr(fi->iterable, curFunc);
            if (iterT && iterT->isArray() && iterT->arr && iterT->arr->elemType) {
                if (fi->isInOut) {
                    bool constErr = false, plusErr = false;
                    if (!isAssignableLValue(fi->iterable, fi->loc, constErr, plusErr)) {
                        if (constErr) diag_.error(fi->loc, "cannot iterate with 'inout' over immutable 'const' or 'in' array");
                        else diag_.error(fi->loc, "'for (inout ... in ...)' requires an assignable array lvalue");
                    }
                }
                RuntimeForInInfo rfi;
                rfi.iterType = iterT;
                rfi.elemType = iterT->arr->elemType;
                rfi.varCName = fi->varName;
                rfi.isInOut = fi->isInOut;
                rfi.isContainer = false;
                info_.runtimeForIn[fi.get()] = rfi;

                pushScope();
                VarSymbol sym;
                sym.name = fi->varName;
                sym.cName = fi->varName;
                sym.type = rfi.elemType;
                sym.declaredParentType = rfi.elemType;
                sym.isConst = false;
                sym.passMode = fi->isInOut ? PassMode::Inout : PassMode::In;
                declareVar(std::move(sym));
                if (fi->body) analyzeStmt(fi->body, curFunc);
                popScope();
                break;
            }
            if (iterT && iterT->isObject() && iterT->obj) {
                const FieldInfo* sizeF = iterT->obj->findField("size");
                const FieldInfo* atF = iterT->obj->findField("at");
                if (!atF) atF = iterT->obj->findField("get");
                if (!atF) atF = iterT->obj->findField("__op_index");
                if (sizeF && sizeF->type && sizeF->type->isFunc() && sizeF->type->fn &&
                    atF && atF->type && atF->type->isFunc() && atF->type->fn) {
                    if (fi->isInOut) {
                        diag_.error(fi->loc, "'for (inout ... in ...)' is currently supported on arrays; use 'for (x in ...)' for containers");
                    }
                    analyzeFuncBody(sizeF->type->fn);
                    analyzeFuncBody(atF->type->fn);
                    TypePtr elemT = atF->type->fn->returnType;
                    if (!elemT || elemT->isNone()) {
                        diag_.error(fi->loc, "container '" + iterT->obj->name + "' element accessor returns 'none'");
                        break;
                    }
                    RuntimeForInInfo rfi;
                    rfi.iterType = iterT;
                    rfi.elemType = elemT;
                    rfi.varCName = fi->varName;
                    rfi.isInOut = false;
                    rfi.isContainer = true;
                    rfi.sizeFn = sizeF->type->fn;
                    rfi.atFn = atF->type->fn;
                    info_.runtimeForIn[fi.get()] = rfi;

                    pushScope();
                    VarSymbol sym;
                    sym.name = fi->varName;
                    sym.cName = fi->varName;
                    sym.type = elemT;
                    sym.declaredParentType = elemT;
                    sym.isConst = false;
                    declareVar(std::move(sym));
                    if (fi->body) analyzeStmt(fi->body, curFunc);
                    popScope();
                    break;
                }
            }
            diag_.error(stmt->loc, "'for (x in y)' requires an array, a container with 'size()' and 'at()'/'operator[]', or '<object>.fields'");
            break;
        }
        case Stmt::Kind::Break:
        case Stmt::Kind::Continue:
        case Stmt::Kind::Base:
        case Stmt::Kind::InlineC:
        case Stmt::Kind::InlineAsm:
            break;
    }
}

bool Sema::typesStrictEqual(const TypePtr& a, const TypePtr& b) const {
    if (!a || !b) return false;
    if (a->kind != b->kind) return false;
    switch (a->kind) {
        case Type::Kind::Scalar:   return a->scalar == b->scalar;
        case Type::Kind::None:     return true;
        case Type::Kind::Optional: return typesStrictEqual(a->optInner, b->optInner);
        case Type::Kind::Object:   return a->obj && b->obj && a->obj->id == b->obj->id;
        case Type::Kind::Array:    return a->arr && b->arr && typesStrictEqual(a->arr->elemType, b->arr->elemType);
        case Type::Kind::Func:     return a->fn && b->fn && a->fn->id == b->fn->id;
        default: return true;
    }
}

static ExprPtr cloneExprShallow(const ExprPtr& e) {
    if (!e) return nullptr;
    switch (e->kind) {
        case Expr::Kind::Call: {
            auto c = std::static_pointer_cast<CallExpr>(e);
            std::vector<ExprPtr> na;
            for (const auto& a : c->args) na.push_back(cloneExprShallow(a));
            return std::make_shared<CallExpr>(c->loc, cloneExprShallow(c->callee), std::move(na));
        }
        case Expr::Kind::Binary: {
            auto b = std::static_pointer_cast<BinaryExpr>(e);
            return std::make_shared<BinaryExpr>(b->loc, b->op, cloneExprShallow(b->lhs), cloneExprShallow(b->rhs));
        }
        case Expr::Kind::Unary: {
            auto u = std::static_pointer_cast<UnaryExpr>(e);
            return std::make_shared<UnaryExpr>(u->loc, u->op, cloneExprShallow(u->operand));
        }
        case Expr::Kind::Ternary: {
            auto t = std::static_pointer_cast<TernaryExpr>(e);
            return std::make_shared<TernaryExpr>(t->loc, cloneExprShallow(t->cond), cloneExprShallow(t->thenExpr), cloneExprShallow(t->elseExpr));
        }
        case Expr::Kind::Assign: {
            auto a = std::static_pointer_cast<AssignExpr>(e);
            return std::make_shared<AssignExpr>(a->loc, a->op, cloneExprShallow(a->target), cloneExprShallow(a->value));
        }
        case Expr::Kind::Member: {
            auto m = std::static_pointer_cast<MemberExpr>(e);
            return std::make_shared<MemberExpr>(m->loc, cloneExprShallow(m->object), m->member);
        }
        case Expr::Kind::Index: {
            auto i = std::static_pointer_cast<IndexExpr>(e);
            return std::make_shared<IndexExpr>(i->loc, cloneExprShallow(i->object), cloneExprShallow(i->index));
        }
        case Expr::Kind::Take: {
            auto t = std::static_pointer_cast<TakeExpr>(e);
            return std::make_shared<TakeExpr>(t->loc, cloneExprShallow(t->operand));
        }
        case Expr::Kind::Ident: {
            auto id = std::static_pointer_cast<IdentExpr>(e);
            return std::make_shared<IdentExpr>(id->loc, id->name);
        }
        default:
            return e;
    }
}

std::vector<StmtPtr> Sema::pruneCompileTimeBranches(const std::vector<StmtPtr>& stmts, EvalContext& ctx) {
    std::vector<StmtPtr> out;
    for (const auto& st : stmts) {
        if (!st) continue;
        if (st->kind == Stmt::Kind::If) {
            auto ifs = std::static_pointer_cast<IfStmt>(st);
            EvalContext probe = ctx;
            ConstVal cv = evalExprConst(ifs->cond, probe);
            if (cv.isInt() && !probe.aborted) {
                if (cv.asInt() != 0) {
                    if (ifs->thenBranch) {
                        if (ifs->thenBranch->kind == Stmt::Kind::Block) {
                            auto sub = pruneCompileTimeBranches(std::static_pointer_cast<BlockStmt>(ifs->thenBranch)->stmts, ctx);
                            for (auto& s : sub) out.push_back(std::move(s));
                        } else {
                            auto sub = pruneCompileTimeBranches({ifs->thenBranch}, ctx);
                            for (auto& s : sub) out.push_back(std::move(s));
                        }
                    }
                } else if (ifs->elseBranch) {
                    if (ifs->elseBranch->kind == Stmt::Kind::Block) {
                        auto sub = pruneCompileTimeBranches(std::static_pointer_cast<BlockStmt>(ifs->elseBranch)->stmts, ctx);
                        for (auto& s : sub) out.push_back(std::move(s));
                    } else {
                        auto sub = pruneCompileTimeBranches({ifs->elseBranch}, ctx);
                        for (auto& s : sub) out.push_back(std::move(s));
                    }
                }
                continue;
            }
            out.push_back(std::make_shared<IfStmt>(ifs->loc, cloneExprShallow(ifs->cond),
                ifs->thenBranch ? pruneCompileTimeBranches({ifs->thenBranch}, ctx)[0] : nullptr,
                ifs->elseBranch ? pruneCompileTimeBranches({ifs->elseBranch}, ctx)[0] : nullptr));
            continue;
        } else if (st->kind == Stmt::Kind::Block) {
            auto blk = std::static_pointer_cast<BlockStmt>(st);
            out.push_back(std::make_shared<BlockStmt>(blk->loc, pruneCompileTimeBranches(blk->stmts, ctx)));
            continue;
        } else if (st->kind == Stmt::Kind::ForIn) {
            auto fi = std::static_pointer_cast<ForInStmt>(st);
            out.push_back(std::make_shared<ForInStmt>(fi->loc, fi->varName, cloneExprShallow(fi->iterable), fi->body, fi->isInOut));
            continue;
        } else if (st->kind == Stmt::Kind::Expr) {
            auto es = std::static_pointer_cast<ExprStmt>(st);
            out.push_back(std::make_shared<ExprStmt>(es->loc, cloneExprShallow(es->expr)));
            continue;
        } else if (st->kind == Stmt::Kind::Return) {
            auto rs = std::static_pointer_cast<ReturnStmt>(st);
            out.push_back(std::make_shared<ReturnStmt>(rs->loc, cloneExprShallow(rs->value)));
            continue;
        } else if (st->kind == Stmt::Kind::Decl) {
            auto ds = std::static_pointer_cast<DeclStmt>(st);
            out.push_back(std::make_shared<DeclStmt>(ds->loc, ds->isConst, ds->isFixed, ds->protoNames, ds->name, cloneExprShallow(ds->init)));
            continue;
        }
        out.push_back(st);
    }
    return out;
}

FuncProtoPtr Sema::specializeGenericFunc(const FuncProtoPtr& genFn, const std::vector<ExprPtr>& args,
                                         const std::vector<TypePtr>& argTypes, const SourceLoc& loc) {
    genFn->rebuildFlattened();

    // Build cache key & validate constraints
    std::string cacheKey = std::to_string(genFn->id);
    std::string suffix;
    std::vector<ConstVal> metaVals(genFn->params.size());
    std::vector<TypePtr> concreteTypes(genFn->params.size());

    for (size_t i = 0; i < genFn->params.size() && i < argTypes.size(); ++i) {
        const auto& p = genFn->params[i];
        const auto& at = argTypes[i];
        if (p.type && p.type->kind == Type::Kind::Meta) {
            bool isMetaTypeArg = false;
            if (i < args.size() && args[i] && args[i]->kind == Expr::Kind::Ident) {
                EvalContext probe;
                ConstVal av = evalExprConst(args[i], probe);
                if (av.isType() && !probe.aborted) {
                    isMetaTypeArg = true;
                    metaVals[i] = av;
                    std::string tname = av.asType()->displayName();
                    cacheKey += ":" + tname;
                    suffix += "_" + tname;
                }
            }
            if (!isMetaTypeArg) {
                // Runtime value of any type (`in v` — scalar or structural)
                concreteTypes[i] = at;
                std::string tname = at ? at->displayName() : "val";
                if (at && at->isObject() && at->obj) tname += "_" + std::to_string(at->obj->id);
                cacheKey += ":val_" + tname;
                suffix += "_" + (at ? at->displayName() : "val");
            }
        } else if (p.type && p.type->kind == Type::Kind::ConstraintScalar) {
            if (!at || !at->isScalar()) {
                diag_.error(i < args.size() && args[i] ? args[i]->loc : loc,
                            "argument of type '" + (at ? at->displayName() : "?") + "' does not satisfy 'scalar' constraint");
                return genFn;
            }
            concreteTypes[i] = at;
            cacheKey += ":" + at->displayName();
            suffix += "_" + at->displayName();
        } else if (p.type && p.type->kind == Type::Kind::ConstraintStructural) {
            if (!at || !at->isStructuralValue()) {
                diag_.error(i < args.size() && args[i] ? args[i]->loc : loc,
                            "argument of type '" + (at ? at->displayName() : "?") + "' does not satisfy 'structural' constraint");
                return genFn;
            }
            concreteTypes[i] = at;
            cacheKey += ":" + at->displayName();
            suffix += "_" + at->displayName();
        } else if (p.type && p.type->kind == Type::Kind::RootObject) {
            if (!at || !at->isObject()) {
                diag_.error(i < args.size() && args[i] ? args[i]->loc : loc,
                            "argument of type '" + (at ? at->displayName() : "?") + "' does not satisfy 'object' constraint");
                return genFn;
            }
            concreteTypes[i] = at;
            cacheKey += ":" + at->displayName() + "_" + std::to_string(at->obj->id);
            suffix += "_" + at->displayName();
        } else {
            concreteTypes[i] = p.type;
        }
    }

    auto cached = specCache_.find(cacheKey);
    if (cached != specCache_.end()) {
        return cached->second;
    }

    EvalContext ctx;
    ctx.frames.emplace_back();

    auto spec = std::make_shared<FuncProto>();
    spec->name = genFn->name + suffix;
    spec->capturedEnv = genFn->capturedEnv;

    for (size_t i = 0; i < genFn->params.size(); ++i) {
        const auto& p = genFn->params[i];
        if (p.type && p.type->kind == Type::Kind::Meta && metaVals[i].isKnown()) {
            ctx.frames.back()[p.name] = metaVals[i];
            spec->capturedEnv[p.name] = metaVals[i];
        } else {
            ResolvedParam rp = p;
            if (concreteTypes[i]) rp.type = concreteTypes[i];
            ConstVal tv;
            tv.data = rp.type;
            ctx.frames.back()["__typeof_" + rp.name] = tv;
            spec->params.push_back(std::move(rp));
        }
    }

    ResolvedSlot rs;
    rs.label = "body";
    rs.stmts = pruneCompileTimeBranches(genFn->flattenedStmts, ctx);
    spec->slots.push_back(std::move(rs));
    spec->rebuildFlattened();
    spec->isGenericMeta = false;
    spec = registerFunc(spec);
    specCache_[cacheKey] = spec;
    analyzeFuncBody(spec);
    return spec;
}

bool Sema::typesExactMatch(const TypePtr& a, const TypePtr& b) const {
    if (!a || !b) return false;
    if (a->kind != b->kind) return false;
    switch (a->kind) {
        case Type::Kind::Scalar:
            // Allow numeric scalar conversions (int/long/char/double/bool) like C++
            return true;
        case Type::Kind::None:
            return true;
        case Type::Kind::Optional:
            return typesExactMatch(a->optInner, b->optInner);
        case Type::Kind::Object:
            return a->obj && b->obj && a->obj->id == b->obj->id;
        case Type::Kind::Array:
            return a->arr && b->arr && typesExactMatch(a->arr->elemType, b->arr->elemType);
        case Type::Kind::Func:
            return a->fn && b->fn && a->fn->id == b->fn->id;
        default:
            return true;
    }
}

bool Sema::matchesStructuralPlus(const TypePtr& argType, const TypePtr& paramBaseType) const {
    if (!argType || !paramBaseType) return false;
    if (!paramBaseType->isObject()) return typesExactMatch(argType, paramBaseType);
    ObjectProtoPtr argObj;
    if (argType->isObject()) argObj = argType->obj;
    else if (argType->isDynObject()) argObj = argType->dynBaseObj;
    else return false;

    const auto& baseObj = paramBaseType->obj;
    for (const auto& bf : baseObj->fields) {
        if (bf.isStaticMethod) continue;
        const auto* af = argObj->findField(bf.name);
        if (!af || !typesExactMatch(af->type, bf.type)) return false;
    }
    return true;
}

bool Sema::funcSignatureCompatible(const FuncProtoPtr& base, const FuncProtoPtr& candidate) const {
    if (!base || !candidate) return false;
    if (candidate->params.size() < base->params.size()) return false;
    // Extra params in candidate must have default values
    for (size_t i = base->params.size(); i < candidate->params.size(); ++i) {
        if (!candidate->params[i].defaultExpr && !candidate->params[i].defaultVal.isKnown()) {
            return false;
        }
    }
    return true;
}

std::string Sema::extractRootVarName(const ExprPtr& expr) const {
    if (!expr) return "";
    if (expr->kind == Expr::Kind::Ident) {
        return std::static_pointer_cast<IdentExpr>(expr)->name;
    }
    if (expr->kind == Expr::Kind::Member) {
        return extractRootVarName(std::static_pointer_cast<MemberExpr>(expr)->object);
    }
    if (expr->kind == Expr::Kind::Index) {
        return extractRootVarName(std::static_pointer_cast<IndexExpr>(expr)->object);
    }
    if (expr->kind == Expr::Kind::Take) {
        return extractRootVarName(std::static_pointer_cast<TakeExpr>(expr)->operand);
    }
    return "";
}

void Sema::checkCallExclusivity(const std::vector<ExprPtr>& args, const std::vector<ResolvedParam>& params, const SourceLoc& loc) {
    std::unordered_set<std::string> inoutRoots;
    std::unordered_set<std::string> allRoots;

    for (size_t i = 0; i < args.size() && i < params.size(); ++i) {
        std::string root = extractRootVarName(args[i]);
        if (root.empty()) continue;

        if (params[i].mode == PassMode::Inout) {
            if (allRoots.count(root) || inoutRoots.count(root)) {
                diag_.error(loc, "Law of Exclusivity violated: variable '" + root +
                            "' cannot be aliased with an 'inout' parameter");
            }
            // Also check constness
            if (auto* sym = lookupVar(root)) {
                if (sym->isConst) {
                    diag_.error(args[i]->loc, "cannot pass immutable variable '" + root + "' to 'inout' parameter");
                }
            }
            inoutRoots.insert(root);
        } else {
            if (inoutRoots.count(root)) {
                diag_.error(loc, "Law of Exclusivity violated: variable '" + root +
                            "' cannot be passed as both 'inout' and another argument");
            }
        }
        allRoots.insert(root);
    }
}

bool Sema::isAssignableLValue(const ExprPtr& expr, const SourceLoc& loc, bool& isConstErr, bool& isPlusReassignErr) {
    isConstErr = false;
    isPlusReassignErr = false;
    if (!expr) return false;
    if (expr->kind == Expr::Kind::Ident) {
        auto id = std::static_pointer_cast<IdentExpr>(expr);
        if (auto* sym = lookupVar(id->name)) {
            if (sym->isConst) { isConstErr = true; return false; }
            if (sym->isStructuralPlus) { isPlusReassignErr = true; return false; }
            return true;
        }
        return false;
    }
    if (expr->kind == Expr::Kind::Member || expr->kind == Expr::Kind::Index) {
        std::string root = extractRootVarName(expr);
        if (!root.empty()) {
            if (auto* sym = lookupVar(root)) {
                if (sym->isConst) { isConstErr = true; return false; }
            }
        }
        return true;
    }
    (void)loc;
    return false;
}

TypePtr Sema::analyzeExpr(const ExprPtr& expr, FuncProtoPtr curFunc) {
    if (!expr) return Type::makeScalar(ScalarKind::Void);
    TypePtr result;

    switch (expr->kind) {
        case Expr::Kind::IntLit: {
            auto il = std::static_pointer_cast<IntLitExpr>(expr);
            result = Type::makeScalar(il->isLong ? ScalarKind::Long : ScalarKind::Int);
            break;
        }
        case Expr::Kind::DoubleLit:
            result = Type::makeScalar(ScalarKind::Double);
            break;
        case Expr::Kind::CharLit:
            result = Type::makeScalar(ScalarKind::Char);
            break;
        case Expr::Kind::BoolLit:
            result = Type::makeScalar(ScalarKind::Bool);
            break;
        case Expr::Kind::NoneLit:
            result = Type::makeNone();
            break;
        case Expr::Kind::StringLit:
            result = Type::makeScalar(ScalarKind::String);
            break;
        case Expr::Kind::Ident: {
            auto id = std::static_pointer_cast<IdentExpr>(expr);
            if (auto* sym = lookupVar(id->name)) {
                result = sym->type;
            } else {
                diag_.error(id->loc, "undeclared identifier '" + id->name + "'");
                result = Type::makeScalar(ScalarKind::Int);
            }
            break;
        }
        case Expr::Kind::Unary: {
            auto ue = std::static_pointer_cast<UnaryExpr>(expr);
            TypePtr ot = analyzeExpr(ue->operand, curFunc);
            if (ue->op == UnaryOp::PreInc || ue->op == UnaryOp::PreDec ||
                ue->op == UnaryOp::PostInc || ue->op == UnaryOp::PostDec) {
                bool constErr = false, plusErr = false;
                if (!isAssignableLValue(ue->operand, ue->loc, constErr, plusErr)) {
                    if (constErr) diag_.error(ue->loc, "cannot increment/decrement immutable 'const' or 'in' value");
                    else diag_.error(ue->loc, "operand of increment/decrement must be a mutable lvalue");
                }
            }
            if (ue->op == UnaryOp::Not) result = Type::makeScalar(ScalarKind::Bool);
            else result = ot;
            break;
        }
        case Expr::Kind::Binary: {
            auto be = std::static_pointer_cast<BinaryExpr>(expr);
            TypePtr lt = analyzeExpr(be->lhs, curFunc);
            TypePtr rt = analyzeExpr(be->rhs, curFunc);
            if (lt && lt->isObject() && lt->obj) {
                std::string opName;
                switch (be->op) {
                    case BinaryOp::Add: opName = "__op_add"; break;
                    case BinaryOp::Sub: opName = "__op_sub"; break;
                    case BinaryOp::Mul: opName = "__op_mul"; break;
                    case BinaryOp::Div: opName = "__op_div"; break;
                    case BinaryOp::Mod: opName = "__op_mod"; break;
                    case BinaryOp::Eq:  opName = "__op_eq"; break;
                    case BinaryOp::Neq: opName = "__op_neq"; break;
                    case BinaryOp::Lt:  opName = "__op_lt"; break;
                    case BinaryOp::Le:  opName = "__op_le"; break;
                    case BinaryOp::Gt:  opName = "__op_gt"; break;
                    case BinaryOp::Ge:  opName = "__op_ge"; break;
                    default: break;
                }
                if (!opName.empty()) {
                    if (const auto* opf = lt->obj->findField(opName)) {
                        if (opf->type && opf->type->isFunc() && opf->type->fn) {
                            analyzeFuncBody(opf->type->fn);
                            info_.binaryOp[be.get()] = opf->type->fn;
                            result = opf->type->fn->returnType ? opf->type->fn->returnType : Type::makeScalar(ScalarKind::Void);
                            break;
                        }
                    }
                }
            }
            if (be->op == BinaryOp::Eq || be->op == BinaryOp::Neq) {
                auto isTypeExpr = [](const ExprPtr& e) {
                    if (!e) return false;
                    if (e->kind == Expr::Kind::Call) {
                        auto ce = std::static_pointer_cast<CallExpr>(e);
                        return ce->callee->kind == Expr::Kind::Ident &&
                               std::static_pointer_cast<IdentExpr>(ce->callee)->name == "typeof";
                    }
                    return false;
                };
                if (isTypeExpr(be->lhs) || isTypeExpr(be->rhs)) {
                    auto matchCat = [&](const TypePtr& a, const TypePtr& b) -> bool {
                        if (!a || !b) return false;
                        if (typesStrictEqual(a, b)) return true;
                        if (b->kind == Type::Kind::ConstraintScalar && a->isScalar()) return true;
                        if (a->kind == Type::Kind::ConstraintScalar && b->isScalar()) return true;
                        if (b->kind == Type::Kind::ConstraintStructural && a->isStructuralValue()) return true;
                        if (a->kind == Type::Kind::ConstraintStructural && b->isStructuralValue()) return true;
                        if (b->kind == Type::Kind::RootObject && a->isObject()) return true;
                        if (a->kind == Type::Kind::RootObject && b->isObject()) return true;
                        return false;
                    };
                    bool eq = matchCat(lt, rt);
                    ConstVal cv;
                    cv.data = int64_t((be->op == BinaryOp::Eq ? eq : !eq) ? 1 : 0);
                    info_.exprConstVals[be.get()] = cv;
                    result = Type::makeScalar(ScalarKind::Bool);
                    break;
                }
            }
            switch (be->op) {
                case BinaryOp::Eq: case BinaryOp::Neq:
                case BinaryOp::Lt: case BinaryOp::Le:
                case BinaryOp::Gt: case BinaryOp::Ge:
                case BinaryOp::And: case BinaryOp::Or:
                    result = Type::makeScalar(ScalarKind::Bool);
                    break;
                default:
                    if ((lt && lt->isScalar() && lt->scalar == ScalarKind::Double) ||
                        (rt && rt->isScalar() && rt->scalar == ScalarKind::Double)) {
                        result = Type::makeScalar(ScalarKind::Double);
                    } else if ((lt && lt->isScalar() && lt->scalar == ScalarKind::Long) ||
                               (rt && rt->isScalar() && rt->scalar == ScalarKind::Long)) {
                        result = Type::makeScalar(ScalarKind::Long);
                    } else {
                        result = lt ? lt : Type::makeScalar(ScalarKind::Int);
                    }
                    break;
            }
            break;
        }
        case Expr::Kind::Ternary: {
            auto te = std::static_pointer_cast<TernaryExpr>(expr);
            analyzeExpr(te->cond, curFunc);
            TypePtr tt = analyzeExpr(te->thenExpr, curFunc);
            analyzeExpr(te->elseExpr, curFunc);
            result = tt;
            break;
        }
        case Expr::Kind::Cast: {
            auto ce = std::static_pointer_cast<CastExpr>(expr);
            analyzeExpr(ce->operand, curFunc);
            if (auto* sym = lookupVar(ce->targetType)) {
                result = sym->type;
            } else {
                diag_.error(ce->loc, "unknown cast target type '" + ce->targetType + "'");
                result = Type::makeScalar(ScalarKind::Int);
            }
            break;
        }
        case Expr::Kind::As: {
            auto ae = std::static_pointer_cast<AsExpr>(expr);
            TypePtr srcT = analyzeExpr(ae->operand, curFunc);
            auto* dstSym = lookupVar(ae->targetType);
            if (!dstSym || !dstSym->type || !dstSym->type->isObject()) {
                diag_.error(ae->loc, "'as' projection target '" + ae->targetType + "' must be an object prototype");
                result = Type::makeScalar(ScalarKind::Int);
            } else {
                if (!matchesStructuralPlus(srcT, dstSym->type)) {
                    diag_.error(ae->loc, "cannot project '" + (srcT ? srcT->displayName() : "?") + "' as '" + ae->targetType + "': missing required fields");
                }
                result = dstSym->type;
            }
            break;
        }
        case Expr::Kind::Take: {
            auto te = std::static_pointer_cast<TakeExpr>(expr);
            result = analyzeExpr(te->operand, curFunc);
            // Moving a whole variable reverts its static type to its declared parent prototype
            // (e.g. `object a = { int x: 5 }; a b = take a;` -> `a` reverts to blank `object` with no `x`!)
            if (te->operand && te->operand->kind == Expr::Kind::Ident) {
                std::string vname = std::static_pointer_cast<IdentExpr>(te->operand)->name;
                if (auto* sym = lookupVar(vname)) {
                    if (sym->declaredParentType && !sym->isPrototypeOnly) {
                        sym->type = sym->declaredParentType;
                    }
                }
            }
            break;
        }
        case Expr::Kind::Assign: {
            auto ae = std::static_pointer_cast<AssignExpr>(expr);
            TypePtr lt = analyzeExpr(ae->target, curFunc);
            bool constErr = false, plusErr = false;
            if (!isAssignableLValue(ae->target, ae->loc, constErr, plusErr)) {
                if (constErr) diag_.error(ae->loc, "cannot assign to immutable 'const' or 'in' value");
                else if (plusErr) diag_.error(ae->loc, "cannot perform whole-object reassignment on structural 'Type+' parameter (prevents half-slicing)");
                else diag_.error(ae->loc, "left-hand side of assignment is not assignable");
            }

            // Dynamic object structural patch assignment: `p = Pos { int z : 10 };`
            if (lt && lt->isDynObject() && ae->value && ae->value->kind == Expr::Kind::Patch) {
                auto pe = std::static_pointer_cast<PatchExpr>(ae->value);
                for (const auto& item : pe->items) {
                    if (item.value) analyzeExpr(item.value, curFunc);
                }
                info_.isDynObjPatch[ae.get()] = true;
                result = lt;
                break;
            }

            // Dynamic function reassignment:
            //   `activeFormula = PiercingDebugDamage;`
            //   `f = f () { scale: ...; };`          (clone & patch existing `f`)
            //   `f = Attack () { scale: ...; };`     (clone & patch `Attack`)
            //   `f = func (int dmg) { return ...; };` (replace with brand-new function)
            if (lt && lt->isDynFunc()) {
                if (ae->value && ae->value->kind == Expr::Kind::Func) {
                    auto fexpr = std::static_pointer_cast<FuncExpr>(ae->value);
                    FuncProtoPtr patchBase = lt->dynBaseFunc;
                    if (!fexpr->baseProto.empty()) {
                        auto* bsym = lookupVar(fexpr->baseProto);
                        if (bsym && bsym->type) {
                            if (bsym->type->kind == Type::Kind::RootFunc) {
                                patchBase = nullptr; // brand-new function from `func` root!
                            } else if (bsym->type->isFunc()) {
                                patchBase = bsym->type->fn;
                            } else if (bsym->type->isDynFunc()) {
                                patchBase = bsym->type->dynBaseFunc;
                            }
                        }
                    }
                    auto patched = buildFuncProto(patchBase, fexpr, lt->dynBaseFunc->name + "_dynpatch", nullptr);
                    analyzeFuncBody(patched);
                    if (!funcSignatureCompatible(lt->dynBaseFunc, patched)) {
                        diag_.error(ae->loc, "function expression is not signature-compatible with '" + lt->dynBaseFunc->name + "'");
                    } else {
                        lt->dynFuncVariants.push_back(patched);
                        info_.exprTypes[ae->value.get()] = Type::makeFunc(patched);
                        info_.isDynFuncAssign[ae.get()] = true;
                    }
                    result = lt;
                    break;
                }
                TypePtr rt = analyzeExpr(ae->value, curFunc);
                if (rt && rt->isFunc()) {
                    if (!funcSignatureCompatible(lt->dynBaseFunc, rt->fn)) {
                        diag_.error(ae->loc, "function '" + rt->fn->name + "' is not signature-compatible with '" + lt->dynBaseFunc->name + "'");
                    } else {
                        bool exists = false;
                        for (const auto& v : lt->dynFuncVariants) {
                            if (v->id == rt->fn->id) exists = true;
                        }
                        if (!exists) lt->dynFuncVariants.push_back(rt->fn);
                        info_.isDynFuncAssign[ae.get()] = true;
                    }
                }
                result = lt;
                break;
            }

            // Object patch reassignment: `p = { x: 0, y: 0 };`
            if (lt && lt->isObject() && ae->value && ae->value->kind == Expr::Kind::Patch) {
                auto pe = std::static_pointer_cast<PatchExpr>(ae->value);
                for (const auto& item : pe->items) {
                    if (lt->obj) {
                        if (const auto* fi = lt->obj->findField(item.name)) {
                            if (!canAccessField(*fi, curFunc)) {
                                diag_.error(item.loc, std::string("cannot assign ") + accessLabel(fi->access) + " field '" + item.name + "' of '" + lt->obj->name + "'");
                            }
                        }
                    }
                    if (item.value) analyzeExpr(item.value, curFunc);
                }
                info_.exprTypes[ae->value.get()] = lt;
                result = lt;
                break;
            }

            // Check for `obj[idx] = val` or `obj[idx] += val` via `operator[]=` (`__op_index_set`)
            if (ae->target && ae->target->kind == Expr::Kind::Index) {
                auto ie = std::static_pointer_cast<IndexExpr>(ae->target);
                auto objIt = info_.exprTypes.find(ie->object.get());
                if (objIt != info_.exprTypes.end() && objIt->second && objIt->second->isObject() && objIt->second->obj) {
                    const auto* setF = objIt->second->obj->findField("__op_index_set");
                    if (setF && setF->type && setF->type->isFunc() && setF->type->fn) {
                        if (ae->op == AssignOp::Assign) {
                            analyzeExpr(ae->value, curFunc);
                            analyzeFuncBody(setF->type->fn);
                            info_.assignOp[ae.get()] = setF->type->fn;
                            result = setF->type->fn->returnType ? setF->type->fn->returnType : Type::makeScalar(ScalarKind::Void);
                            break;
                        } else {
                            const auto* getF = objIt->second->obj->findField("__op_index");
                            if (!getF) getF = objIt->second->obj->findField("at");
                            if (getF && getF->type && getF->type->isFunc() && getF->type->fn) {
                                analyzeExpr(ae->value, curFunc);
                                analyzeFuncBody(getF->type->fn);
                                analyzeFuncBody(setF->type->fn);
                                info_.indexCompoundOp[ae.get()] = {getF->type->fn, setF->type->fn};
                                result = getF->type->fn->returnType ? getF->type->fn->returnType : lt;
                                break;
                            }
                        }
                    }
                }
            }

            // Check for `Optional` target assignment (`opt = none;`, `opt = val;`, `opt = otherOpt;`)
            if (lt && lt->isOptional()) {
                TypePtr rt = analyzeExpr(ae->value, curFunc);
                if (rt && !rt->isNone() && !typesExactMatch(lt, rt) && !typesExactMatch(lt->optInner, rt)) {
                    diag_.error(ae->loc, "cannot assign '" + rt->displayName() + "' to '" + lt->displayName() + "'");
                }
                result = lt;
                break;
            }

            // Check for object operator= / compound assignment operators
            if (lt && lt->isObject() && lt->obj) {
                TypePtr rt = analyzeExpr(ae->value, curFunc);
                std::string opName;
                if (ae->op == AssignOp::Assign && rt && !typesExactMatch(lt, rt)) opName = "__op_assign";
                else if (ae->op == AssignOp::AddAssign) opName = "__op_add_assign";
                else if (ae->op == AssignOp::SubAssign) opName = "__op_sub_assign";
                else if (ae->op == AssignOp::MulAssign) opName = "__op_mul_assign";
                else if (ae->op == AssignOp::DivAssign) opName = "__op_div_assign";
                else if (ae->op == AssignOp::ModAssign) opName = "__op_mod_assign";
                else if (ae->op == AssignOp::BitAndAssign) opName = "__op_bitand_assign";
                else if (ae->op == AssignOp::BitOrAssign) opName = "__op_bitor_assign";
                else if (ae->op == AssignOp::BitXorAssign) opName = "__op_bitxor_assign";
                else if (ae->op == AssignOp::ShlAssign) opName = "__op_shl_assign";
                else if (ae->op == AssignOp::ShrAssign) opName = "__op_shr_assign";

                if (!opName.empty()) {
                    if (const auto* opf = lt->obj->findField(opName)) {
                        if (opf->type && opf->type->isFunc() && opf->type->fn) {
                            analyzeFuncBody(opf->type->fn);
                            info_.assignOp[ae.get()] = opf->type->fn;
                            result = opf->type->fn->returnType ? opf->type->fn->returnType : lt;
                            break;
                        }
                    } else if (ae->op != AssignOp::Assign) {
                        diag_.error(ae->loc, "object '" + lt->obj->name + "' does not define compound assignment operator");
                        result = lt;
                        break;
                    }
                }
                if (rt && rt->isObject() && !typesExactMatch(lt, rt)) {
                    diag_.error(ae->loc, "implicit slicing forbidden: cannot assign '" + rt->displayName() + "' to '" + lt->displayName() + "'");
                }
                result = lt;
                break;
            }

            TypePtr rt = analyzeExpr(ae->value, curFunc);
            result = lt;
            break;
        }
        case Expr::Kind::Member: {
            auto me = std::static_pointer_cast<MemberExpr>(expr);
            TypePtr objT = analyzeExpr(me->object, curFunc);
            if (objT && objT->isObject()) {
                if (const auto* fi = objT->obj->findField(me->member)) {
                    if (!canAccessField(*fi, curFunc)) {
                        diag_.error(me->loc, std::string("cannot access ") + accessLabel(fi->access) + " field '" + me->member + "' of '" + objT->obj->name + "'");
                    }
                    result = fi->type;
                } else {
                    diag_.error(me->loc, "object '" + objT->obj->name + "' has no field '" + me->member + "'");
                    result = Type::makeScalar(ScalarKind::Int);
                }
            } else if (objT && objT->isOptional() && objT->optInner && objT->optInner->isObject()) {
                if (const auto* fi = objT->optInner->obj->findField(me->member)) {
                    if (!canAccessField(*fi, curFunc)) {
                        diag_.error(me->loc, std::string("cannot access ") + accessLabel(fi->access) + " field '" + me->member + "' of '" + objT->optInner->obj->name + "'");
                    }
                    result = fi->type;
                } else {
                    diag_.error(me->loc, "object '" + objT->optInner->obj->name + "' has no field '" + me->member + "'");
                    result = Type::makeScalar(ScalarKind::Int);
                }
            } else if (objT && objT->isDynObject()) {
                info_.isDynObjMember[me.get()] = true;
                if (objT->dynBaseObj) {
                    if (const auto* fi = objT->dynBaseObj->findField(me->member)) {
                        if (!canAccessField(*fi, curFunc)) {
                            diag_.error(me->loc, std::string("cannot access ") + accessLabel(fi->access) + " field '" + me->member + "' of '" + objT->dynBaseObj->name + "'");
                        }
                        result = fi->type;
                        break;
                    }
                }
                // Dynamically added field defaults to int32_t in runtime lookup
                result = Type::makeScalar(ScalarKind::Int);
            } else if (objT && objT->kind == Type::Kind::RootObject) {
                diag_.error(me->loc, "blank 'object' has no field '" + me->member + "' (value was moved to its blank parent prototype by 'take')");
                result = Type::makeScalar(ScalarKind::Int);
            } else {
                diag_.error(me->loc, "member access '." + me->member + "' on non-object type '" + (objT ? objT->displayName() : "?") + "'");
                result = Type::makeScalar(ScalarKind::Int);
            }
            break;
        }
        case Expr::Kind::Index: {
            auto ie = std::static_pointer_cast<IndexExpr>(expr);
            TypePtr objT = analyzeExpr(ie->object, curFunc);
            analyzeExpr(ie->index, curFunc);
            if (objT && objT->isArray() && objT->arr) {
                result = objT->arr->elemType;
            } else if (objT && objT->isObject() && objT->obj) {
                if (const auto* opf = objT->obj->findField("__op_index")) {
                    if (opf->type && opf->type->isFunc() && opf->type->fn) {
                        analyzeFuncBody(opf->type->fn);
                        info_.indexOp[ie.get()] = opf->type->fn;
                        result = opf->type->fn->returnType ? opf->type->fn->returnType : Type::makeScalar(ScalarKind::Int);
                        break;
                    }
                }
                diag_.error(ie->loc, "object '" + objT->obj->name + "' does not define 'operator[]'");
                result = Type::makeScalar(ScalarKind::Int);
            } else {
                diag_.error(ie->loc, "indexing on non-array type '" + (objT ? objT->displayName() : "?") + "'");
                result = Type::makeScalar(ScalarKind::Int);
            }
            break;
        }
        case Expr::Kind::Call: {
            auto ce = std::static_pointer_cast<CallExpr>(expr);
            // Compiler semantic `typeof(expr)`
            if (ce->callee->kind == Expr::Kind::Ident) {
                std::string cname = std::static_pointer_cast<IdentExpr>(ce->callee)->name;
                if (cname == "typeof" && ce->args.size() == 1) {
                    TypePtr at = analyzeExpr(ce->args[0], curFunc);
                    result = at ? at : Type::makeRoot(Type::Kind::Meta);
                    break;
                }
            }

            // Check method call: `obj.method(args)`
            if (ce->callee->kind == Expr::Kind::Member) {
                auto me = std::static_pointer_cast<MemberExpr>(ce->callee);
                TypePtr objT = analyzeExpr(me->object, curFunc);
                if (objT && objT->isObject()) {
                    const auto* fi = objT->obj->findField(me->member);
                    if (!fi || !fi->type || !fi->type->isFunc()) {
                        diag_.error(ce->loc, "'" + me->member + "' is not a callable method on '" + objT->obj->name + "'");
                        result = Type::makeScalar(ScalarKind::Void);
                        break;
                    }
                    if (!canAccessField(*fi, curFunc)) {
                        diag_.error(ce->loc, std::string("cannot call ") + accessLabel(fi->access) + " method '" + me->member + "' of '" + objT->obj->name + "'");
                    }
                    auto methodFn = fi->type->fn;
                    analyzeFuncBody(methodFn);
                    info_.resolvedCalls[ce.get()] = methodFn;
                    info_.isMethodCall[ce.get()] = true;

                    // Desugared args: (self, args...)
                    std::vector<ExprPtr> fullArgs;
                    bool hasSelf = (!methodFn->params.empty() && methodFn->params[0].isSelf);
                    if (hasSelf) fullArgs.push_back(me->object);
                    for (const auto& a : ce->args) {
                        analyzeExpr(a, curFunc);
                        fullArgs.push_back(a);
                    }
                    checkCallExclusivity(fullArgs, methodFn->params, ce->loc);
                    result = methodFn->returnType ? methodFn->returnType : Type::makeScalar(ScalarKind::Void);
                    break;
                }
            }

            // Normal function or DynFunc call (with overload resolution & generic specialization)
            TypePtr calleeT = analyzeExpr(ce->callee, curFunc);
            std::vector<TypePtr> argTypes;
            for (const auto& a : ce->args) {
                argTypes.push_back(analyzeExpr(a, curFunc));
            }

            FuncProtoPtr targetFn;
            if (calleeT && calleeT->isFunc()) {
                targetFn = calleeT->fn;

                // If calling a generic function (`in T`, `scalar`, `structural`), specialize & cache it!
                if (targetFn->isGenericMeta) {
                    targetFn = specializeGenericFunc(targetFn, ce->args, argTypes, ce->loc);
                    info_.resolvedCalls[ce.get()] = targetFn;
                    result = targetFn->returnType ? targetFn->returnType : Type::makeScalar(ScalarKind::Void);
                    break;
                }

                info_.resolvedCalls[ce.get()] = targetFn;
            } else if (calleeT && calleeT->isDynFunc()) {
                targetFn = calleeT->dynBaseFunc;
                info_.resolvedCalls[ce.get()] = targetFn;
                info_.isDynFuncCall[ce.get()] = true;
            } else {
                diag_.error(ce->loc, "expression is not callable");
                result = Type::makeScalar(ScalarKind::Int);
                break;
            }

            analyzeFuncBody(targetFn);

            // Check argument count (accounting for defaults)
            size_t minArgs = 0;
            for (const auto& p : targetFn->params) {
                if (!p.defaultExpr && !p.defaultVal.isKnown()) ++minArgs;
            }
            if (ce->args.size() < minArgs || ce->args.size() > targetFn->params.size()) {
                diag_.error(ce->loc, "call to '" + targetFn->name + "' expects " + std::to_string(minArgs) +
                            ".." + std::to_string(targetFn->params.size()) + " arguments, got " + std::to_string(ce->args.size()));
            }

            // Check parameter types (exact vs Type+ structural matching)
            for (size_t i = 0; i < ce->args.size() && i < targetFn->params.size(); ++i) {
                const auto& p = targetFn->params[i];
                const auto& at = argTypes[i];
                if (!p.type || !at) continue;
                if (p.isStructuralPlus) {
                    if (!matchesStructuralPlus(at, p.type)) {
                        diag_.error(ce->args[i]->loc, "argument of type '" + at->displayName() +
                                    "' does not structurally match '" + p.type->displayName() + "+'");
                    }
                } else if (p.type->isOptional()) {
                    if (!at->isNone() && !typesExactMatch(at, p.type) && !typesExactMatch(at, p.type->optInner)) {
                        diag_.error(ce->args[i]->loc, "argument type mismatch: expected '" +
                                    p.type->displayName() + "', got '" + at->displayName() + "'");
                    }
                } else {
                    bool isOptUnwrap = (at->isOptional() && typesExactMatch(at->optInner, p.type));
                    if (!typesExactMatch(at, p.type) && !isOptUnwrap) {
                        diag_.error(ce->args[i]->loc, "argument type mismatch (implicit slicing forbidden): expected '" +
                                    p.type->displayName() + "', got '" + at->displayName() + "'");
                    }
                }
            }

            checkCallExclusivity(ce->args, targetFn->params, ce->loc);
            result = targetFn->returnType ? targetFn->returnType : Type::makeScalar(ScalarKind::Void);
            break;
        }
        case Expr::Kind::Func: {
            auto fexpr = std::static_pointer_cast<FuncExpr>(expr);
            FuncProtoPtr baseFn = nullptr;
            if (!fexpr->baseProto.empty()) {
                auto* bsym = lookupVar(fexpr->baseProto);
                if (bsym && bsym->type) {
                    if (bsym->type->isFunc()) baseFn = bsym->type->fn;
                    else if (bsym->type->isDynFunc()) baseFn = bsym->type->dynBaseFunc;
                }
            }
            auto fn = buildFuncProto(baseFn, fexpr, "lambda_" + std::to_string(nextFuncId_), nullptr);
            analyzeFuncBody(fn);
            result = Type::makeFunc(fn);
            break;
        }
        case Expr::Kind::Patch: {
            auto pe = std::static_pointer_cast<PatchExpr>(expr);
            if (!pe->baseProtos.empty()) {
                if (pe->baseProtos[0] == "object") {
                    // Temporary anonymous object literal: `object { a, b, c }` or `object { int x : 1 }`
                    auto anon = std::make_shared<ObjectProto>();
                    anon->name = "AnonObj_" + std::to_string(nextObjId_);
                    for (const auto& item : pe->items) {
                        if (item.kind == PatchItem::Kind::Field && item.value) {
                            TypePtr ft = analyzeExpr(item.value, curFunc);
                            FieldInfo fi;
                            fi.name = item.name;
                            fi.type = ft;
                            fi.defaultExpr = item.value;
                            anon->fields.push_back(std::move(fi));
                        }
                    }
                    result = Type::makeObject(registerObject(anon));
                    break;
                }
                if (pe->baseProtos[0] == "array") {
                    // Fresh array expression: `array { type: int, len: 10 }`
                    auto arr = buildArrayProto(nullptr, pe, "ArrExpr_" + std::to_string(nextArrId_), curFunc);
                    result = Type::makeArray(arr);
                    break;
                }
                auto* sym = lookupVar(pe->baseProtos[0]);
                if (sym && sym->type && sym->type->isArray()) {
                    // Array clone-and-patch expression: `buf { len: 10 }`
                    auto arr = buildArrayProto(sym->type->arr, pe, sym->name + "_patch", curFunc);
                    result = Type::makeArray(arr);
                    break;
                }
                if (sym && sym->type && sym->type->isObject()) {
                    bool hasStructural = false;
                    for (const auto& item : pe->items) {
                        if (item.kind == PatchItem::Kind::Remove || !item.protoNames.empty()) {
                            hasStructural = true;
                            break;
                        }
                    }
                    for (const auto& item : pe->items) {
                        if (item.value) analyzeExpr(item.value, curFunc);
                    }
                    if (!hasStructural) {
                        result = sym->type;
                    } else {
                        auto derived = applyObjectPatch(sym->type->obj, pe, sym->name + "_patch", false);
                        result = Type::makeObject(registerObject(derived));
                    }
                    break;
                }
            }
            for (const auto& item : pe->items) {
                if (item.value) analyzeExpr(item.value, curFunc);
            }
            result = Type::makeScalar(ScalarKind::Void);
            break;
        }
        case Expr::Kind::ArrayLit: {
            auto al = std::static_pointer_cast<ArrayLitExpr>(expr);
            TypePtr elemT = nullptr;
            for (const auto& el : al->elements) {
                TypePtr et = analyzeExpr(el, curFunc);
                if (!elemT && et) elemT = et;
            }
            if (elemT && !al->elements.empty()) {
                auto ap = std::make_shared<ArrayProto>();
                ap->name = "array_lit";
                ap->elemType = elemT;
                ap->hasStaticLen = true;
                ap->staticLen = static_cast<int64_t>(al->elements.size());
                result = Type::makeArray(registerArray(ap));
            } else {
                result = Type::makeScalar(ScalarKind::Void);
            }
            break;
        }
        default:
            result = Type::makeScalar(ScalarKind::Void);
            break;
    }

    info_.exprTypes[expr.get()] = result;
    return result;
}

// ==================== Compile-Time Staging Evaluator ====================

ExprPtr Sema::spliceExpr(const ExprPtr& expr, EvalContext& ctx) {
    if (!expr) return nullptr;
    switch (expr->kind) {
        case Expr::Kind::DynamicMember: {
            auto dm = std::static_pointer_cast<DynamicMemberExpr>(expr);
            auto obj = spliceExpr(dm->object, ctx);
            ConstVal fv = evalExprConst(dm->fieldExpr, ctx);
            if (fv.isString()) {
                return std::make_shared<MemberExpr>(dm->loc, obj, fv.asString());
            }
            ctx.aborted = true;
            ctx.abortReason = "dynamic field splice did not evaluate to a field name";
            return expr;
        }
        case Expr::Kind::Assign: {
            auto a = std::static_pointer_cast<AssignExpr>(expr);
            return std::make_shared<AssignExpr>(a->loc, a->op, spliceExpr(a->target, ctx), spliceExpr(a->value, ctx));
        }
        case Expr::Kind::Binary: {
            auto b = std::static_pointer_cast<BinaryExpr>(expr);
            return std::make_shared<BinaryExpr>(b->loc, b->op, spliceExpr(b->lhs, ctx), spliceExpr(b->rhs, ctx));
        }
        case Expr::Kind::Unary: {
            auto u = std::static_pointer_cast<UnaryExpr>(expr);
            return std::make_shared<UnaryExpr>(u->loc, u->op, spliceExpr(u->operand, ctx));
        }
        case Expr::Kind::Member: {
            auto m = std::static_pointer_cast<MemberExpr>(expr);
            if (m->member == "name") {
                ConstVal ov = evalExprConst(m->object, ctx);
                if (ov.isFieldMeta()) {
                    return std::make_shared<StringLitExpr>(m->loc, ov.asFieldMeta().name);
                }
            }
            return std::make_shared<MemberExpr>(m->loc, spliceExpr(m->object, ctx), m->member);
        }
        case Expr::Kind::Index: {
            auto i = std::static_pointer_cast<IndexExpr>(expr);
            return std::make_shared<IndexExpr>(i->loc, spliceExpr(i->object, ctx), spliceExpr(i->index, ctx));
        }
        case Expr::Kind::Call: {
            auto c = std::static_pointer_cast<CallExpr>(expr);
            std::vector<ExprPtr> newArgs;
            for (const auto& a : c->args) newArgs.push_back(spliceExpr(a, ctx));
            return std::make_shared<CallExpr>(c->loc, spliceExpr(c->callee, ctx), std::move(newArgs));
        }
        default:
            return expr;
    }
}

StmtPtr Sema::spliceStmt(const StmtPtr& stmt, EvalContext& ctx) {
    if (!stmt) return nullptr;
    switch (stmt->kind) {
        case Stmt::Kind::Expr: {
            auto es = std::static_pointer_cast<ExprStmt>(stmt);
            return std::make_shared<ExprStmt>(es->loc, spliceExpr(es->expr, ctx));
        }
        case Stmt::Kind::Block: {
            auto bs = std::static_pointer_cast<BlockStmt>(stmt);
            std::vector<StmtPtr> out;
            for (const auto& s : bs->stmts) out.push_back(spliceStmt(s, ctx));
            return std::make_shared<BlockStmt>(bs->loc, std::move(out));
        }
        case Stmt::Kind::Return: {
            auto rs = std::static_pointer_cast<ReturnStmt>(stmt);
            return std::make_shared<ReturnStmt>(rs->loc, spliceExpr(rs->value, ctx));
        }
        case Stmt::Kind::Decl: {
            auto ds = std::static_pointer_cast<DeclStmt>(stmt);
            return std::make_shared<DeclStmt>(ds->loc, ds->isConst, ds->isFixed, ds->protoNames, ds->name, spliceExpr(ds->init, ctx));
        }
        case Stmt::Kind::If: {
            auto ifs = std::static_pointer_cast<IfStmt>(stmt);
            return std::make_shared<IfStmt>(ifs->loc, spliceExpr(ifs->cond, ctx), spliceStmt(ifs->thenBranch, ctx), spliceStmt(ifs->elseBranch, ctx));
        }
        case Stmt::Kind::While: {
            auto ws = std::static_pointer_cast<WhileStmt>(stmt);
            return std::make_shared<WhileStmt>(ws->loc, spliceExpr(ws->cond, ctx), spliceStmt(ws->body, ctx));
        }
        default:
            return stmt;
    }
}

ConstVal Sema::evalExprConst(const ExprPtr& expr, EvalContext& ctx) {
    ConstVal none;
    if (!expr || ctx.aborted) return none;
    if (++ctx.steps > ctx.maxSteps) {
        ctx.aborted = true;
        ctx.abortReason = "compile-time evaluation exceeded step budget (" + std::to_string(ctx.maxSteps) + ")";
        return none;
    }

    switch (expr->kind) {
        case Expr::Kind::IntLit: {
            ConstVal v;
            v.data = std::static_pointer_cast<IntLitExpr>(expr)->value;
            return v;
        }
        case Expr::Kind::DoubleLit: {
            ConstVal v;
            v.data = std::static_pointer_cast<DoubleLitExpr>(expr)->value;
            return v;
        }
        case Expr::Kind::CharLit: {
            ConstVal v;
            v.data = int64_t(std::static_pointer_cast<CharLitExpr>(expr)->value);
            return v;
        }
        case Expr::Kind::BoolLit: {
            ConstVal v;
            v.data = int64_t(std::static_pointer_cast<BoolLitExpr>(expr)->value ? 1 : 0);
            return v;
        }
        case Expr::Kind::NoneLit: {
            ConstVal v;
            v.data = Type::makeNone();
            return v;
        }
        case Expr::Kind::StringLit: {
            ConstVal v;
            v.data = std::static_pointer_cast<StringLitExpr>(expr)->value;
            return v;
        }
        case Expr::Kind::Ident: {
            std::string name = std::static_pointer_cast<IdentExpr>(expr)->name;
            if (auto* cv = ctx.lookup(name)) return *cv;
            if (auto* sym = lookupVar(name)) {
                if ((sym->isConst || sym->isFixed) && sym->constVal.isKnown()) return sym->constVal;
                if (sym->isPrototypeOnly && sym->type) {
                    ConstVal v;
                    v.data = sym->type;
                    return v;
                }
                ctx.aborted = true;
                ctx.abortReason = "depends on runtime variable '" + name + "'";
                return none;
            }
            ctx.aborted = true;
            ctx.abortReason = "unknown identifier '" + name + "' during compile-time evaluation";
            return none;
        }
        case Expr::Kind::Unary: {
            auto ue = std::static_pointer_cast<UnaryExpr>(expr);
            ConstVal op = evalExprConst(ue->operand, ctx);
            if (!op.isKnown() || ctx.aborted) return none;
            ConstVal res;
            if (op.isInt()) {
                int64_t x = op.asInt();
                switch (ue->op) {
                    case UnaryOp::Neg: res.data = -x; break;
                    case UnaryOp::Pos: res.data = x; break;
                    case UnaryOp::Not: res.data = int64_t(x == 0 ? 1 : 0); break;
                    case UnaryOp::BitNot: res.data = ~x; break;
                    default: ctx.aborted = true; return none;
                }
                return res;
            }
            if (op.isDouble()) {
                double x = op.asDouble();
                if (ue->op == UnaryOp::Neg) res.data = -x;
                else if (ue->op == UnaryOp::Pos) res.data = x;
                else { ctx.aborted = true; return none; }
                return res;
            }
            return none;
        }
        case Expr::Kind::Binary: {
            auto be = std::static_pointer_cast<BinaryExpr>(expr);
            ConstVal l = evalExprConst(be->lhs, ctx);
            ConstVal r = evalExprConst(be->rhs, ctx);
            if (!l.isKnown() || !r.isKnown() || ctx.aborted) return none;
            ConstVal res;
            if (l.isType() && r.isType()) {
                auto matchTypeOrCategory = [&](const TypePtr& a, const TypePtr& b) -> bool {
                    if (typesStrictEqual(a, b)) return true;
                    if (b->kind == Type::Kind::ConstraintScalar && a->isScalar()) return true;
                    if (a->kind == Type::Kind::ConstraintScalar && b->isScalar()) return true;
                    if (b->kind == Type::Kind::ConstraintStructural && a->isStructuralValue()) return true;
                    if (a->kind == Type::Kind::ConstraintStructural && b->isStructuralValue()) return true;
                    if (b->kind == Type::Kind::RootObject && a->isObject()) return true;
                    if (a->kind == Type::Kind::RootObject && b->isObject()) return true;
                    return false;
                };
                bool eq = matchTypeOrCategory(l.asType(), r.asType());
                if (be->op == BinaryOp::Eq) { res.data = int64_t(eq ? 1 : 0); return res; }
                if (be->op == BinaryOp::Neq) { res.data = int64_t(eq ? 0 : 1); return res; }
            }
            if (l.isInt() && r.isInt()) {
                int64_t a = l.asInt(), b = r.asInt();
                switch (be->op) {
                    case BinaryOp::Add: res.data = a + b; break;
                    case BinaryOp::Sub: res.data = a - b; break;
                    case BinaryOp::Mul: res.data = a * b; break;
                    case BinaryOp::Div: if (b == 0) { ctx.aborted = true; return none; } res.data = a / b; break;
                    case BinaryOp::Mod: if (b == 0) { ctx.aborted = true; return none; } res.data = a % b; break;
                    case BinaryOp::Eq: res.data = int64_t(a == b); break;
                    case BinaryOp::Neq: res.data = int64_t(a != b); break;
                    case BinaryOp::Lt: res.data = int64_t(a < b); break;
                    case BinaryOp::Le: res.data = int64_t(a <= b); break;
                    case BinaryOp::Gt: res.data = int64_t(a > b); break;
                    case BinaryOp::Ge: res.data = int64_t(a >= b); break;
                    case BinaryOp::And: res.data = int64_t(a && b); break;
                    case BinaryOp::Or: res.data = int64_t(a || b); break;
                    case BinaryOp::BitAnd: res.data = a & b; break;
                    case BinaryOp::BitOr: res.data = a | b; break;
                    case BinaryOp::BitXor: res.data = a ^ b; break;
                    case BinaryOp::Shl: res.data = a << b; break;
                    case BinaryOp::Shr: res.data = a >> b; break;
                }
                return res;
            }
            return none;
        }
        case Expr::Kind::Member: {
            auto me = std::static_pointer_cast<MemberExpr>(expr);
            ConstVal obj = evalExprConst(me->object, ctx);
            if (obj.isFieldMeta()) {
                if (me->member == "name") {
                    ConstVal v;
                    v.data = obj.asFieldMeta().name;
                    return v;
                }
            }
            if (obj.isObjectVal()) {
                auto it = obj.asObjectVal().fields.find(me->member);
                if (it != obj.asObjectVal().fields.end()) return *it->second;
            }
            return none;
        }
        case Expr::Kind::StmtValue: {
            auto sv = std::static_pointer_cast<StmtValueExpr>(expr);
            StmtListVal sl;
            for (const auto& s : sv->stmts) {
                sl.stmts.push_back(spliceStmt(s, ctx));
            }
            ConstVal res;
            res.data = std::move(sl);
            return res;
        }
        case Expr::Kind::Patch: {
            auto pe = std::static_pointer_cast<PatchExpr>(expr);
            // Push compile-time frame bindings into a temporary scope so `T` resolves during applyObjectPatch!
            pushScope();
            for (const auto& frame : ctx.frames) {
                for (const auto& [k, v] : frame) {
                    VarSymbol tmp;
                    tmp.name = k;
                    tmp.cName = k;
                    tmp.isConst = true;
                    tmp.constVal = v;
                    if (v.isType()) {
                        tmp.type = v.asType();
                        tmp.isPrototypeOnly = true;
                    } else if (v.isInt()) {
                        tmp.type = Type::makeScalar(ScalarKind::Int, v);
                    }
                    declareVar(std::move(tmp));
                }
            }

            ObjectProtoPtr baseObj;
            if (!pe->baseProtos.empty()) {
                auto* bsym = lookupVar(pe->baseProtos[0]);
                if (bsym && bsym->type && bsym->type->isObject()) {
                    baseObj = bsym->type->obj;
                }
            }

            bool isMetaObjectLiteral = (!pe->baseProtos.empty() && pe->baseProtos[0] == "object");
            if (isMetaObjectLiteral) {
                auto obj = applyObjectPatch(nullptr, pe, "GenObj_" + std::to_string(nextObjId_), false);
                // Capture compile-time environment into all methods of this generated object!
                for (auto& f : obj->fields) {
                    if (f.type && f.type->isFunc() && f.type->fn) {
                        for (const auto& frame : ctx.frames) {
                            for (const auto& [k, v] : frame) {
                                f.type->fn->capturedEnv[k] = v;
                            }
                        }
                    }
                }
                popScope();
                ConstVal res;
                res.data = Type::makeObject(registerObject(obj));
                return res;
            }

            if (baseObj) {
                // Value construction of an object at compile time (e.g. `return Pos { x: n, y: 2 };`)
                ObjectConstVal ov;
                ov.proto = baseObj;
                for (const auto& f : baseObj->fields) {
                    if (!f.isStaticMethod) {
                        ov.fields[f.name] = std::make_shared<ConstVal>(f.defaultVal);
                    }
                }
                for (const auto& item : pe->items) {
                    if (item.value) {
                        ConstVal fv = evalExprConst(item.value, ctx);
                        if (!fv.isKnown() || ctx.aborted) { popScope(); return none; }
                        ov.fields[item.name] = std::make_shared<ConstVal>(fv);
                    }
                }
                popScope();
                ConstVal res;
                res.data = std::move(ov);
                return res;
            }

            popScope();
            return none;
        }
        case Expr::Kind::Call: {
            auto ce = std::static_pointer_cast<CallExpr>(expr);
            // Compiler semantic `typeof(expr)` — resolves purely at compile time!
            if (ce->callee->kind == Expr::Kind::Ident &&
                std::static_pointer_cast<IdentExpr>(ce->callee)->name == "typeof" &&
                ce->args.size() == 1) {
                const auto& arg = ce->args[0];
                if (arg->kind == Expr::Kind::NoneLit) {
                    ConstVal res;
                    res.data = Type::makeNone();
                    return res;
                }
                if (arg->kind == Expr::Kind::Ident) {
                    std::string vname = std::static_pointer_cast<IdentExpr>(arg)->name;
                    if (auto* tv = ctx.lookup("__typeof_" + vname)) {
                        return *tv;
                    }
                    if (auto* sym = lookupVar(vname)) {
                        if (sym->type) {
                            ConstVal res;
                            res.data = sym->type;
                            return res;
                        }
                    }
                }
                auto it = info_.exprTypes.find(arg.get());
                if (it != info_.exprTypes.end() && it->second) {
                    ConstVal res;
                    res.data = it->second;
                    return res;
                }
                ctx.aborted = true;
                ctx.abortReason = "cannot determine compile-time type for 'typeof'";
                return none;
            }
            // Check `ResetFn.body.append(stmt { ... })`
            if (ce->callee->kind == Expr::Kind::Member) {
                auto me = std::static_pointer_cast<MemberExpr>(ce->callee);
                if (me->member == "append" && me->object->kind == Expr::Kind::Member) {
                    auto slotAccess = std::static_pointer_cast<MemberExpr>(me->object);
                    if (slotAccess->object->kind == Expr::Kind::Ident) {
                        std::string fnVar = std::static_pointer_cast<IdentExpr>(slotAccess->object)->name;
                        std::string slotName = slotAccess->member;
                        if (auto* cv = ctx.lookup(fnVar)) {
                            if (cv->isType() && cv->asType()->isFunc() && !ce->args.empty()) {
                                ConstVal stmtArg = evalExprConst(ce->args[0], ctx);
                                if (stmtArg.isStmtList()) {
                                    auto fn = cv->asType()->fn;
                                    bool found = false;
                                    for (auto& sl : fn->slots) {
                                        if (sl.label == slotName) {
                                            for (const auto& st : stmtArg.asStmtList().stmts) {
                                                sl.stmts.push_back(st);
                                            }
                                            found = true;
                                            break;
                                        }
                                    }
                                    if (!found) {
                                        ResolvedSlot rs;
                                        rs.label = slotName;
                                        rs.stmts = stmtArg.asStmtList().stmts;
                                        fn->slots.push_back(std::move(rs));
                                    }
                                    fn->rebuildFlattened();
                                    return none;
                                }
                            }
                        }
                    }
                }
            }

            // Regular compile-time function call
            ConstVal calleeVal = evalExprConst(ce->callee, ctx);
            if (!calleeVal.isType() || !calleeVal.asType()->isFunc()) {
                ctx.aborted = true;
                return none;
            }
            std::vector<ConstVal> argVals;
            for (const auto& a : ce->args) {
                ConstVal av = evalExprConst(a, ctx);
                if (!av.isKnown() || ctx.aborted) return none;
                argVals.push_back(std::move(av));
            }
            return evalFuncCallConst(calleeVal.asType()->fn, argVals, ce->loc, ctx);
        }
        case Expr::Kind::Assign: {
            auto ae = std::static_pointer_cast<AssignExpr>(expr);
            if (!ae->target || ae->target->kind != Expr::Kind::Ident) {
                ctx.aborted = true;
                return none;
            }
            std::string vname = std::static_pointer_cast<IdentExpr>(ae->target)->name;
            ConstVal rhs = evalExprConst(ae->value, ctx);
            if (ctx.aborted || !rhs.isKnown()) return none;
            ConstVal* lhs = ctx.lookup(vname);
            if (!lhs) { ctx.aborted = true; return none; }
            if (ae->op == AssignOp::Assign) {
                *lhs = rhs;
                return *lhs;
            }
            if ((lhs->isInt() || lhs->isDouble()) && (rhs.isInt() || rhs.isDouble())) {
                if (lhs->isDouble() || rhs.isDouble()) {
                    double a = lhs->isDouble() ? lhs->asDouble() : static_cast<double>(lhs->asInt());
                    double b = rhs.isDouble() ? rhs.asDouble() : static_cast<double>(rhs.asInt());
                    double r = a;
                    switch (ae->op) {
                        case AssignOp::AddAssign: r = a + b; break;
                        case AssignOp::SubAssign: r = a - b; break;
                        case AssignOp::MulAssign: r = a * b; break;
                        case AssignOp::DivAssign: if (b == 0.0) { ctx.aborted = true; return none; } r = a / b; break;
                        default: ctx.aborted = true; return none;
                    }
                    lhs->data = r;
                    return *lhs;
                } else {
                    int64_t a = lhs->asInt();
                    int64_t b = rhs.asInt();
                    int64_t r = a;
                    switch (ae->op) {
                        case AssignOp::AddAssign: r = a + b; break;
                        case AssignOp::SubAssign: r = a - b; break;
                        case AssignOp::MulAssign: r = a * b; break;
                        case AssignOp::DivAssign: if (b == 0) { ctx.aborted = true; return none; } r = a / b; break;
                        case AssignOp::ModAssign: if (b == 0) { ctx.aborted = true; return none; } r = a % b; break;
                        case AssignOp::BitAndAssign: r = a & b; break;
                        case AssignOp::BitOrAssign:  r = a | b; break;
                        case AssignOp::BitXorAssign: r = a ^ b; break;
                        case AssignOp::ShlAssign:    r = a << b; break;
                        case AssignOp::ShrAssign:    r = a >> b; break;
                        default: ctx.aborted = true; return none;
                    }
                    lhs->data = r;
                    return *lhs;
                }
            }
            ctx.aborted = true;
            return none;
        }
        default:
            ctx.aborted = true;
            return none;
    }
}

void Sema::evalStmtConst(const StmtPtr& stmt, EvalContext& ctx) {
    if (!stmt || ctx.aborted || ctx.hasReturned) return;
    if (++ctx.steps > ctx.maxSteps) {
        ctx.aborted = true;
        ctx.abortReason = "compile-time evaluation exceeded step budget";
        return;
    }

    switch (stmt->kind) {
        case Stmt::Kind::Block:
            ctx.frames.emplace_back();
            for (const auto& s : std::static_pointer_cast<BlockStmt>(stmt)->stmts) {
                evalStmtConst(s, ctx);
                if (ctx.aborted || ctx.hasReturned) break;
            }
            ctx.frames.pop_back();
            break;
        case Stmt::Kind::Decl: {
            auto ds = std::static_pointer_cast<DeclStmt>(stmt);
            // Inside meta-function: `func ResetFn = (inout Template target) { body: {} };`
            if (ds->protoNames.size() == 1 && ds->protoNames[0] == "func" &&
                ds->init && ds->init->kind == Expr::Kind::Func) {
                // Push frame bindings to scope so `Template` resolves to `Pos3D`!
                pushScope();
                for (const auto& frame : ctx.frames) {
                    for (const auto& [k, v] : frame) {
                        VarSymbol tmp;
                        tmp.name = k;
                        tmp.cName = k;
                        tmp.isConst = true;
                        tmp.constVal = v;
                        if (v.isType()) {
                            tmp.type = v.asType();
                            tmp.isPrototypeOnly = true;
                        }
                        declareVar(std::move(tmp));
                    }
                }
                auto fn = buildFuncProto(nullptr, std::static_pointer_cast<FuncExpr>(ds->init), ds->name, nullptr);
                popScope();
                ConstVal v;
                v.data = Type::makeFunc(fn);
                ctx.frames.back()[ds->name] = std::move(v);
                return;
            }
            if (ds->init) {
                ConstVal v = evalExprConst(ds->init, ctx);
                if (!ctx.aborted) {
                    ctx.frames.back()[ds->name] = std::move(v);
                }
            }
            break;
        }
        case Stmt::Kind::Expr:
            evalExprConst(std::static_pointer_cast<ExprStmt>(stmt)->expr, ctx);
            break;
        case Stmt::Kind::Return: {
            auto rs = std::static_pointer_cast<ReturnStmt>(stmt);
            if (rs->value) {
                ctx.returnVal = evalExprConst(rs->value, ctx);
            }
            ctx.hasReturned = true;
            break;
        }
        case Stmt::Kind::If: {
            auto ifs = std::static_pointer_cast<IfStmt>(stmt);
            ConstVal c = evalExprConst(ifs->cond, ctx);
            if (c.isInt() && !ctx.aborted) {
                if (c.asInt() != 0) evalStmtConst(ifs->thenBranch, ctx);
                else if (ifs->elseBranch) evalStmtConst(ifs->elseBranch, ctx);
            } else {
                ctx.aborted = true;
            }
            break;
        }
        case Stmt::Kind::ForIn: {
            auto fi = std::static_pointer_cast<ForInStmt>(stmt);
            // Expect `Template.fields`
            if (fi->iterable && fi->iterable->kind == Expr::Kind::Member) {
                auto me = std::static_pointer_cast<MemberExpr>(fi->iterable);
                if (me->member == "fields") {
                    ConstVal targetVal = evalExprConst(me->object, ctx);
                    if (targetVal.isType() && targetVal.asType()->isObject()) {
                        auto obj = targetVal.asType()->obj;
                        for (const auto& field : obj->fields) {
                            if (field.isStaticMethod || field.access != AccessLevel::Public) continue;
                            ctx.frames.emplace_back();
                            ConstVal fm;
                            fm.data = FieldMetaVal{field.name, field.type};
                            ctx.frames.back()[fi->varName] = std::move(fm);
                            evalStmtConst(fi->body, ctx);
                            ctx.frames.pop_back();
                            if (ctx.aborted || ctx.hasReturned) break;
                        }
                        return;
                    }
                }
            }
            ctx.aborted = true;
            ctx.abortReason = "invalid iterable in compile-time 'for-in' loop";
            break;
        }
        case Stmt::Kind::InlineC:
        case Stmt::Kind::InlineAsm:
            ctx.aborted = true;
            ctx.abortReason = "inline 'c'/'asm' block has runtime side effects";
            break;
        default:
            ctx.aborted = true;
            ctx.abortReason = "unsupported statement in compile-time evaluation";
            break;
    }
}

ConstVal Sema::evalFuncCallConst(const FuncProtoPtr& fn, const std::vector<ConstVal>& argVals,
                                 const SourceLoc& /*callLoc*/, EvalContext& ctx) {
    ConstVal none;
    if (!fn || ctx.aborted) return none;
    fn->rebuildFlattened();

    bool prevReturned = ctx.hasReturned;
    ConstVal prevRetVal = ctx.returnVal;
    ctx.hasReturned = false;
    ctx.returnVal = ConstVal{};

    ctx.frames.emplace_back();
    for (size_t i = 0; i < fn->params.size(); ++i) {
        if (i < argVals.size()) {
            ctx.frames.back()[fn->params[i].name] = argVals[i];
        } else if (fn->params[i].defaultVal.isKnown()) {
            ctx.frames.back()[fn->params[i].name] = fn->params[i].defaultVal;
        }
    }

    for (const auto& st : fn->flattenedStmts) {
        evalStmtConst(st, ctx);
        if (ctx.aborted || ctx.hasReturned) break;
    }

    ConstVal result = ctx.returnVal;
    ctx.frames.pop_back();
    ctx.hasReturned = prevReturned;
    ctx.returnVal = prevRetVal;
    return result;
}

} // namespace yvpl
