#pragma once

#include "ast.hpp"
#include "diagnostics.hpp"
#include "token.hpp"
#include <vector>

namespace yvpl {

class Parser {
public:
    Parser(std::vector<Token> tokens, DiagnosticEngine& diag);
    Program parseProgram();

private:
    const Token& peek(size_t offset = 0) const;
    const Token& previous() const;
    const Token& advance();
    bool check(TokenKind k, size_t offset = 0) const;
    bool match(TokenKind k);
    bool isAtEnd() const;
    const Token& expect(TokenKind k, const std::string& msg);
    void synchronize();

    // Lookahead helpers
    bool isDeclStart() const;
    bool isCompositionStart(size_t startIdx, size_t& afterParenIdx) const;
    bool isFuncExprStart() const;
    bool isCastExprStart() const;
    bool isFuncSlotBlockStart() const;
    bool isSlotLabelAt(size_t idx) const;

    // Statements
    StmtPtr parseStmt();
    StmtPtr parseBlock();
    StmtPtr parseDeclStmt(bool consumeSemicolon = true);
    StmtPtr parseIfStmt();
    StmtPtr parseWhileStmt();
    StmtPtr parseForStmt();
    StmtPtr parseReturnStmt();

    // Expressions (precedence climbing)
    ExprPtr parseExpr();
    ExprPtr parseAssign();
    ExprPtr parseTernary();
    ExprPtr parseLogicalOr();
    ExprPtr parseLogicalAnd();
    ExprPtr parseBitOr();
    ExprPtr parseBitXor();
    ExprPtr parseBitAnd();
    ExprPtr parseEquality();
    ExprPtr parseRelational();
    ExprPtr parseShift();
    ExprPtr parseAdditive();
    ExprPtr parseMultiplicative();
    ExprPtr parseAsExpr();
    ExprPtr parseUnary();
    ExprPtr parsePostfix();
    ExprPtr parsePrimary();

    // Compound constructs
    ExprPtr parsePatchExpr(std::vector<std::string> baseProtos);
    ExprPtr parseFuncExpr(bool parseParams);
    std::vector<ParamDecl> parseParamList();
    std::vector<FuncSlotItem> parseFuncSlots();

    std::vector<Token> tokens_;
    DiagnosticEngine& diag_;
    size_t pos_ = 0;
};

} // namespace yvpl
