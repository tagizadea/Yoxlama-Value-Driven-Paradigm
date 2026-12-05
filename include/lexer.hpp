#pragma once

#include "diagnostics.hpp"
#include "token.hpp"
#include <string>
#include <vector>

namespace yvpl {

class Lexer {
public:
    Lexer(std::string source, std::string filename, DiagnosticEngine& diag);
    std::vector<Token> tokenize();

private:
    char peek(size_t offset = 0) const;
    char advance();
    bool isAtEnd() const;
    void skipWhitespaceAndComments();

    Token lexIdentifierOrKeyword();
    Token lexNumber();
    Token lexString();
    Token lexChar();

    std::string source_;
    std::string filename_;
    DiagnosticEngine& diag_;
    size_t pos_ = 0;
    int line_ = 1;
    int col_ = 1;
};

} // namespace yvpl
