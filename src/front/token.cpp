#include "front/token.hpp"

namespace vela {

const char* token_kind_name(TokenKind kind) {
    switch (kind) {
        case TokenKind::EndOfFile:
            return "EndOfFile";
        case TokenKind::Newline:
            return "Newline";
        case TokenKind::Identifier:
            return "Identifier";
        case TokenKind::IntLiteral:
            return "IntLiteral";
        case TokenKind::StringLiteral:
            return "StringLiteral";
        case TokenKind::KwFun:
            return "KwFun";
        case TokenKind::KwVal:
            return "KwVal";
        case TokenKind::KwVar:
            return "KwVar";
        case TokenKind::KwIf:
            return "KwIf";
        case TokenKind::KwElse:
            return "KwElse";
        case TokenKind::KwWhile:
            return "KwWhile";
        case TokenKind::KwReturn:
            return "KwReturn";
        case TokenKind::KwTrue:
            return "KwTrue";
        case TokenKind::KwFalse:
            return "KwFalse";
        case TokenKind::KwThis:
            return "KwThis";
        case TokenKind::KwFor:
            return "KwFor";
        case TokenKind::KwIn:
            return "KwIn";
        case TokenKind::KwClass:
            return "KwClass";
        case TokenKind::KwExtends:
            return "KwExtends";
        case TokenKind::KwInterface:
            return "KwInterface";
        case TokenKind::KwRecord:
            return "KwRecord";
        case TokenKind::KwEnum:
            return "KwEnum";
        case TokenKind::KwSealed:
            return "KwSealed";
        case TokenKind::KwImplements:
            return "KwImplements";
        case TokenKind::KwMatch:
            return "KwMatch";
        case TokenKind::KwImport:
            return "KwImport";
        case TokenKind::KwModule:
            return "KwModule";
        case TokenKind::KwPublic:
            return "KwPublic";
        case TokenKind::KwPrivate:
            return "KwPrivate";
        case TokenKind::KwNull:
            return "KwNull";
        case TokenKind::KwBreak:
            return "KwBreak";
        case TokenKind::KwContinue:
            return "KwContinue";
        case TokenKind::KwType:
            return "KwType";
        case TokenKind::KwAs:
            return "KwAs";
        case TokenKind::KwIs:
            return "KwIs";
        case TokenKind::LParen:
            return "LParen";
        case TokenKind::RParen:
            return "RParen";
        case TokenKind::LBrace:
            return "LBrace";
        case TokenKind::RBrace:
            return "RBrace";
        case TokenKind::LBracket:
            return "LBracket";
        case TokenKind::RBracket:
            return "RBracket";
        case TokenKind::Comma:
            return "Comma";
        case TokenKind::Colon:
            return "Colon";
        case TokenKind::Arrow:
            return "Arrow";
        case TokenKind::Dot:
            return "Dot";
        case TokenKind::DotDot:
            return "DotDot";
        case TokenKind::Semicolon:
            return "Semicolon";
        case TokenKind::Plus:
            return "Plus";
        case TokenKind::Minus:
            return "Minus";
        case TokenKind::Star:
            return "Star";
        case TokenKind::Slash:
            return "Slash";
        case TokenKind::Percent:
            return "Percent";
        case TokenKind::Equal:
            return "Equal";
        case TokenKind::EqualEqual:
            return "EqualEqual";
        case TokenKind::BangEqual:
            return "BangEqual";
        case TokenKind::Less:
            return "Less";
        case TokenKind::LessEqual:
            return "LessEqual";
        case TokenKind::Greater:
            return "Greater";
        case TokenKind::GreaterEqual:
            return "GreaterEqual";
        case TokenKind::AmpAmp:
            return "AmpAmp";
        case TokenKind::PipePipe:
            return "PipePipe";
        case TokenKind::Bang:
            return "Bang";
    }
    return "?";
}

bool is_keyword(TokenKind kind) {
    switch (kind) {
        case TokenKind::KwFun:
        case TokenKind::KwVal:
        case TokenKind::KwVar:
        case TokenKind::KwIf:
        case TokenKind::KwElse:
        case TokenKind::KwWhile:
        case TokenKind::KwReturn:
        case TokenKind::KwTrue:
        case TokenKind::KwFalse:
        case TokenKind::KwFor:
        case TokenKind::KwIn:
        case TokenKind::KwClass:
        case TokenKind::KwExtends:
        case TokenKind::KwInterface:
        case TokenKind::KwRecord:
        case TokenKind::KwEnum:
        case TokenKind::KwSealed:
        case TokenKind::KwImplements:
        case TokenKind::KwMatch:
        case TokenKind::KwImport:
        case TokenKind::KwModule:
        case TokenKind::KwPublic:
        case TokenKind::KwPrivate:
        case TokenKind::KwNull:
        case TokenKind::KwBreak:
        case TokenKind::KwContinue:
        case TokenKind::KwType:
        case TokenKind::KwAs:
        case TokenKind::KwIs:
            return true;
        default:
            return false;
    }
}

std::string describe_token(const Token& token) {
    switch (token.kind) {
        case TokenKind::EndOfFile:
            return "end of file";
        case TokenKind::Newline:
            return "newline";
        case TokenKind::Identifier:
            return "'" + token.text + "'";
        case TokenKind::IntLiteral:
            return "integer literal";
        case TokenKind::StringLiteral:
            return "string literal";
        default:
            break;
    }
    const char* name = token_kind_name(token.kind);
    // Strip the "Kw" prefix and render keywords in lower case, e.g. "fun".
    if (token.kind >= TokenKind::KwFun && token.kind <= TokenKind::KwIs) {
        std::string word(name + 2);
        for (char& ch : word) {
            if (ch >= 'A' && ch <= 'Z') {
                ch = static_cast<char>(ch - 'A' + 'a');
            }
        }
        return "'" + word + "'";
    }
    if (token.kind == TokenKind::LParen) return "'('";
    if (token.kind == TokenKind::RParen) return "')'";
    if (token.kind == TokenKind::LBrace) return "'{'";
    if (token.kind == TokenKind::RBrace) return "'}'";
    if (token.kind == TokenKind::LBracket) return "'['";
    if (token.kind == TokenKind::RBracket) return "']'";
    if (token.kind == TokenKind::Comma) return "','";
    if (token.kind == TokenKind::Colon) return "':'";
    if (token.kind == TokenKind::Arrow) return "'->'";
    if (token.kind == TokenKind::Dot) return "'.'";
    if (token.kind == TokenKind::DotDot) return "'..'";
    if (token.kind == TokenKind::Semicolon) return "';'";
    if (token.kind == TokenKind::Plus) return "'+'";
    if (token.kind == TokenKind::Minus) return "'-'";
    if (token.kind == TokenKind::Star) return "'*'";
    if (token.kind == TokenKind::Slash) return "'/'";
    if (token.kind == TokenKind::Percent) return "'%'";
    if (token.kind == TokenKind::Equal) return "'='";
    if (token.kind == TokenKind::EqualEqual) return "'=='";
    if (token.kind == TokenKind::BangEqual) return "'!='";
    if (token.kind == TokenKind::Less) return "'<'";
    if (token.kind == TokenKind::LessEqual) return "'<='";
    if (token.kind == TokenKind::Greater) return "'>'";
    if (token.kind == TokenKind::GreaterEqual) return "'>='";
    if (token.kind == TokenKind::AmpAmp) return "'&&'";
    if (token.kind == TokenKind::PipePipe) return "'||'";
    if (token.kind == TokenKind::Bang) return "'!'";
    return "'?'";
}

} // namespace vela
