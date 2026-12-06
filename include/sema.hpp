#pragma once

#include "ast.hpp"
#include "diagnostics.hpp"
#include "model.hpp"
#include <unordered_map>
#include <vector>

namespace yvpl {

class Sema {
public:
    Sema(DiagnosticEngine& diag);
    bool analyze(Program& prog);
    const SemaInfo& info() const { return info_; }
    SemaInfo& info() { return info_; }

private:
    struct Scope {
        std::unordered_map<std::string, VarSymbol> vars;
    };

    void pushScope();
    void popScope();
    VarSymbol* lookupVar(const std::string& name);
    VarSymbol& declareVar(VarSymbol sym);

    // Core analysis
    void analyzeTopLevel(Program& prog);
    void analyzeStmt(const StmtPtr& stmt, FuncProtoPtr curFunc);
    void analyzeDeclStmt(const std::shared_ptr<DeclStmt>& decl, FuncProtoPtr curFunc, bool isTopLevel);
    TypePtr analyzeExpr(const ExprPtr& expr, FuncProtoPtr curFunc);

    // Prototype construction & patching
    ObjectProtoPtr composeObjects(const std::vector<ObjectProtoPtr>& bases, const std::string& name, const SourceLoc& loc);
    ObjectProtoPtr applyObjectPatch(const ObjectProtoPtr& base, const std::shared_ptr<PatchExpr>& patch, const std::string& name, bool isConstBinding);
    ArrayProtoPtr buildArrayProto(const ArrayProtoPtr& base, const std::shared_ptr<PatchExpr>& patch, const std::string& name, FuncProtoPtr curFunc);
    FuncProtoPtr buildFuncProto(const FuncProtoPtr& base, const std::shared_ptr<FuncExpr>& fexpr, const std::string& name, ObjectProtoPtr ownerObj);

    // Compile-time staging evaluator (Tier 1 implicit staging + metaprogramming)
    struct EvalContext {
        std::vector<std::unordered_map<std::string, ConstVal>> frames;
        int steps = 0;
        int maxSteps = 50000;
        bool aborted = false;
        std::string abortReason;
        bool hasReturned = false;
        ConstVal returnVal;

        ConstVal* lookup(const std::string& name) {
            for (auto it = frames.rbegin(); it != frames.rend(); ++it) {
                auto found = it->find(name);
                if (found != it->end()) return &found->second;
            }
            return nullptr;
        }
    };

    ConstVal evalExprConst(const ExprPtr& expr, EvalContext& ctx);
    void evalStmtConst(const StmtPtr& stmt, EvalContext& ctx);
    ConstVal evalFuncCallConst(const FuncProtoPtr& fn, const std::vector<ConstVal>& argVals, const SourceLoc& callLoc, EvalContext& ctx);
    StmtPtr spliceStmt(const StmtPtr& stmt, EvalContext& ctx);
    ExprPtr spliceExpr(const ExprPtr& expr, EvalContext& ctx);

    // Type checking helpers
    bool typesExactMatch(const TypePtr& a, const TypePtr& b) const;
    bool typesStrictEqual(const TypePtr& a, const TypePtr& b) const;
    FuncProtoPtr specializeGenericFunc(const FuncProtoPtr& genFn, const std::vector<ExprPtr>& args,
                                       const std::vector<TypePtr>& argTypes, const SourceLoc& loc);
    std::vector<StmtPtr> pruneCompileTimeBranches(const std::vector<StmtPtr>& stmts, EvalContext& ctx);
    bool matchesStructuralPlus(const TypePtr& argType, const TypePtr& paramBaseType) const;
    bool funcSignatureCompatible(const FuncProtoPtr& base, const FuncProtoPtr& candidate) const;
    void checkCallExclusivity(const std::vector<ExprPtr>& args, const std::vector<ResolvedParam>& params, const SourceLoc& loc);
    std::string extractRootVarName(const ExprPtr& expr) const;
    bool isAssignableLValue(const ExprPtr& expr, const SourceLoc& loc, bool& isConstErr, bool& isPlusReassignErr);
    void analyzeFuncBody(const FuncProtoPtr& fn);

    // Registration helpers
    ObjectProtoPtr registerObject(ObjectProtoPtr obj);
    ArrayProtoPtr registerArray(ArrayProtoPtr arr);
    FuncProtoPtr registerFunc(FuncProtoPtr fn);

    // Pre-scan for dynamic mutations (Tier 2/3 promotion)
    void scanForDynamicReassignments(const std::vector<StmtPtr>& stmts,
                                     std::unordered_map<std::string, bool>& dynObjVars,
                                     std::unordered_map<std::string, std::vector<std::string>>& dynFuncVars,
                                     bool inBranch = false);

    DiagnosticEngine& diag_;
    SemaInfo info_;
    std::vector<Scope> scopes_;
    int nextObjId_ = 1;
    int nextArrId_ = 1;
    int nextFuncId_ = 1;
    std::unordered_map<const FuncProto*, bool> analyzedFuncs_;
    std::unordered_map<std::string, FuncProtoPtr> specCache_;
    std::unordered_map<std::string, bool> currentDynObjVars_;
    std::unordered_map<std::string, std::vector<std::string>> currentDynFuncVars_;
};

} // namespace yvpl
