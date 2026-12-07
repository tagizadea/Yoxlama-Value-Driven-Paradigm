#pragma once

#include "diagnostics.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace yvpl {

struct Expr;
struct Stmt;
using ExprPtr = std::shared_ptr<Expr>;
using StmtPtr = std::shared_ptr<Stmt>;

enum class PassMode { In, Inout, Take };

enum class UnaryOp {
    Neg,
    Pos,
    Not,
    BitNot,
    PreInc,
    PreDec,
    PostInc,
    PostDec
};

enum class BinaryOp {
    Add, Sub, Mul, Div, Mod,
    Eq, Neq, Lt, Le, Gt, Ge,
    And, Or,
    BitAnd, BitOr, BitXor, Shl, Shr
};

enum class AssignOp {
    Assign,
    AddAssign,
    SubAssign,
    MulAssign,
    DivAssign,
    ModAssign,
    BitAndAssign,
    BitOrAssign,
    BitXorAssign,
    ShlAssign,
    ShrAssign
};

struct ParamDecl {
    SourceLoc loc;
    PassMode mode = PassMode::In;
    std::string typeName;        // empty if untyped (e.g. `inout self`, `in T`)
    bool isStructuralPlus = false;
    bool isOptional = false;
    std::string name;
    ExprPtr defaultValue;        // optional
};

struct FuncSlotItem {
    enum class Kind { Normal, Before, After, Unlabeled };
    SourceLoc loc;
    Kind kind = Kind::Normal;
    std::string label;           // e.g., "setup", "mitigate", "body"
    std::vector<StmtPtr> stmts;
};

enum class AccessLevel { Public, Protected, Private };

struct PatchItem {
    enum class Kind { Field, Remove };
    SourceLoc loc;
    Kind kind = Kind::Field;
    bool isConst = false;
    bool isFixed = false;
    bool isOptional = false;
    AccessLevel access = AccessLevel::Public;
    std::vector<std::string> protoNames; // empty if overriding existing field: `x: 3`
    std::string name;
    ExprPtr value;                       // optional if just cloning default
};

// ==================== Expressions ====================

struct Expr {
    enum class Kind {
        IntLit,
        DoubleLit,
        CharLit,
        BoolLit,
        NoneLit,
        StringLit,
        Ident,
        Unary,
        Binary,
        Ternary,
        Cast,
        As,
        Take,
        Assign,
        Member,
        DynamicMember,
        Index,
        Call,
        ArrayLit,
        Patch,
        Func,
        StmtValue
    };
    Kind kind;
    SourceLoc loc;
    explicit Expr(Kind k, SourceLoc l) : kind(k), loc(std::move(l)) {}
    virtual ~Expr() = default;
};

struct IntLitExpr : Expr {
    int64_t value;
    bool isLong;
    IntLitExpr(SourceLoc l, int64_t v, bool lng = false)
        : Expr(Kind::IntLit, std::move(l)), value(v), isLong(lng) {}
};

struct DoubleLitExpr : Expr {
    double value;
    DoubleLitExpr(SourceLoc l, double v) : Expr(Kind::DoubleLit, std::move(l)), value(v) {}
};

struct CharLitExpr : Expr {
    char value;
    CharLitExpr(SourceLoc l, char v) : Expr(Kind::CharLit, std::move(l)), value(v) {}
};

struct BoolLitExpr : Expr {
    bool value;
    BoolLitExpr(SourceLoc l, bool v) : Expr(Kind::BoolLit, std::move(l)), value(v) {}
};

struct NoneLitExpr : Expr {
    explicit NoneLitExpr(SourceLoc l) : Expr(Kind::NoneLit, std::move(l)) {}
};

struct StringLitExpr : Expr {
    std::string value;
    StringLitExpr(SourceLoc l, std::string v) : Expr(Kind::StringLit, std::move(l)), value(std::move(v)) {}
};

struct IdentExpr : Expr {
    std::string name;
    IdentExpr(SourceLoc l, std::string n) : Expr(Kind::Ident, std::move(l)), name(std::move(n)) {}
};

struct UnaryExpr : Expr {
    UnaryOp op;
    ExprPtr operand;
    UnaryExpr(SourceLoc l, UnaryOp o, ExprPtr opnd)
        : Expr(Kind::Unary, std::move(l)), op(o), operand(std::move(opnd)) {}
};

struct BinaryExpr : Expr {
    BinaryOp op;
    ExprPtr lhs;
    ExprPtr rhs;
    BinaryExpr(SourceLoc l, BinaryOp o, ExprPtr left, ExprPtr right)
        : Expr(Kind::Binary, std::move(l)), op(o), lhs(std::move(left)), rhs(std::move(right)) {}
};

struct TernaryExpr : Expr {
    ExprPtr cond;
    ExprPtr thenExpr;
    ExprPtr elseExpr;
    TernaryExpr(SourceLoc l, ExprPtr c, ExprPtr t, ExprPtr e)
        : Expr(Kind::Ternary, std::move(l)), cond(std::move(c)), thenExpr(std::move(t)), elseExpr(std::move(e)) {}
};

struct CastExpr : Expr {
    std::string targetType;
    ExprPtr operand;
    CastExpr(SourceLoc l, std::string t, ExprPtr opnd)
        : Expr(Kind::Cast, std::move(l)), targetType(std::move(t)), operand(std::move(opnd)) {}
};

struct AsExpr : Expr {
    ExprPtr operand;
    std::string targetType;
    AsExpr(SourceLoc l, ExprPtr opnd, std::string t)
        : Expr(Kind::As, std::move(l)), operand(std::move(opnd)), targetType(std::move(t)) {}
};

struct TakeExpr : Expr {
    ExprPtr operand;
    TakeExpr(SourceLoc l, ExprPtr opnd) : Expr(Kind::Take, std::move(l)), operand(std::move(opnd)) {}
};

struct AssignExpr : Expr {
    AssignOp op;
    ExprPtr target;
    ExprPtr value;
    AssignExpr(SourceLoc l, AssignOp o, ExprPtr t, ExprPtr v)
        : Expr(Kind::Assign, std::move(l)), op(o), target(std::move(t)), value(std::move(v)) {}
};

struct MemberExpr : Expr {
    ExprPtr object;
    std::string member;
    MemberExpr(SourceLoc l, ExprPtr obj, std::string m)
        : Expr(Kind::Member, std::move(l)), object(std::move(obj)), member(std::move(m)) {}
};

struct DynamicMemberExpr : Expr {
    ExprPtr object;
    ExprPtr fieldExpr;
    DynamicMemberExpr(SourceLoc l, ExprPtr obj, ExprPtr f)
        : Expr(Kind::DynamicMember, std::move(l)), object(std::move(obj)), fieldExpr(std::move(f)) {}
};

struct IndexExpr : Expr {
    ExprPtr object;
    ExprPtr index;
    IndexExpr(SourceLoc l, ExprPtr obj, ExprPtr idx)
        : Expr(Kind::Index, std::move(l)), object(std::move(obj)), index(std::move(idx)) {}
};

struct CallExpr : Expr {
    ExprPtr callee;
    std::vector<ExprPtr> args;
    CallExpr(SourceLoc l, ExprPtr c, std::vector<ExprPtr> a)
        : Expr(Kind::Call, std::move(l)), callee(std::move(c)), args(std::move(a)) {}
};

struct ArrayLitExpr : Expr {
    std::vector<ExprPtr> elements;
    ArrayLitExpr(SourceLoc l, std::vector<ExprPtr> elems)
        : Expr(Kind::ArrayLit, std::move(l)), elements(std::move(elems)) {}
};

struct PatchExpr : Expr {
    std::vector<std::string> baseProtos; // empty for `{ ... }`, non-empty for `object { ... }` or `Pos { ... }`
    std::vector<PatchItem> items;
    PatchExpr(SourceLoc l, std::vector<std::string> bases, std::vector<PatchItem> its)
        : Expr(Kind::Patch, std::move(l)), baseProtos(std::move(bases)), items(std::move(its)) {}
};

struct FuncExpr : Expr {
    std::string baseProto; // e.g., "func", "Attack", "f", or empty for declaration shorthand
    bool hasParams = false;
    std::vector<ParamDecl> params;
    std::vector<FuncSlotItem> slots;
    FuncExpr(SourceLoc l, bool hp, std::vector<ParamDecl> p, std::vector<FuncSlotItem> s, std::string bp = "")
        : Expr(Kind::Func, std::move(l)), baseProto(std::move(bp)), hasParams(hp), params(std::move(p)), slots(std::move(s)) {}
};

struct StmtValueExpr : Expr {
    std::vector<StmtPtr> stmts;
    StmtValueExpr(SourceLoc l, std::vector<StmtPtr> s)
        : Expr(Kind::StmtValue, std::move(l)), stmts(std::move(s)) {}
};

// ==================== Statements ====================

struct Stmt {
    enum class Kind {
        Block,
        Decl,
        DeclGroup,
        Expr,
        Return,
        If,
        While,
        For,
        ForIn,
        Break,
        Continue,
        Base,
        InlineC,
        InlineAsm
    };
    Kind kind;
    SourceLoc loc;
    explicit Stmt(Kind k, SourceLoc l) : kind(k), loc(std::move(l)) {}
    virtual ~Stmt() = default;
};

struct BlockStmt : Stmt {
    std::vector<StmtPtr> stmts;
    BlockStmt(SourceLoc l, std::vector<StmtPtr> s) : Stmt(Kind::Block, std::move(l)), stmts(std::move(s)) {}
};

struct DeclStmt : Stmt {
    bool isConst = false;
    bool isFixed = false;
    bool isOptional = false;
    std::vector<std::string> protoNames; // 1 for normal, >1 for composition `(Pos, Stats)`
    std::string name;
    ExprPtr init; // nullptr for plain clone `Prototype name;`
    DeclStmt(SourceLoc l, bool c, bool f, std::vector<std::string> protos, std::string n, ExprPtr i, bool opt = false)
        : Stmt(Kind::Decl, std::move(l)), isConst(c), isFixed(f), isOptional(opt), protoNames(std::move(protos)), name(std::move(n)), init(std::move(i)) {}
};

struct DeclGroupStmt : Stmt {
    std::vector<std::shared_ptr<DeclStmt>> decls;
    DeclGroupStmt(SourceLoc l, std::vector<std::shared_ptr<DeclStmt>> d)
        : Stmt(Kind::DeclGroup, std::move(l)), decls(std::move(d)) {}
};

struct ExprStmt : Stmt {
    ExprPtr expr;
    ExprStmt(SourceLoc l, ExprPtr e) : Stmt(Kind::Expr, std::move(l)), expr(std::move(e)) {}
};

struct ReturnStmt : Stmt {
    ExprPtr value; // optional
    ReturnStmt(SourceLoc l, ExprPtr v) : Stmt(Kind::Return, std::move(l)), value(std::move(v)) {}
};

struct IfStmt : Stmt {
    ExprPtr cond;
    StmtPtr thenBranch;
    StmtPtr elseBranch; // optional
    IfStmt(SourceLoc l, ExprPtr c, StmtPtr t, StmtPtr e)
        : Stmt(Kind::If, std::move(l)), cond(std::move(c)), thenBranch(std::move(t)), elseBranch(std::move(e)) {}
};

struct WhileStmt : Stmt {
    ExprPtr cond;
    StmtPtr body;
    WhileStmt(SourceLoc l, ExprPtr c, StmtPtr b) : Stmt(Kind::While, std::move(l)), cond(std::move(c)), body(std::move(b)) {}
};

struct ForStmt : Stmt {
    StmtPtr init; // optional
    ExprPtr cond; // optional
    ExprPtr step; // optional
    StmtPtr body;
    ForStmt(SourceLoc l, StmtPtr i, ExprPtr c, ExprPtr s, StmtPtr b)
        : Stmt(Kind::For, std::move(l)), init(std::move(i)), cond(std::move(c)), step(std::move(s)), body(std::move(b)) {}
};

struct ForInStmt : Stmt {
    std::string varName;
    ExprPtr iterable;
    StmtPtr body;
    bool isInOut = false;
    ForInStmt(SourceLoc l, std::string v, ExprPtr it, StmtPtr b, bool inout = false)
        : Stmt(Kind::ForIn, std::move(l)), varName(std::move(v)), iterable(std::move(it)), body(std::move(b)), isInOut(inout) {}
};

struct BreakStmt : Stmt {
    explicit BreakStmt(SourceLoc l) : Stmt(Kind::Break, std::move(l)) {}
};

struct ContinueStmt : Stmt {
    explicit ContinueStmt(SourceLoc l) : Stmt(Kind::Continue, std::move(l)) {}
};

struct BaseStmt : Stmt {
    explicit BaseStmt(SourceLoc l) : Stmt(Kind::Base, std::move(l)) {}
};

struct InlineCStmt : Stmt {
    std::string code;
    InlineCStmt(SourceLoc l, std::string c) : Stmt(Kind::InlineC, std::move(l)), code(std::move(c)) {}
};

struct InlineAsmStmt : Stmt {
    std::string code;
    InlineAsmStmt(SourceLoc l, std::string c) : Stmt(Kind::InlineAsm, std::move(l)), code(std::move(c)) {}
};

struct Program {
    std::vector<StmtPtr> topLevel;
};

} // namespace yvpl
