#include "parser.hpp"
#include <cstdlib>
#include <unordered_set>

namespace yvpl {

static const std::unordered_set<std::string> kScalarTypeNames = {
    "int", "long", "char", "double", "bool"
};

Parser::Parser(std::vector<Token> tokens, DiagnosticEngine& diag)
    : tokens_(std::move(tokens)), diag_(diag) {}

const Token& Parser::peek(size_t offset) const {
    if (pos_ + offset >= tokens_.size()) return tokens_.back();
    return tokens_[pos_ + offset];
}

const Token& Parser::previous() const {
    return tokens_[pos_ > 0 ? pos_ - 1 : 0];
}

const Token& Parser::advance() {
    if (!isAtEnd()) ++pos_;
    return previous();
}

bool Parser::check(TokenKind k, size_t offset) const {
    return peek(offset).kind == k;
}

bool Parser::match(TokenKind k) {
    if (check(k)) {
        advance();
        return true;
    }
    return false;
}

bool Parser::isAtEnd() const {
    return peek().kind == TokenKind::Eof;
}

const Token& Parser::expect(TokenKind k, const std::string& msg) {
    if (check(k)) return advance();
    diag_.error(peek().loc, msg + " (got " + tokenKindName(peek().kind) + " '" + peek().text + "')");
    return peek();
}

void Parser::synchronize() {
    advance();
    while (!isAtEnd()) {
        if (previous().kind == TokenKind::Semicolon) return;
        switch (peek().kind) {
            case TokenKind::KwConst:
            case TokenKind::KwFixed:
            case TokenKind::KwIf:
            case TokenKind::KwWhile:
            case TokenKind::KwFor:
            case TokenKind::KwReturn:
            case TokenKind::RBrace:
                return;
            default:
                advance();
        }
    }
}

bool Parser::isCompositionStart(size_t startIdx, size_t& afterParenIdx) const {
    if (startIdx >= tokens_.size() || tokens_[startIdx].kind != TokenKind::LParen) return false;
    size_t i = startIdx + 1;
    if (i >= tokens_.size() || tokens_[i].kind != TokenKind::Ident) return false;
    ++i;
    int count = 1;
    while (i < tokens_.size() && tokens_[i].kind == TokenKind::Comma) {
        ++i;
        if (i >= tokens_.size() || tokens_[i].kind != TokenKind::Ident) return false;
        ++i;
        ++count;
    }
    if (count < 2) return false;
    if (i >= tokens_.size() || tokens_[i].kind != TokenKind::RParen) return false;
    afterParenIdx = i + 1;
    return afterParenIdx < tokens_.size() && tokens_[afterParenIdx].kind == TokenKind::Ident;
}

bool Parser::isDeclStart() const {
    size_t i = pos_;
    bool sawMod = false;
    while (i < tokens_.size() &&
           (tokens_[i].kind == TokenKind::KwConst || tokens_[i].kind == TokenKind::KwFixed)) {
        sawMod = true;
        ++i;
    }
    if (sawMod) return true;
    if (i < tokens_.size() && tokens_[i].kind == TokenKind::Ident &&
        i + 1 < tokens_.size() && tokens_[i + 1].kind == TokenKind::Ident) {
        return true;
    }
    // Optional type declaration: `Type? name` followed by `;`, `=`, or `,` (never ternary `ok ? a : b` or `ok ? f() : g()`)
    if (i + 2 < tokens_.size() && tokens_[i].kind == TokenKind::Ident &&
        tokens_[i + 1].kind == TokenKind::Question &&
        tokens_[i + 2].kind == TokenKind::Ident &&
        i + 3 < tokens_.size() &&
        (tokens_[i + 3].kind == TokenKind::Semicolon ||
         tokens_[i + 3].kind == TokenKind::Assign ||
         tokens_[i + 3].kind == TokenKind::Comma)) {
        return true;
    }
    size_t afterParen = 0;
    if (isCompositionStart(i, afterParen)) {
        return true;
    }
    return false;
}

bool Parser::isFuncExprStart() const {
    if (!check(TokenKind::LParen)) return false;
    int depth = 0;
    size_t i = pos_;
    while (i < tokens_.size()) {
        if (tokens_[i].kind == TokenKind::LParen) ++depth;
        else if (tokens_[i].kind == TokenKind::RParen) {
            --depth;
            if (depth == 0) {
                return (i + 1 < tokens_.size() && tokens_[i + 1].kind == TokenKind::LBrace);
            }
        }
        ++i;
    }
    return false;
}

bool Parser::isCastExprStart() const {
    if (!check(TokenKind::LParen)) return false;
    if (peek(1).kind != TokenKind::Ident) return false;
    if (peek(2).kind != TokenKind::RParen) return false;
    if (!kScalarTypeNames.count(peek(1).text)) return false;
    TokenKind next = peek(3).kind;
    switch (next) {
        case TokenKind::Ident:
        case TokenKind::IntLit:
        case TokenKind::DoubleLit:
        case TokenKind::CharLit:
        case TokenKind::KwTrue:
        case TokenKind::KwFalse:
        case TokenKind::LParen:
        case TokenKind::Minus:
        case TokenKind::Plus:
        case TokenKind::Bang:
        case TokenKind::Tilde:
        case TokenKind::PlusPlus:
        case TokenKind::MinusMinus:
            return true;
        default:
            return false;
    }
}

bool Parser::isSlotLabelAt(size_t idx) const {
    if (idx >= tokens_.size()) return false;
    if ((tokens_[idx].kind == TokenKind::KwBefore || tokens_[idx].kind == TokenKind::KwAfter) &&
        idx + 2 < tokens_.size() &&
        tokens_[idx + 1].kind == TokenKind::Ident &&
        tokens_[idx + 2].kind == TokenKind::Colon) {
        return true;
    }
    if (tokens_[idx].kind == TokenKind::Ident &&
        idx + 1 < tokens_.size() &&
        tokens_[idx + 1].kind == TokenKind::Colon) {
        return true;
    }
    return false;
}

Program Parser::parseProgram() {
    Program prog;
    while (!isAtEnd()) {
        int prevErrors = diag_.errorCount();
        auto stmt = parseStmt();
        if (stmt) prog.topLevel.push_back(std::move(stmt));
        if (diag_.errorCount() > prevErrors && !isAtEnd()) {
            synchronize();
        }
    }
    return prog;
}

StmtPtr Parser::parseStmt() {
    if (check(TokenKind::LBrace)) return parseBlock();
    if (check(TokenKind::KwIf)) return parseIfStmt();
    if (check(TokenKind::KwWhile)) return parseWhileStmt();
    if (check(TokenKind::KwFor)) return parseForStmt();
    if (check(TokenKind::KwReturn)) return parseReturnStmt();
    if (match(TokenKind::KwBreak)) {
        auto loc = previous().loc;
        expect(TokenKind::Semicolon, "expected ';' after 'break'");
        return std::make_shared<BreakStmt>(loc);
    }
    if (match(TokenKind::KwContinue)) {
        auto loc = previous().loc;
        expect(TokenKind::Semicolon, "expected ';' after 'continue'");
        return std::make_shared<ContinueStmt>(loc);
    }
    if (match(TokenKind::KwBase)) {
        auto loc = previous().loc;
        expect(TokenKind::Semicolon, "expected ';' after 'base'");
        return std::make_shared<BaseStmt>(loc);
    }
    if (match(TokenKind::KwC)) {
        auto tok = previous();
        match(TokenKind::Semicolon); // optional trailing semicolon
        return std::make_shared<InlineCStmt>(tok.loc, tok.text);
    }
    if (match(TokenKind::KwAsm)) {
        auto tok = previous();
        if (!tok.text.empty()) {
            match(TokenKind::Semicolon);
            return std::make_shared<InlineAsmStmt>(tok.loc, tok.text);
        }
        // C++-style `asm("nop");`
        expect(TokenKind::LParen, "expected '(' or '{' after 'asm'");
        std::string asmStr = expect(TokenKind::StringLit, "expected assembly string literal").text;
        expect(TokenKind::RParen, "expected ')' after asm string");
        expect(TokenKind::Semicolon, "expected ';' after asm statement");
        return std::make_shared<InlineAsmStmt>(tok.loc, "\"" + asmStr + "\"");
    }
    if (isDeclStart()) {
        return parseDeclStmt(true);
    }
    auto loc = peek().loc;
    auto expr = parseExpr();
    expect(TokenKind::Semicolon, "expected ';' after expression");
    return std::make_shared<ExprStmt>(loc, std::move(expr));
}

StmtPtr Parser::parseBlock() {
    auto loc = expect(TokenKind::LBrace, "expected '{'").loc;
    std::vector<StmtPtr> stmts;
    while (!isAtEnd() && !check(TokenKind::RBrace)) {
        stmts.push_back(parseStmt());
    }
    expect(TokenKind::RBrace, "expected '}'");
    return std::make_shared<BlockStmt>(loc, std::move(stmts));
}

StmtPtr Parser::parseDeclStmt(bool consumeSemicolon) {
    SourceLoc loc = peek().loc;
    bool isConst = false;
    bool isFixed = false;
    while (check(TokenKind::KwConst) || check(TokenKind::KwFixed)) {
        if (match(TokenKind::KwConst)) isConst = true;
        if (match(TokenKind::KwFixed)) isFixed = true;
    }

    bool isOptional = false;
    std::vector<std::string> protoNames;
    if (match(TokenKind::LParen)) {
        protoNames.push_back(expect(TokenKind::Ident, "expected prototype name in composition").text);
        while (match(TokenKind::Comma)) {
            protoNames.push_back(expect(TokenKind::Ident, "expected prototype name after ','").text);
        }
        expect(TokenKind::RParen, "expected ')' after prototype composition");
    } else {
        protoNames.push_back(expect(TokenKind::Ident, "expected prototype or type name").text);
        if (match(TokenKind::Question)) {
            isOptional = true;
        }
    }

    std::string name = expect(TokenKind::Ident, "expected variable name").text;
    ExprPtr init = nullptr;
    if (match(TokenKind::Assign)) {
        init = parseExpr();
    }
    auto first = std::make_shared<DeclStmt>(loc, isConst, isFixed, protoNames, std::move(name), std::move(init), isOptional);

    if (!check(TokenKind::Comma)) {
        if (consumeSemicolon) {
            expect(TokenKind::Semicolon, "expected ';' after declaration");
        }
        return first;
    }

    std::vector<std::shared_ptr<DeclStmt>> decls;
    decls.push_back(std::move(first));
    while (match(TokenKind::Comma)) {
        SourceLoc nloc = peek().loc;
        std::string nname = expect(TokenKind::Ident, "expected variable name after ','").text;
        ExprPtr ninit = nullptr;
        if (match(TokenKind::Assign)) {
            ninit = parseExpr();
        }
        decls.push_back(std::make_shared<DeclStmt>(nloc, isConst, isFixed, protoNames, std::move(nname), std::move(ninit), isOptional));
    }
    if (consumeSemicolon) {
        expect(TokenKind::Semicolon, "expected ';' after declaration");
    }
    return std::make_shared<DeclGroupStmt>(loc, std::move(decls));
}

StmtPtr Parser::parseIfStmt() {
    auto loc = expect(TokenKind::KwIf, "expected 'if'").loc;
    expect(TokenKind::LParen, "expected '(' after 'if'");
    auto cond = parseExpr();
    expect(TokenKind::RParen, "expected ')' after if condition");
    auto thenBr = parseStmt();
    StmtPtr elseBr = nullptr;
    if (match(TokenKind::KwElse)) {
        elseBr = parseStmt();
    }
    return std::make_shared<IfStmt>(loc, std::move(cond), std::move(thenBr), std::move(elseBr));
}

StmtPtr Parser::parseWhileStmt() {
    auto loc = expect(TokenKind::KwWhile, "expected 'while'").loc;
    expect(TokenKind::LParen, "expected '(' after 'while'");
    auto cond = parseExpr();
    expect(TokenKind::RParen, "expected ')' after while condition");
    auto body = parseStmt();
    return std::make_shared<WhileStmt>(loc, std::move(cond), std::move(body));
}

StmtPtr Parser::parseForStmt() {
    auto loc = expect(TokenKind::KwFor, "expected 'for'").loc;
    expect(TokenKind::LParen, "expected '(' after 'for'");

    // Check for `for ([in | inout] ident in expr)`
    if ((check(TokenKind::KwInout) || check(TokenKind::KwIn)) &&
        check(TokenKind::Ident, 1) && check(TokenKind::KwIn, 2)) {
        bool isInOut = match(TokenKind::KwInout);
        if (!isInOut) advance(); // consume 'in'
        std::string varName = advance().text;
        advance(); // consume 'in'
        auto iterable = parseExpr();
        expect(TokenKind::RParen, "expected ')' after for-in expression");
        auto body = parseStmt();
        return std::make_shared<ForInStmt>(loc, std::move(varName), std::move(iterable), std::move(body), isInOut);
    }
    if (check(TokenKind::Ident) && check(TokenKind::KwIn, 1)) {
        std::string varName = advance().text;
        advance(); // consume 'in'
        auto iterable = parseExpr();
        expect(TokenKind::RParen, "expected ')' after for-in expression");
        auto body = parseStmt();
        return std::make_shared<ForInStmt>(loc, std::move(varName), std::move(iterable), std::move(body), false);
    }

    StmtPtr init = nullptr;
    if (!check(TokenKind::Semicolon)) {
        if (isDeclStart()) {
            init = parseDeclStmt(false);
        } else {
            auto exprLoc = peek().loc;
            init = std::make_shared<ExprStmt>(exprLoc, parseExpr());
        }
    }
    expect(TokenKind::Semicolon, "expected ';' after for-loop initializer");

    ExprPtr cond = nullptr;
    if (!check(TokenKind::Semicolon)) {
        cond = parseExpr();
    }
    expect(TokenKind::Semicolon, "expected ';' after for-loop condition");

    ExprPtr step = nullptr;
    if (!check(TokenKind::RParen)) {
        step = parseExpr();
    }
    expect(TokenKind::RParen, "expected ')' after for-loop clauses");
    auto body = parseStmt();
    return std::make_shared<ForStmt>(loc, std::move(init), std::move(cond), std::move(step), std::move(body));
}

StmtPtr Parser::parseReturnStmt() {
    auto loc = expect(TokenKind::KwReturn, "expected 'return'").loc;
    ExprPtr val = nullptr;
    if (!check(TokenKind::Semicolon)) {
        val = parseExpr();
    }
    expect(TokenKind::Semicolon, "expected ';' after return statement");
    return std::make_shared<ReturnStmt>(loc, std::move(val));
}

// ==================== Expressions ====================

ExprPtr Parser::parseExpr() {
    return parseAssign();
}

ExprPtr Parser::parseAssign() {
    auto lhs = parseTernary();
    auto loc = peek().loc;
    AssignOp op;
    if (match(TokenKind::Assign)) op = AssignOp::Assign;
    else if (match(TokenKind::PlusAssign)) op = AssignOp::AddAssign;
    else if (match(TokenKind::MinusAssign)) op = AssignOp::SubAssign;
    else if (match(TokenKind::StarAssign)) op = AssignOp::MulAssign;
    else if (match(TokenKind::SlashAssign)) op = AssignOp::DivAssign;
    else if (match(TokenKind::PercentAssign)) op = AssignOp::ModAssign;
    else if (match(TokenKind::AmpAssign)) op = AssignOp::BitAndAssign;
    else if (match(TokenKind::PipeAssign)) op = AssignOp::BitOrAssign;
    else if (match(TokenKind::CaretAssign)) op = AssignOp::BitXorAssign;
    else if (match(TokenKind::LShiftAssign)) op = AssignOp::ShlAssign;
    else if (match(TokenKind::RShiftAssign)) op = AssignOp::ShrAssign;
    else return lhs;

    auto rhs = parseAssign();
    return std::make_shared<AssignExpr>(loc, op, std::move(lhs), std::move(rhs));
}

ExprPtr Parser::parseTernary() {
    auto cond = parseLogicalOr();
    if (match(TokenKind::Question)) {
        auto loc = previous().loc;
        auto thenE = parseExpr();
        expect(TokenKind::Colon, "expected ':' in ternary expression");
        auto elseE = parseTernary();
        return std::make_shared<TernaryExpr>(loc, std::move(cond), std::move(thenE), std::move(elseE));
    }
    return cond;
}

ExprPtr Parser::parseLogicalOr() {
    auto lhs = parseLogicalAnd();
    while (match(TokenKind::OrOr)) {
        auto loc = previous().loc;
        auto rhs = parseLogicalAnd();
        lhs = std::make_shared<BinaryExpr>(loc, BinaryOp::Or, std::move(lhs), std::move(rhs));
    }
    return lhs;
}

ExprPtr Parser::parseLogicalAnd() {
    auto lhs = parseBitOr();
    while (match(TokenKind::AndAnd)) {
        auto loc = previous().loc;
        auto rhs = parseBitOr();
        lhs = std::make_shared<BinaryExpr>(loc, BinaryOp::And, std::move(lhs), std::move(rhs));
    }
    return lhs;
}

ExprPtr Parser::parseBitOr() {
    auto lhs = parseBitXor();
    while (match(TokenKind::Pipe)) {
        auto loc = previous().loc;
        auto rhs = parseBitXor();
        lhs = std::make_shared<BinaryExpr>(loc, BinaryOp::BitOr, std::move(lhs), std::move(rhs));
    }
    return lhs;
}

ExprPtr Parser::parseBitXor() {
    auto lhs = parseBitAnd();
    while (match(TokenKind::Caret)) {
        auto loc = previous().loc;
        auto rhs = parseBitAnd();
        lhs = std::make_shared<BinaryExpr>(loc, BinaryOp::BitXor, std::move(lhs), std::move(rhs));
    }
    return lhs;
}

ExprPtr Parser::parseBitAnd() {
    auto lhs = parseEquality();
    while (match(TokenKind::Amp)) {
        auto loc = previous().loc;
        auto rhs = parseEquality();
        lhs = std::make_shared<BinaryExpr>(loc, BinaryOp::BitAnd, std::move(lhs), std::move(rhs));
    }
    return lhs;
}

ExprPtr Parser::parseEquality() {
    auto lhs = parseRelational();
    while (true) {
        if (match(TokenKind::Eq)) {
            auto loc = previous().loc;
            lhs = std::make_shared<BinaryExpr>(loc, BinaryOp::Eq, std::move(lhs), parseRelational());
        } else if (match(TokenKind::Neq)) {
            auto loc = previous().loc;
            lhs = std::make_shared<BinaryExpr>(loc, BinaryOp::Neq, std::move(lhs), parseRelational());
        } else {
            break;
        }
    }
    return lhs;
}

ExprPtr Parser::parseRelational() {
    auto lhs = parseShift();
    while (true) {
        if (match(TokenKind::Lt)) {
            auto loc = previous().loc;
            lhs = std::make_shared<BinaryExpr>(loc, BinaryOp::Lt, std::move(lhs), parseShift());
        } else if (match(TokenKind::Le)) {
            auto loc = previous().loc;
            lhs = std::make_shared<BinaryExpr>(loc, BinaryOp::Le, std::move(lhs), parseShift());
        } else if (match(TokenKind::Gt)) {
            auto loc = previous().loc;
            lhs = std::make_shared<BinaryExpr>(loc, BinaryOp::Gt, std::move(lhs), parseShift());
        } else if (match(TokenKind::Ge)) {
            auto loc = previous().loc;
            lhs = std::make_shared<BinaryExpr>(loc, BinaryOp::Ge, std::move(lhs), parseShift());
        } else {
            break;
        }
    }
    return lhs;
}

ExprPtr Parser::parseShift() {
    auto lhs = parseAdditive();
    while (true) {
        if (match(TokenKind::LShift)) {
            auto loc = previous().loc;
            lhs = std::make_shared<BinaryExpr>(loc, BinaryOp::Shl, std::move(lhs), parseAdditive());
        } else if (match(TokenKind::RShift)) {
            auto loc = previous().loc;
            lhs = std::make_shared<BinaryExpr>(loc, BinaryOp::Shr, std::move(lhs), parseAdditive());
        } else {
            break;
        }
    }
    return lhs;
}

ExprPtr Parser::parseAdditive() {
    auto lhs = parseMultiplicative();
    while (true) {
        if (match(TokenKind::Plus)) {
            auto loc = previous().loc;
            lhs = std::make_shared<BinaryExpr>(loc, BinaryOp::Add, std::move(lhs), parseMultiplicative());
        } else if (match(TokenKind::Minus)) {
            auto loc = previous().loc;
            lhs = std::make_shared<BinaryExpr>(loc, BinaryOp::Sub, std::move(lhs), parseMultiplicative());
        } else {
            break;
        }
    }
    return lhs;
}

ExprPtr Parser::parseMultiplicative() {
    auto lhs = parseAsExpr();
    while (true) {
        if (match(TokenKind::Star)) {
            auto loc = previous().loc;
            lhs = std::make_shared<BinaryExpr>(loc, BinaryOp::Mul, std::move(lhs), parseAsExpr());
        } else if (match(TokenKind::Slash)) {
            auto loc = previous().loc;
            lhs = std::make_shared<BinaryExpr>(loc, BinaryOp::Div, std::move(lhs), parseAsExpr());
        } else if (match(TokenKind::Percent)) {
            auto loc = previous().loc;
            lhs = std::make_shared<BinaryExpr>(loc, BinaryOp::Mod, std::move(lhs), parseAsExpr());
        } else {
            break;
        }
    }
    return lhs;
}

ExprPtr Parser::parseAsExpr() {
    auto lhs = parseUnary();
    while (match(TokenKind::KwAs)) {
        auto loc = previous().loc;
        std::string target = expect(TokenKind::Ident, "expected prototype name after 'as'").text;
        lhs = std::make_shared<AsExpr>(loc, std::move(lhs), std::move(target));
    }
    return lhs;
}

ExprPtr Parser::parseUnary() {
    if (match(TokenKind::KwTake)) {
        auto loc = previous().loc;
        return std::make_shared<TakeExpr>(loc, parseUnary());
    }
    if (isCastExprStart()) {
        auto loc = advance().loc; // '('
        std::string target = advance().text;
        advance(); // ')'
        return std::make_shared<CastExpr>(loc, std::move(target), parseUnary());
    }
    if (match(TokenKind::Minus)) {
        return std::make_shared<UnaryExpr>(previous().loc, UnaryOp::Neg, parseUnary());
    }
    if (match(TokenKind::Plus)) {
        return std::make_shared<UnaryExpr>(previous().loc, UnaryOp::Pos, parseUnary());
    }
    if (match(TokenKind::Bang)) {
        return std::make_shared<UnaryExpr>(previous().loc, UnaryOp::Not, parseUnary());
    }
    if (match(TokenKind::Tilde)) {
        return std::make_shared<UnaryExpr>(previous().loc, UnaryOp::BitNot, parseUnary());
    }
    if (match(TokenKind::PlusPlus)) {
        return std::make_shared<UnaryExpr>(previous().loc, UnaryOp::PreInc, parseUnary());
    }
    if (match(TokenKind::MinusMinus)) {
        return std::make_shared<UnaryExpr>(previous().loc, UnaryOp::PreDec, parseUnary());
    }
    return parsePostfix();
}

ExprPtr Parser::parsePostfix() {
    auto expr = parsePrimary();
    while (true) {
        if (match(TokenKind::LParen)) {
            auto loc = previous().loc;
            std::vector<ExprPtr> args;
            if (!check(TokenKind::RParen)) {
                args.push_back(parseExpr());
                while (match(TokenKind::Comma)) {
                    args.push_back(parseExpr());
                }
            }
            expect(TokenKind::RParen, "expected ')' after arguments");
            expr = std::make_shared<CallExpr>(loc, std::move(expr), std::move(args));
        } else if (match(TokenKind::Dot)) {
            auto loc = previous().loc;
            if (match(TokenKind::LBracket)) {
                auto fieldExpr = parseExpr();
                expect(TokenKind::RBracket, "expected ']' after dynamic field name");
                expr = std::make_shared<DynamicMemberExpr>(loc, std::move(expr), std::move(fieldExpr));
            } else {
                std::string member = expect(TokenKind::Ident, "expected member name after '.'").text;
                expr = std::make_shared<MemberExpr>(loc, std::move(expr), std::move(member));
            }
        } else if (match(TokenKind::LBracket)) {
            auto loc = previous().loc;
            auto idx = parseExpr();
            expect(TokenKind::RBracket, "expected ']' after index");
            expr = std::make_shared<IndexExpr>(loc, std::move(expr), std::move(idx));
        } else if (match(TokenKind::PlusPlus)) {
            expr = std::make_shared<UnaryExpr>(previous().loc, UnaryOp::PostInc, std::move(expr));
        } else if (match(TokenKind::MinusMinus)) {
            expr = std::make_shared<UnaryExpr>(previous().loc, UnaryOp::PostDec, std::move(expr));
        } else {
            break;
        }
    }
    return expr;
}

ExprPtr Parser::parsePrimary() {
    const Token& tok = peek();
    if (match(TokenKind::IntLit)) {
        std::string text = tok.text;
        bool isLong = false;
        if (!text.empty() && (text.back() == 'L' || text.back() == 'l')) {
            isLong = true;
            text.pop_back();
        }
        int64_t val = std::strtoll(text.c_str(), nullptr, 0);
        return std::make_shared<IntLitExpr>(tok.loc, val, isLong);
    }
    if (match(TokenKind::DoubleLit)) {
        double val = std::strtod(tok.text.c_str(), nullptr);
        return std::make_shared<DoubleLitExpr>(tok.loc, val);
    }
    if (match(TokenKind::CharLit)) {
        char c = tok.text.empty() ? '\0' : tok.text[0];
        return std::make_shared<CharLitExpr>(tok.loc, c);
    }
    if (match(TokenKind::KwTrue)) {
        return std::make_shared<BoolLitExpr>(tok.loc, true);
    }
    if (match(TokenKind::KwFalse)) {
        return std::make_shared<BoolLitExpr>(tok.loc, false);
    }
    if (match(TokenKind::KwNone)) {
        return std::make_shared<NoneLitExpr>(tok.loc);
    }
    if (match(TokenKind::StringLit)) {
        return std::make_shared<StringLitExpr>(tok.loc, tok.text);
    }
    if (match(TokenKind::KwStmt)) {
        auto loc = tok.loc;
        expect(TokenKind::LBrace, "expected '{' after 'stmt'");
        std::vector<StmtPtr> stmts;
        while (!isAtEnd() && !check(TokenKind::RBrace)) {
            stmts.push_back(parseStmt());
        }
        expect(TokenKind::RBrace, "expected '}' after stmt block");
        return std::make_shared<StmtValueExpr>(loc, std::move(stmts));
    }
    if (match(TokenKind::LBracket)) {
        auto loc = tok.loc;
        std::vector<ExprPtr> elems;
        if (!check(TokenKind::RBracket)) {
            elems.push_back(parseExpr());
            while (match(TokenKind::Comma)) {
                if (check(TokenKind::RBracket)) break;
                elems.push_back(parseExpr());
            }
        }
        expect(TokenKind::RBracket, "expected ']' after array literal");
        return std::make_shared<ArrayLitExpr>(loc, std::move(elems));
    }
    if (check(TokenKind::LParen)) {
        if (isFuncExprStart()) {
            return parseFuncExpr(true);
        }
        advance(); // '('
        auto inner = parseExpr();
        expect(TokenKind::RParen, "expected ')' after expression");
        return inner;
    }
    if (check(TokenKind::LBrace)) {
        // Bare `{ ... }` is ALWAYS an object/array patch (functions always use `(...) { ... }`)
        return parsePatchExpr({});
    }
    if (match(TokenKind::Ident)) {
        std::string name = tok.text;
        // Unified `<BaseValue> <Patch>`:
        //   - `Base { ... }`      -> object or array clone-and-patch (`object { ... }`, `Pos { ... }`, `p { ... }`, `buf { ... }`)
        //   - `Base (...) { ... }` -> function clone-and-patch (`func () { ... }`, `Attack () { ... }`, `f () { ... }`)
        if (check(TokenKind::LBrace)) {
            return parsePatchExpr({std::move(name)});
        }
        if (check(TokenKind::LParen) && isFuncExprStart()) {
            return parseFuncExpr(true, std::move(name));
        }
        return std::make_shared<IdentExpr>(tok.loc, std::move(name));
    }

    diag_.error(tok.loc, std::string("expected expression, got ") + tokenKindName(tok.kind) + " '" + tok.text + "'");
    advance();
    return std::make_shared<IntLitExpr>(tok.loc, 0);
}

ExprPtr Parser::parsePatchExpr(std::vector<std::string> baseProtos) {
    auto loc = expect(TokenKind::LBrace, "expected '{' for patch block").loc;
    std::vector<PatchItem> items;

    int posIndex = 0;
    bool isAnonObject = (baseProtos.size() == 1 && baseProtos[0] == "object");
    AccessLevel currentAccess = AccessLevel::Public;

    while (!isAtEnd() && !check(TokenKind::RBrace)) {
        // C++-style `public:` / `protected:` / `private:` section labels
        while (check(TokenKind::KwPublic) || check(TokenKind::KwProtected) || check(TokenKind::KwPrivate)) {
            if (match(TokenKind::KwPrivate)) {
                currentAccess = AccessLevel::Private;
            } else if (match(TokenKind::KwProtected)) {
                currentAccess = AccessLevel::Protected;
            } else {
                advance(); // 'public'
                currentAccess = AccessLevel::Public;
            }
            expect(TokenKind::Colon, "expected ':' after access specifier");
        }
        if (check(TokenKind::RBrace)) break;

        PatchItem item;
        item.loc = peek().loc;
        item.access = currentAccess;

        // Field removal `-ident` only when followed by `,` or `}` (not `-a + 1` or positional `-a` in `object { -a }`)
        if (!isAnonObject && check(TokenKind::Minus) && check(TokenKind::Ident, 1) &&
            (check(TokenKind::Comma, 2) || check(TokenKind::RBrace, 2))) {
            advance(); // '-'
            item.kind = PatchItem::Kind::Remove;
            item.name = advance().text;
            items.push_back(std::move(item));
        } else {
            item.kind = PatchItem::Kind::Field;
            size_t afterParen = 0;
            // Issue 1 fix: distinguish `T? name` (followed by `,`, `}`, `=`, or `: none`) from ternary `ok ? a : b`!
            bool isOptField = check(TokenKind::Ident) && check(TokenKind::Question, 1) && check(TokenKind::Ident, 2) &&
                              (check(TokenKind::Comma, 3) || check(TokenKind::RBrace, 3) ||
                               check(TokenKind::Assign, 3) ||
                               (check(TokenKind::Colon, 3) && check(TokenKind::KwNone, 4)));
            bool isTypedOrMod = check(TokenKind::KwConst) || check(TokenKind::KwFixed) ||
                                isCompositionStart(pos_, afterParen) ||
                                isOptField ||
                                (check(TokenKind::Ident) && check(TokenKind::Ident, 1));
            // Issue 5 fix: in anonymous `object { ... }`, only `:` denotes a named field (so `object { x = 5 }` is an assignment expr!)
            bool isNamedOverride = check(TokenKind::Ident) &&
                                   (check(TokenKind::Colon, 1) || (!isAnonObject && check(TokenKind::Assign, 1)));

            if (isAnonObject && !isTypedOrMod && !isNamedOverride) {
                // Positional field in temporary anonymous object: `object { a, b, c }`
                item.name = "_" + std::to_string(posIndex++);
                item.value = parseExpr();
                items.push_back(std::move(item));
            } else {
                while (check(TokenKind::KwConst) || check(TokenKind::KwFixed)) {
                    if (match(TokenKind::KwConst)) item.isConst = true;
                    if (match(TokenKind::KwFixed)) item.isFixed = true;
                }

                if (isCompositionStart(pos_, afterParen)) {
                    advance(); // '('
                    item.protoNames.push_back(expect(TokenKind::Ident, "expected prototype name").text);
                    while (match(TokenKind::Comma)) {
                        item.protoNames.push_back(expect(TokenKind::Ident, "expected prototype name").text);
                    }
                    expect(TokenKind::RParen, "expected ')'");
                    item.name = expect(TokenKind::Ident, "expected field name").text;
                } else if (check(TokenKind::Ident) && check(TokenKind::Question, 1) && check(TokenKind::Ident, 2)) {
                    item.protoNames.push_back(advance().text);
                    advance(); // '?'
                    item.isOptional = true;
                    item.name = advance().text;
                } else if (check(TokenKind::Ident) && check(TokenKind::Ident, 1)) {
                    item.protoNames.push_back(advance().text);
                    item.name = advance().text;
                    if (item.name == "operator") {
                        if (match(TokenKind::LBracket)) {
                            expect(TokenKind::RBracket, "expected ']' in operator[]");
                            if (check(TokenKind::Assign) && (check(TokenKind::Assign, 1) || check(TokenKind::Colon, 1))) {
                                advance();
                                item.name = "__op_index_set";
                            } else {
                                item.name = "__op_index";
                            }
                        } else if (match(TokenKind::Assign)) item.name = "__op_assign";
                        else if (match(TokenKind::PlusAssign)) item.name = "__op_add_assign";
                        else if (match(TokenKind::MinusAssign)) item.name = "__op_sub_assign";
                        else if (match(TokenKind::StarAssign)) item.name = "__op_mul_assign";
                        else if (match(TokenKind::SlashAssign)) item.name = "__op_div_assign";
                        else if (match(TokenKind::PercentAssign)) item.name = "__op_mod_assign";
                        else if (match(TokenKind::AmpAssign)) item.name = "__op_bitand_assign";
                        else if (match(TokenKind::PipeAssign)) item.name = "__op_bitor_assign";
                        else if (match(TokenKind::CaretAssign)) item.name = "__op_bitxor_assign";
                        else if (match(TokenKind::LShiftAssign)) item.name = "__op_shl_assign";
                        else if (match(TokenKind::RShiftAssign)) item.name = "__op_shr_assign";
                        else if (match(TokenKind::Plus)) item.name = "__op_add";
                        else if (match(TokenKind::Minus)) item.name = "__op_sub";
                        else if (match(TokenKind::Star)) item.name = "__op_mul";
                        else if (match(TokenKind::Slash)) item.name = "__op_div";
                        else if (match(TokenKind::Percent)) item.name = "__op_mod";
                        else if (match(TokenKind::Eq)) item.name = "__op_eq";
                        else if (match(TokenKind::Neq)) item.name = "__op_neq";
                        else if (match(TokenKind::Lt)) item.name = "__op_lt";
                        else if (match(TokenKind::Le)) item.name = "__op_le";
                        else if (match(TokenKind::Gt)) item.name = "__op_gt";
                        else if (match(TokenKind::Ge)) item.name = "__op_ge";
                    }
                } else {
                    item.name = expect(TokenKind::Ident, "expected field name in patch").text;
                }

                if (match(TokenKind::Colon) || match(TokenKind::Assign)) {
                    item.value = parseExpr();
                }
                items.push_back(std::move(item));
            }
        }

        if (!match(TokenKind::Comma)) {
            if (check(TokenKind::KwPublic) || check(TokenKind::KwProtected) || check(TokenKind::KwPrivate)) {
                continue;
            }
            break;
        }
    }

    expect(TokenKind::RBrace, "expected '}' to close patch block");
    return std::make_shared<PatchExpr>(loc, std::move(baseProtos), std::move(items));
}

std::vector<ParamDecl> Parser::parseParamList() {
    std::vector<ParamDecl> params;
    expect(TokenKind::LParen, "expected '(' for parameter list");
    if (!check(TokenKind::RParen)) {
        while (true) {
            ParamDecl p;
            p.loc = peek().loc;
            if (match(TokenKind::KwIn)) p.mode = PassMode::In;
            else if (match(TokenKind::KwInout)) p.mode = PassMode::Inout;
            else if (match(TokenKind::KwTake)) p.mode = PassMode::Take;

            // Either `Type[+] name [: default]` or untyped `name [: default]` (e.g. `inout self`, `in T`)
            std::string first = expect(TokenKind::Ident, "expected parameter type or name").text;
            if (match(TokenKind::Plus)) {
                p.typeName = std::move(first);
                p.isStructuralPlus = true;
                p.name = expect(TokenKind::Ident, "expected parameter name after '+'").text;
            } else if (match(TokenKind::Question)) {
                p.typeName = std::move(first);
                p.isOptional = true;
                p.name = expect(TokenKind::Ident, "expected parameter name after '?'").text;
            } else if (check(TokenKind::Ident)) {
                p.typeName = std::move(first);
                p.name = advance().text;
            } else {
                p.name = std::move(first);
            }

            if (match(TokenKind::Colon) || match(TokenKind::Assign)) {
                p.defaultValue = parseExpr();
            }
            params.push_back(std::move(p));
            if (!match(TokenKind::Comma)) break;
        }
    }
    expect(TokenKind::RParen, "expected ')' after parameter list");
    return params;
}

std::vector<FuncSlotItem> Parser::parseFuncSlots() {
    std::vector<FuncSlotItem> slots;
    expect(TokenKind::LBrace, "expected '{' for function body");

    while (!isAtEnd() && !check(TokenKind::RBrace)) {
        if (isSlotLabelAt(pos_)) {
            FuncSlotItem slot;
            slot.loc = peek().loc;
            if (match(TokenKind::KwBefore)) {
                slot.kind = FuncSlotItem::Kind::Before;
                slot.label = expect(TokenKind::Ident, "expected slot name after 'before'").text;
            } else if (match(TokenKind::KwAfter)) {
                slot.kind = FuncSlotItem::Kind::After;
                slot.label = expect(TokenKind::Ident, "expected slot name after 'after'").text;
            } else {
                slot.kind = FuncSlotItem::Kind::Normal;
                slot.label = advance().text;
            }
            expect(TokenKind::Colon, "expected ':' after slot label");

            // A slot owns every statement until the next slot label or '}'.
            // Any '{ ... }' inside a slot is parsed as a normal BlockStmt (real lexical scope).
            while (!isAtEnd() && !check(TokenKind::RBrace) && !isSlotLabelAt(pos_)) {
                slot.stmts.push_back(parseStmt());
            }
            slots.push_back(std::move(slot));
        } else {
            // Unlabeled statement: append to current unlabeled "body" slot or create one
            if (slots.empty() || slots.back().kind != FuncSlotItem::Kind::Unlabeled) {
                FuncSlotItem bodySlot;
                bodySlot.loc = peek().loc;
                bodySlot.kind = FuncSlotItem::Kind::Unlabeled;
                bodySlot.label = "body";
                slots.push_back(std::move(bodySlot));
            }
            slots.back().stmts.push_back(parseStmt());
        }
    }

    expect(TokenKind::RBrace, "expected '}' to close function body");
    return slots;
}

ExprPtr Parser::parseFuncExpr(bool parseParams, std::string baseProto) {
    SourceLoc loc = peek().loc;
    std::vector<ParamDecl> params;
    if (parseParams) {
        params = parseParamList();
    }
    auto slots = parseFuncSlots();
    return std::make_shared<FuncExpr>(loc, parseParams, std::move(params), std::move(slots), std::move(baseProto));
}

} // namespace yvpl
