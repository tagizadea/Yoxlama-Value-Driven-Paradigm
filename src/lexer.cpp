#include "lexer.hpp"
#include <cctype>
#include <unordered_map>

namespace yvpl {

static const std::unordered_map<std::string, TokenKind> kKeywords = {
    {"const", TokenKind::KwConst},
    {"fixed", TokenKind::KwFixed},
    {"in", TokenKind::KwIn},
    {"inout", TokenKind::KwInout},
    {"take", TokenKind::KwTake},
    {"as", TokenKind::KwAs},
    {"before", TokenKind::KwBefore},
    {"after", TokenKind::KwAfter},
    {"base", TokenKind::KwBase},
    {"stmt", TokenKind::KwStmt},
    {"return", TokenKind::KwReturn},
    {"if", TokenKind::KwIf},
    {"else", TokenKind::KwElse},
    {"while", TokenKind::KwWhile},
    {"for", TokenKind::KwFor},
    {"break", TokenKind::KwBreak},
    {"continue", TokenKind::KwContinue},
    {"true", TokenKind::KwTrue},
    {"false", TokenKind::KwFalse},
    {"none", TokenKind::KwNone},
    {"public", TokenKind::KwPublic},
    {"protected", TokenKind::KwProtected},
    {"private", TokenKind::KwPrivate},
};

Lexer::Lexer(std::string source, std::string filename, DiagnosticEngine& diag)
    : source_(std::move(source)), filename_(std::move(filename)), diag_(diag) {}

char Lexer::peek(size_t offset) const {
    if (pos_ + offset >= source_.size()) return '\0';
    return source_[pos_ + offset];
}

char Lexer::advance() {
    if (isAtEnd()) return '\0';
    char c = source_[pos_++];
    if (c == '\n') {
        ++line_;
        col_ = 1;
    } else {
        ++col_;
    }
    return c;
}

bool Lexer::isAtEnd() const {
    return pos_ >= source_.size();
}

void Lexer::skipWhitespaceAndComments() {
    while (!isAtEnd()) {
        char c = peek();
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            advance();
        } else if (c == '/' && peek(1) == '/') {
            while (!isAtEnd() && peek() != '\n') advance();
        } else if (c == '/' && peek(1) == '*') {
            SourceLoc startLoc{filename_, line_, col_};
            advance();
            advance();
            bool closed = false;
            while (!isAtEnd()) {
                if (peek() == '*' && peek(1) == '/') {
                    advance();
                    advance();
                    closed = true;
                    break;
                }
                advance();
            }
            if (!closed) {
                diag_.error(startLoc, "unterminated block comment");
            }
        } else {
            break;
        }
    }
}

Token Lexer::lexIdentifierOrKeyword() {
    SourceLoc loc{filename_, line_, col_};
    std::string text;
    while (!isAtEnd() && (std::isalnum(static_cast<unsigned char>(peek())) || peek() == '_')) {
        text.push_back(advance());
    }
    auto it = kKeywords.find(text);
    if (it != kKeywords.end()) {
        return Token{it->second, std::move(text), loc};
    }
    return Token{TokenKind::Ident, std::move(text), loc};
}

Token Lexer::lexNumber() {
    SourceLoc loc{filename_, line_, col_};
    std::string text;
    bool isDouble = false;

    if (peek() == '0' && (peek(1) == 'x' || peek(1) == 'X')) {
        text.push_back(advance());
        text.push_back(advance());
        while (!isAtEnd() && std::isxdigit(static_cast<unsigned char>(peek()))) {
            text.push_back(advance());
        }
    } else {
        while (!isAtEnd() && std::isdigit(static_cast<unsigned char>(peek()))) {
            text.push_back(advance());
        }
        if (peek() == '.' && std::isdigit(static_cast<unsigned char>(peek(1)))) {
            isDouble = true;
            text.push_back(advance());
            while (!isAtEnd() && std::isdigit(static_cast<unsigned char>(peek()))) {
                text.push_back(advance());
            }
        }
        if (peek() == 'e' || peek() == 'E') {
            isDouble = true;
            text.push_back(advance());
            if (peek() == '+' || peek() == '-') {
                text.push_back(advance());
            }
            while (!isAtEnd() && std::isdigit(static_cast<unsigned char>(peek()))) {
                text.push_back(advance());
            }
        }
    }
    // Optional L/l suffix for long
    if (!isDouble && (peek() == 'L' || peek() == 'l')) {
        text.push_back(advance());
    }

    return Token{isDouble ? TokenKind::DoubleLit : TokenKind::IntLit, std::move(text), loc};
}

Token Lexer::lexString() {
    SourceLoc loc{filename_, line_, col_};
    advance(); // opening "
    std::string value;
    while (!isAtEnd() && peek() != '"') {
        char c = advance();
        if (c == '\\' && !isAtEnd()) {
            char esc = advance();
            switch (esc) {
                case 'n': value.push_back('\n'); break;
                case 't': value.push_back('\t'); break;
                case 'r': value.push_back('\r'); break;
                case '\\': value.push_back('\\'); break;
                case '"': value.push_back('"'); break;
                case '0': value.push_back('\0'); break;
                default: value.push_back(esc); break;
            }
        } else {
            value.push_back(c);
        }
    }
    if (isAtEnd()) {
        diag_.error(loc, "unterminated string literal");
    } else {
        advance(); // closing "
    }
    return Token{TokenKind::StringLit, std::move(value), loc};
}

Token Lexer::lexChar() {
    SourceLoc loc{filename_, line_, col_};
    advance(); // opening '
    std::string value;
    if (!isAtEnd() && peek() != '\'') {
        char c = advance();
        if (c == '\\' && !isAtEnd()) {
            char esc = advance();
            switch (esc) {
                case 'n': value.push_back('\n'); break;
                case 't': value.push_back('\t'); break;
                case 'r': value.push_back('\r'); break;
                case '\\': value.push_back('\\'); break;
                case '\'': value.push_back('\''); break;
                case '0': value.push_back('\0'); break;
                default: value.push_back(esc); break;
            }
        } else {
            value.push_back(c);
        }
    }
    if (peek() != '\'') {
        diag_.error(loc, "unterminated or multi-character char literal");
        while (!isAtEnd() && peek() != '\'' && peek() != '\n') advance();
    }
    if (peek() == '\'') advance();
    return Token{TokenKind::CharLit, std::move(value), loc};
}

std::vector<Token> Lexer::tokenize() {
    std::vector<Token> tokens;
    while (true) {
        skipWhitespaceAndComments();
        if (isAtEnd()) {
            tokens.push_back(Token{TokenKind::Eof, "", SourceLoc{filename_, line_, col_}});
            break;
        }

        SourceLoc loc{filename_, line_, col_};
        char c = peek();

        if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
            tokens.push_back(lexIdentifierOrKeyword());
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c))) {
            tokens.push_back(lexNumber());
            continue;
        }
        if (c == '"') {
            tokens.push_back(lexString());
            continue;
        }
        if (c == '\'') {
            tokens.push_back(lexChar());
            continue;
        }

        advance();
        switch (c) {
            case '(': tokens.push_back({TokenKind::LParen, "(", loc}); break;
            case ')': tokens.push_back({TokenKind::RParen, ")", loc}); break;
            case '{': tokens.push_back({TokenKind::LBrace, "{", loc}); break;
            case '}': tokens.push_back({TokenKind::RBrace, "}", loc}); break;
            case '[': tokens.push_back({TokenKind::LBracket, "[", loc}); break;
            case ']': tokens.push_back({TokenKind::RBracket, "]", loc}); break;
            case ',': tokens.push_back({TokenKind::Comma, ",", loc}); break;
            case ';': tokens.push_back({TokenKind::Semicolon, ";", loc}); break;
            case ':': tokens.push_back({TokenKind::Colon, ":", loc}); break;
            case '.': tokens.push_back({TokenKind::Dot, ".", loc}); break;
            case '?': tokens.push_back({TokenKind::Question, "?", loc}); break;
            case '~': tokens.push_back({TokenKind::Tilde, "~", loc}); break;
            case '^':
                if (peek() == '=') { advance(); tokens.push_back({TokenKind::CaretAssign, "^=", loc}); }
                else tokens.push_back({TokenKind::Caret, "^", loc});
                break;
            case '+':
                if (peek() == '+') { advance(); tokens.push_back({TokenKind::PlusPlus, "++", loc}); }
                else if (peek() == '=') { advance(); tokens.push_back({TokenKind::PlusAssign, "+=", loc}); }
                else tokens.push_back({TokenKind::Plus, "+", loc});
                break;
            case '-':
                if (peek() == '-') { advance(); tokens.push_back({TokenKind::MinusMinus, "--", loc}); }
                else if (peek() == '=') { advance(); tokens.push_back({TokenKind::MinusAssign, "-=", loc}); }
                else tokens.push_back({TokenKind::Minus, "-", loc});
                break;
            case '*':
                if (peek() == '=') { advance(); tokens.push_back({TokenKind::StarAssign, "*=", loc}); }
                else tokens.push_back({TokenKind::Star, "*", loc});
                break;
            case '/':
                if (peek() == '=') { advance(); tokens.push_back({TokenKind::SlashAssign, "/=", loc}); }
                else tokens.push_back({TokenKind::Slash, "/", loc});
                break;
            case '%':
                if (peek() == '=') { advance(); tokens.push_back({TokenKind::PercentAssign, "%=", loc}); }
                else tokens.push_back({TokenKind::Percent, "%", loc});
                break;
            case '!':
                if (peek() == '=') { advance(); tokens.push_back({TokenKind::Neq, "!=", loc}); }
                else tokens.push_back({TokenKind::Bang, "!", loc});
                break;
            case '=':
                if (peek() == '=') { advance(); tokens.push_back({TokenKind::Eq, "==", loc}); }
                else tokens.push_back({TokenKind::Assign, "=", loc});
                break;
            case '<':
                // Check for `<c> { ... }` or `<asm> { ... }` / `<asm>("...")`
                if (peek() == 'c' && peek(1) == '>') {
                    size_t look = pos_ + 2;
                    while (look < source_.size() && (source_[look] == ' ' || source_[look] == '\t' || source_[look] == '\r' || source_[look] == '\n')) ++look;
                    if (look < source_.size() && source_[look] == '{') {
                        pos_ = look + 1;
                        std::string raw;
                        int depth = 1;
                        while (!isAtEnd() && depth > 0) {
                            char ch = advance();
                            if (ch == '"' || ch == '\'') {
                                char quote = ch;
                                raw.push_back(ch);
                                while (!isAtEnd()) {
                                    char sc = advance();
                                    raw.push_back(sc);
                                    if (sc == '\\' && !isAtEnd()) raw.push_back(advance());
                                    else if (sc == quote) break;
                                }
                            } else if (ch == '{') {
                                ++depth;
                                raw.push_back(ch);
                            } else if (ch == '}') {
                                --depth;
                                if (depth > 0) raw.push_back(ch);
                            } else {
                                raw.push_back(ch);
                            }
                        }
                        if (depth != 0) diag_.error(loc, "unterminated inline '<c> { ... }' block");
                        tokens.push_back({TokenKind::KwC, std::move(raw), loc});
                        break;
                    }
                }
                if (peek() == 'a' && peek(1) == 's' && peek(2) == 'm' && peek(3) == '>') {
                    advance(); advance(); advance(); advance(); // consume `asm>`
                    size_t look = pos_;
                    while (look < source_.size() && (source_[look] == ' ' || source_[look] == '\t' || source_[look] == '\r' || source_[look] == '\n')) ++look;
                    if (look < source_.size() && source_[look] == '{') {
                        pos_ = look + 1;
                        std::string raw;
                        int depth = 1;
                        while (!isAtEnd() && depth > 0) {
                            char ch = advance();
                            if (ch == '"' || ch == '\'') {
                                char quote = ch;
                                raw.push_back(ch);
                                while (!isAtEnd()) {
                                    char sc = advance();
                                    raw.push_back(sc);
                                    if (sc == '\\' && !isAtEnd()) raw.push_back(advance());
                                    else if (sc == quote) break;
                                }
                            } else if (ch == '{') {
                                ++depth;
                                raw.push_back(ch);
                            } else if (ch == '}') {
                                --depth;
                                if (depth > 0) raw.push_back(ch);
                            } else {
                                raw.push_back(ch);
                            }
                        }
                        if (depth != 0) diag_.error(loc, "unterminated inline '<asm> { ... }' block");
                        tokens.push_back({TokenKind::KwAsm, std::move(raw), loc});
                    } else {
                        tokens.push_back({TokenKind::KwAsm, "", loc});
                    }
                    break;
                }
                if (peek() == '=') { advance(); tokens.push_back({TokenKind::Le, "<=", loc}); }
                else if (peek() == '<') {
                    advance();
                    if (peek() == '=') { advance(); tokens.push_back({TokenKind::LShiftAssign, "<<=", loc}); }
                    else tokens.push_back({TokenKind::LShift, "<<", loc});
                }
                else tokens.push_back({TokenKind::Lt, "<", loc});
                break;
            case '>':
                if (peek() == '=') { advance(); tokens.push_back({TokenKind::Ge, ">=", loc}); }
                else if (peek() == '>') {
                    advance();
                    if (peek() == '=') { advance(); tokens.push_back({TokenKind::RShiftAssign, ">>=", loc}); }
                    else tokens.push_back({TokenKind::RShift, ">>", loc});
                }
                else tokens.push_back({TokenKind::Gt, ">", loc});
                break;
            case '&':
                if (peek() == '&') { advance(); tokens.push_back({TokenKind::AndAnd, "&&", loc}); }
                else if (peek() == '=') { advance(); tokens.push_back({TokenKind::AmpAssign, "&=", loc}); }
                else tokens.push_back({TokenKind::Amp, "&", loc});
                break;
            case '|':
                if (peek() == '|') { advance(); tokens.push_back({TokenKind::OrOr, "||", loc}); }
                else if (peek() == '=') { advance(); tokens.push_back({TokenKind::PipeAssign, "|=", loc}); }
                else tokens.push_back({TokenKind::Pipe, "|", loc});
                break;
            default:
                diag_.error(loc, std::string("unexpected character '") + c + "'");
                tokens.push_back({TokenKind::Invalid, std::string(1, c), loc});
                break;
        }
    }
    return tokens;
}

} // namespace yvpl
