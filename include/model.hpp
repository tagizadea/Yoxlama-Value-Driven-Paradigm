#pragma once

#include "ast.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

namespace yvpl {

struct Type;
struct ObjectProto;
struct ArrayProto;
struct FuncProto;

using TypePtr = std::shared_ptr<Type>;
using ObjectProtoPtr = std::shared_ptr<ObjectProto>;
using ArrayProtoPtr = std::shared_ptr<ArrayProto>;
using FuncProtoPtr = std::shared_ptr<FuncProto>;

enum class Tier {
    Tier1_Static,
    Tier2_Union,
    Tier3_Runtime
};

enum class ScalarKind {
    Int,
    Long,
    Char,
    Double,
    Bool,
    String,
    Void
};

struct ConstVal;

struct FieldMetaVal {
    std::string name;
    TypePtr type;
};

struct StmtListVal {
    std::vector<StmtPtr> stmts;
};

struct ObjectConstVal {
    ObjectProtoPtr proto;
    std::unordered_map<std::string, std::shared_ptr<ConstVal>> fields;
};

struct ConstVal {
    using Variant = std::variant<
        std::monostate,
        int64_t,
        double,
        std::string,
        TypePtr,
        StmtListVal,
        FieldMetaVal,
        ObjectConstVal
    >;
    Variant data;

    bool isKnown() const { return !std::holds_alternative<std::monostate>(data); }
    bool isInt() const { return std::holds_alternative<int64_t>(data); }
    bool isDouble() const { return std::holds_alternative<double>(data); }
    bool isString() const { return std::holds_alternative<std::string>(data); }
    bool isType() const { return std::holds_alternative<TypePtr>(data); }
    bool isStmtList() const { return std::holds_alternative<StmtListVal>(data); }
    bool isFieldMeta() const { return std::holds_alternative<FieldMetaVal>(data); }
    bool isObjectVal() const { return std::holds_alternative<ObjectConstVal>(data); }

    int64_t asInt() const { return std::get<int64_t>(data); }
    double asDouble() const { return std::get<double>(data); }
    const std::string& asString() const { return std::get<std::string>(data); }
    TypePtr asType() const { return std::get<TypePtr>(data); }
    const StmtListVal& asStmtList() const { return std::get<StmtListVal>(data); }
    const FieldMetaVal& asFieldMeta() const { return std::get<FieldMetaVal>(data); }
    const ObjectConstVal& asObjectVal() const { return std::get<ObjectConstVal>(data); }
};

struct FieldInfo {
    std::string name;
    TypePtr type;
    bool isConst = false;
    AccessLevel access = AccessLevel::Public;
    bool isStaticMethod = false; // const func -> 0 bytes in struct
    bool isSelfTyped = false;    // `self?` field -> rebinds to derived prototype when cloned
    const ObjectProto* ownerObj = nullptr; // prototype that originally declared this field
    ConstVal defaultVal;
    ExprPtr defaultExpr;
};

struct ObjectProto {
    int id = 0;
    std::string name;
    std::vector<FieldInfo> fields;
    std::vector<ObjectProtoPtr> ancestors;

    const FieldInfo* findField(const std::string& fname) const {
        for (const auto& f : fields) {
            if (f.name == fname) return &f;
        }
        return nullptr;
    }

    FieldInfo* findFieldMut(const std::string& fname) {
        for (auto& f : fields) {
            if (f.name == fname) return &f;
        }
        return nullptr;
    }

    bool hasDynamicResources() const;
};

struct ArrayProto {
    int id = 0;
    std::string name;
    TypePtr elemType;
    bool hasStaticLen = false;
    int64_t staticLen = 0;
    ExprPtr lenExpr;
};

struct ResolvedParam {
    PassMode mode = PassMode::In;
    TypePtr type;               // nullptr if generic/meta param
    bool isStructuralPlus = false;
    bool isSelf = false;
    std::string name;
    ExprPtr defaultExpr;
    ConstVal defaultVal;
};

struct ResolvedSlot {
    std::string label;
    std::vector<StmtPtr> beforeStmts;
    std::vector<StmtPtr> stmts;
    std::vector<StmtPtr> afterStmts;
};

struct FuncProto {
    int id = 0;
    std::string name;
    std::string cName;
    std::vector<ResolvedParam> params;
    std::vector<ResolvedSlot> slots;
    TypePtr returnType;
    ObjectProtoPtr ownerObj; // non-null if method inside an object
    bool isGenericMeta = false;
    bool isSlotTableDynamic = false; // true if runtime-patched
    std::unordered_map<std::string, ConstVal> capturedEnv;
    std::vector<StmtPtr> flattenedStmts; // all slots expanded in order

    void rebuildFlattened() {
        flattenedStmts.clear();
        for (const auto& s : slots) {
            for (const auto& st : s.beforeStmts) flattenedStmts.push_back(st);
            for (const auto& st : s.stmts) flattenedStmts.push_back(st);
            for (const auto& st : s.afterStmts) flattenedStmts.push_back(st);
        }
    }
};

struct Type {
    enum class Kind {
        Scalar,
        None,         // 3rd fundamental category: unit/empty value (neither scalar nor structural)
        Optional,     // `Type?`: stack { bool has; T val; } for scalars, owned heap T* for objects
        Object,
        Array,
        Func,
        DynObject,    // Tier 2/3 runtime-shape object
        DynFunc,      // Tier 2/3 runtime-dispatched function (union/slot-table)
        RootObject,   // built-in `object`
        RootArray,    // built-in `array`
        RootFunc,     // built-in `func`
        RootStmt,     // built-in `stmt`
        ConstraintScalar,     // built-in `scalar` generic constraint
        ConstraintStructural, // built-in `structural` generic constraint
        Meta          // generic/compile-time meta value
    };

    Kind kind = Kind::Scalar;
    ScalarKind scalar = ScalarKind::Int;
    ConstVal scalarDefault; // e.g., `const int MaxHP = 100;`
    TypePtr optInner;
    bool optIsHeap = false;
    ObjectProtoPtr obj;
    ArrayProtoPtr arr;
    FuncProtoPtr fn;
    // For DynFunc: base signature + candidate concrete FuncProtos
    FuncProtoPtr dynBaseFunc;
    std::vector<FuncProtoPtr> dynFuncVariants;
    // For DynObject: initial base object proto
    ObjectProtoPtr dynBaseObj;

    bool isScalar() const { return kind == Kind::Scalar; }
    bool isNone() const { return kind == Kind::None; }
    bool isOptional() const { return kind == Kind::Optional; }
    bool isObject() const { return kind == Kind::Object; }
    bool isArray() const { return kind == Kind::Array; }
    bool isFunc() const { return kind == Kind::Func; }
    bool isDynObject() const { return kind == Kind::DynObject; }
    bool isDynFunc() const { return kind == Kind::DynFunc; }
    bool isRootStructural() const {
        return kind == Kind::RootObject || kind == Kind::RootArray ||
               kind == Kind::RootFunc || kind == Kind::RootStmt;
    }
    bool isConstraint() const {
        return kind == Kind::ConstraintScalar || kind == Kind::ConstraintStructural;
    }
    bool isStructuralValue() const {
        return kind == Kind::Object || kind == Kind::Array || kind == Kind::Func ||
               kind == Kind::DynObject || kind == Kind::DynFunc || isRootStructural();
    }

    static TypePtr makeScalar(ScalarKind s, ConstVal def = {}) {
        auto t = std::make_shared<Type>();
        t->kind = Kind::Scalar;
        t->scalar = s;
        t->scalarDefault = std::move(def);
        return t;
    }

    static TypePtr makeNone() {
        auto t = std::make_shared<Type>();
        t->kind = Kind::None;
        return t;
    }

    static TypePtr makeOptional(TypePtr inner) {
        auto t = std::make_shared<Type>();
        t->kind = Kind::Optional;
        t->optIsHeap = (inner && inner->isObject());
        t->optInner = std::move(inner);
        return t;
    }

    static TypePtr makeObject(ObjectProtoPtr o) {
        auto t = std::make_shared<Type>();
        t->kind = Kind::Object;
        t->obj = std::move(o);
        return t;
    }

    static TypePtr makeArray(ArrayProtoPtr a) {
        auto t = std::make_shared<Type>();
        t->kind = Kind::Array;
        t->arr = std::move(a);
        return t;
    }

    static TypePtr makeFunc(FuncProtoPtr f) {
        auto t = std::make_shared<Type>();
        t->kind = Kind::Func;
        t->fn = std::move(f);
        return t;
    }

    static TypePtr makeRoot(Kind k) {
        auto t = std::make_shared<Type>();
        t->kind = k;
        return t;
    }

    static TypePtr makeDynObject(ObjectProtoPtr base) {
        auto t = std::make_shared<Type>();
        t->kind = Kind::DynObject;
        t->dynBaseObj = std::move(base);
        return t;
    }

    static TypePtr makeDynFunc(FuncProtoPtr base) {
        auto t = std::make_shared<Type>();
        t->kind = Kind::DynFunc;
        t->dynBaseFunc = base;
        if (base) t->dynFuncVariants.push_back(base);
        return t;
    }

    std::string displayName() const {
        switch (kind) {
            case Kind::Scalar:
                switch (scalar) {
                    case ScalarKind::Int: return "int";
                    case ScalarKind::Long: return "long";
                    case ScalarKind::Char: return "char";
                    case ScalarKind::Double: return "double";
                    case ScalarKind::Bool: return "bool";
                    case ScalarKind::String: return "string";
                    case ScalarKind::Void: return "void";
                }
                break;
            case Kind::None: return "none";
            case Kind::Optional: return (optInner ? optInner->displayName() : "?") + std::string("?");
            case Kind::Object: return obj ? obj->name : "object";
            case Kind::Array: return arr ? arr->name : "array";
            case Kind::Func: return fn ? fn->name : "func";
            case Kind::DynObject: return (dynBaseObj ? dynBaseObj->name : "object") + std::string(" (dynamic)");
            case Kind::DynFunc: return (dynBaseFunc ? dynBaseFunc->name : "func") + std::string(" (dynamic)");
            case Kind::RootObject: return "object";
            case Kind::RootArray: return "array";
            case Kind::RootFunc: return "func";
            case Kind::RootStmt: return "stmt";
            case Kind::ConstraintScalar: return "scalar";
            case Kind::ConstraintStructural: return "structural";
            case Kind::Meta: return "meta";
        }
        return "<unknown>";
    }
};

inline bool ObjectProto::hasDynamicResources() const {
    for (const auto& f : fields) {
        if (f.isStaticMethod) continue;
        if (!f.type) continue;
        if (f.type->isOptional() && f.type->optIsHeap) return true;
        if (f.type->isArray() && f.type->arr && !f.type->arr->hasStaticLen) return true;
        if (f.type->isDynObject()) return true;
        if (f.type->isObject() && f.type->obj && f.type->obj.get() != this && f.type->obj->hasDynamicResources()) return true;
    }
    return false;
}

struct VarSymbol {
    std::string name;
    std::string cName;
    TypePtr type;
    TypePtr declaredParentType; // declared prototype on LHS (reverted to after `take`)
    bool isConst = false;
    bool isFixed = false;
    bool isParam = false;
    bool isStructuralPlus = false;
    PassMode passMode = PassMode::In;
    Tier tier = Tier::Tier1_Static;
    ConstVal constVal;
    bool isPrototypeOnly = false; // true for pure type/prototype declarations with no runtime storage needed
};

struct RuntimeForInInfo {
    TypePtr iterType;
    TypePtr elemType;
    std::string varCName;
    bool isInOut = false;
    bool isContainer = false;
    FuncProtoPtr sizeFn;
    FuncProtoPtr atFn;
};

// Annotations attached to AST nodes by Sema for CodeGen
struct SemaInfo {
    std::unordered_map<const Expr*, TypePtr> exprTypes;
    std::unordered_map<const Expr*, ConstVal> exprConstVals;
    std::unordered_map<const DeclStmt*, VarSymbol> declSymbols;
    std::unordered_map<const CallExpr*, FuncProtoPtr> resolvedCalls;
    std::unordered_map<const CallExpr*, bool> isMethodCall;
    std::unordered_map<const CallExpr*, bool> isDynFuncCall;
    std::unordered_map<const AssignExpr*, bool> isDynObjPatch;
    std::unordered_map<const AssignExpr*, bool> isDynFuncAssign;
    std::unordered_map<const MemberExpr*, bool> isDynObjMember;
    std::unordered_map<const ForInStmt*, std::vector<StmtPtr>> unrolledForIn;
    std::unordered_map<const ForInStmt*, RuntimeForInInfo> runtimeForIn;

    // Operator overloading desugaring annotations
    std::unordered_map<const DeclStmt*, FuncProtoPtr> declAssignOp;
    std::unordered_map<const DeclStmt*, std::string> runtimeCloneSource; // mutable local object clone (`a.x = 99; a b;`)
    std::unordered_map<const AssignExpr*, FuncProtoPtr> assignOp;
    std::unordered_map<const AssignExpr*, std::pair<FuncProtoPtr, FuncProtoPtr>> indexCompoundOp; // (getFn, setFn) for `vec[i] += val`
    std::unordered_map<const BinaryExpr*, FuncProtoPtr> binaryOp;
    std::unordered_map<const IndexExpr*, FuncProtoPtr> indexOp;

    // All concrete types/functions discovered during compilation (in emission order)
    std::vector<ObjectProtoPtr> allObjects;
    std::vector<ArrayProtoPtr> allArrays;
    std::vector<FuncProtoPtr> allFuncs;
    std::vector<TypePtr> allDynFuncs;
    FuncProtoPtr mainFunc;

    // Global runtime variables (non-prototype top-level values if any)
    std::vector<const DeclStmt*> globalDecls;
};

} // namespace yvpl
