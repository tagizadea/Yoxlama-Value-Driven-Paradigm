#pragma once

#include "diagnostics.hpp"
#include <string>

namespace yvpl {

enum class TokenKind {
    // End of file / invalid
    Eof,
    Invalid,

    // Identifiers & Literals
    Ident,
    IntLit,
    DoubleLit,
    CharLit,
    StringLit,

    // Keywords
    KwConst,
    KwFixed,
    KwIn,
    KwInout,
    KwTake,
    KwAs,
    KwBefore,
    KwAfter,
    KwBase,
    KwStmt,
    KwC,
    KwAsm,
    KwReturn,
    KwIf,
    KwElse,
    KwWhile,
    KwFor,
    KwBreak,
    KwContinue,
    KwTrue,
    KwFalse,
    KwNone,
    KwPublic,
    KwProtected,
    KwPrivate,

    // Punctuation & Delimiters
    LParen,     // (
    RParen,     // )
    LBrace,     // {
    RBrace,     // }
    LBracket,   // [
    RBracket,   // ]
    Comma,      // ,
    Semicolon,  // ;
    Colon,      // :
    Dot,        // .
    Question,   // ?

    // Operators
    Plus,       // +
    Minus,      // -
    Star,       // *
    Slash,      // /
    Percent,    // %
    PlusPlus,   // ++
    MinusMinus, // --
    Bang,       // !
    Tilde,      // ~

    Assign,        // =
    PlusAssign,    // +=
    MinusAssign,   // -=
    StarAssign,    // *=
    SlashAssign,   // /=
    PercentAssign, // %=
    AmpAssign,     // &=
    PipeAssign,    // |=
    CaretAssign,   // ^=
    LShiftAssign,  // <<=
    RShiftAssign,  // >>=

    Eq,         // ==
    Neq,        // !=
    Lt,         // <
    Le,         // <=
    Gt,         // >
    Ge,         // >=

    AndAnd,     // &&
    OrOr,       // ||
    Amp,        // &
    Pipe,       // |
    Caret,      // ^
    LShift,     // <<
    RShift,     // >>
};

struct Token {
    TokenKind kind = TokenKind::Eof;
    std::string text;
    SourceLoc loc;
};

inline const char* tokenKindName(TokenKind k) {
    switch (k) {
        case TokenKind::Eof: return "end-of-file";
        case TokenKind::Invalid: return "invalid";
        case TokenKind::Ident: return "identifier";
        case TokenKind::IntLit: return "integer literal";
        case TokenKind::DoubleLit: return "double literal";
        case TokenKind::CharLit: return "char literal";
        case TokenKind::StringLit: return "string literal";
        case TokenKind::KwConst: return "'const'";
        case TokenKind::KwFixed: return "'fixed'";
        case TokenKind::KwIn: return "'in'";
        case TokenKind::KwInout: return "'inout'";
        case TokenKind::KwTake: return "'take'";
        case TokenKind::KwAs: return "'as'";
        case TokenKind::KwBefore: return "'before'";
        case TokenKind::KwAfter: return "'after'";
        case TokenKind::KwBase: return "'base'";
        case TokenKind::KwStmt: return "'stmt'";
        case TokenKind::KwC: return "'c'";
        case TokenKind::KwAsm: return "'asm'";
        case TokenKind::KwReturn: return "'return'";
        case TokenKind::KwIf: return "'if'";
        case TokenKind::KwElse: return "'else'";
        case TokenKind::KwPublic: return "'public'";
        case TokenKind::KwProtected: return "'protected'";
        case TokenKind::KwPrivate: return "'private'";
        case TokenKind::KwWhile: return "'while'";
        case TokenKind::KwFor: return "'for'";
        case TokenKind::KwBreak: return "'break'";
        case TokenKind::KwContinue: return "'continue'";
        case TokenKind::KwTrue: return "'true'";
        case TokenKind::KwFalse: return "'false'";
        case TokenKind::KwNone: return "'none'";
        case TokenKind::LParen: return "'('";
        case TokenKind::RParen: return "')'";
        case TokenKind::LBrace: return "'{'";
        case TokenKind::RBrace: return "'}'";
        case TokenKind::LBracket: return "'['";
        case TokenKind::RBracket: return "']'";
        case TokenKind::Comma: return "','";
        case TokenKind::Semicolon: return "';'";
        case TokenKind::Colon: return "':'";
        case TokenKind::Dot: return "'.'";
        case TokenKind::Question: return "'?'";
        case TokenKind::Plus: return "'+'";
        case TokenKind::Minus: return "'-'";
        case TokenKind::Star: return "'*'";
        case TokenKind::Slash: return "'/'";
        case TokenKind::Percent: return "'%'";
        case TokenKind::PlusPlus: return "'++'";
        case TokenKind::MinusMinus: return "'--'";
        case TokenKind::Bang: return "'!'";
        case TokenKind::Tilde: return "'~'";
        case TokenKind::Assign: return "'='";
        case TokenKind::PlusAssign: return "'+='";
        case TokenKind::MinusAssign: return "'-='";
        case TokenKind::StarAssign: return "'*='";
        case TokenKind::SlashAssign: return "'/='";
        case TokenKind::PercentAssign: return "'%='";
        case TokenKind::AmpAssign: return "'&='";
        case TokenKind::PipeAssign: return "'|='";
        case TokenKind::CaretAssign: return "'^='";
        case TokenKind::LShiftAssign: return "'<<='";
        case TokenKind::RShiftAssign: return "'>>='";
        case TokenKind::Eq: return "'=='";
        case TokenKind::Neq: return "'!='";
        case TokenKind::Lt: return "'<'";
        case TokenKind::Le: return "'<='";
        case TokenKind::Gt: return "'>'";
        case TokenKind::Ge: return "'>='";
        case TokenKind::AndAnd: return "'&&'";
        case TokenKind::OrOr: return "'||'";
        case TokenKind::Amp: return "'&'";
        case TokenKind::Pipe: return "'|'";
        case TokenKind::Caret: return "'^'";
        case TokenKind::LShift: return "'<<'";
        case TokenKind::RShift: return "'>>'";
    }
    return "<unknown>";
}

} // namespace yvpl
