#pragma once

#include "ast.hpp"
#include "model.hpp"
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace yvpl {

class CCodeGen {
public:
    explicit CCodeGen(const SemaInfo& sema);
    std::string generate(const Program& prog);

private:
    struct LocalVar {
        std::string name;
        TypePtr type;
        bool isPointer = false; // true for `inout` params and `in` object params
        bool needsCleanup = false;
    };

    std::string cTypeName(const TypePtr& t) const;
    std::string cScalarName(ScalarKind sk) const;
    std::string cParamDecl(const ResolvedParam& p) const;
    std::string cFuncSignature(const FuncProtoPtr& fn) const;
    std::string escapeCString(const std::string& s) const;

    void emitHeader();
    void emitArrayTypedefs();
    void emitObjectTypedefs();
    void emitObjectHelpers();
    void emitFuncPrototypes();
    void emitDynFuncTypes();
    void emitGlobals();
    void emitFuncDef(const FuncProtoPtr& fn);
    void emitMainWrapper();

    void emitIndent();
    void emitStmt(const StmtPtr& stmt, const FuncProtoPtr& curFunc);
    void emitDeclStmt(const std::shared_ptr<DeclStmt>& decl, const FuncProtoPtr& curFunc);
    void emitScopeCleanups(size_t fromDepth, const std::string& skipVar = "");
    std::string emitExpr(const ExprPtr& expr, const FuncProtoPtr& curFunc);
    std::string emitArgForParam(const ExprPtr& arg, const ResolvedParam& param, const FuncProtoPtr& curFunc);
    std::string emitObjectPtrCast(const std::string& ptrExpr, const ObjectProtoPtr& srcObj, const ObjectProtoPtr& dstObj, bool isConst);
    std::string emitDefaultConst(const TypePtr& t, const ConstVal& cv) const;

    const LocalVar* lookupLocal(const std::string& name) const;
    void pushLocalScope();
    void popLocalScope(bool emitFrees);

    const SemaInfo& sema_;
    std::ostringstream out_;
    int indent_ = 0;
    std::vector<std::vector<LocalVar>> localScopes_;
    std::unordered_map<const Type*, std::string> dynFuncTypeNames_;
    int nextDynFuncId_ = 1;
    int nextForInId_ = 1;
};

} // namespace yvpl
