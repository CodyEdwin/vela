#include "front/token.hpp"

namespace vela {

const char* token_kind_name(TokenKind kind) {
    switch (kind) {
        case TokenKind::EndOfFile:
            return "EndOfFile";
        case TokenKind::Identifier:
            return "Identifier";
        case TokenKind::IntLiteral:
            return "IntLiteral";
        case TokenKind::StringLiteral:
            return "StringLiteral";
        case TokenKind::KwFinal:
            return "KwFinal";
        case TokenKind::KwIf:
            return "KwIf";
        case TokenKind::KwElse:
            return "KwElse";
        case TokenKind::KwWhile:
            return "KwWhile";
        case TokenKind::KwFor:
            return "KwFor";
        case TokenKind::KwIn:
            return "KwIn";
        case TokenKind::KwReturn:
            return "KwReturn";
        case TokenKind::KwBreak:
            return "KwBreak";
        case TokenKind::KwContinue:
            return "KwContinue";
        case TokenKind::KwTrue:
            return "KwTrue";
        case TokenKind::KwFalse:
            return "KwFalse";
        case TokenKind::KwThis:
            return "KwThis";
        case TokenKind::KwClass:
            return "KwClass";
        case TokenKind::KwExtends:
            return "KwExtends";
        case TokenKind::KwInterface:
            return "KwInterface";
        case TokenKind::KwImplements:
            return "KwImplements";
        case TokenKind::KwRecord:
            return "KwRecord";
        case TokenKind::KwEnum:
            return "KwEnum";
        case TokenKind::KwSealed:
            return "KwSealed";
        case TokenKind::KwMatch:
            return "KwMatch";
        case TokenKind::KwImport:
            return "KwImport";
        case TokenKind::KwPackage:
            return "KwPackage";
        case TokenKind::KwModule:
            return "KwModule";
        case TokenKind::KwPublic:
            return "KwPublic";
        case TokenKind::KwPrivate:
            return "KwPrivate";
        case TokenKind::KwNull:
            return "KwNull";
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
        case TokenKind::FatArrow:
            return "FatArrow";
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
        case TokenKind::Question:
            return "Question";
    }
    return "?";
}

bool is_keyword(TokenKind kind) {
    return kind >= TokenKind::KwFinal && kind <= TokenKind::KwIs;
}

std::string describe_token(const Token& token) {
    switch (token.kind) {
        case TokenKind::EndOfFile:
            return "end of file";
        case TokenKind::Identifier:
            return "'" + token.text + "'";
        case TokenKind::IntLiteral:
            return "integer literal";
        case TokenKind::StringLiteral:
            return "string literal";
        default:
            break;
    }
    if (is_keyword(token.kind)) {
        const char* name = token_kind_name(token.kind);
        std::string word(name + 2); // strip "Kw"
        for (char& ch : word) {
            if (ch >= 'A' && ch <= 'Z') {
                ch = static_cast<char>(ch - 'A' + 'a');
            }
        }
        return "'" + word + "'";
    }
    switch (token.kind) {
        case TokenKind::LParen:
            return "'('";
        case TokenKind::RParen:
            return "')'";
        case TokenKind::LBrace:
            return "'{'";
        case TokenKind::RBrace:
            return "'}'";
        case TokenKind::LBracket:
            return "'['";
        case TokenKind::RBracket:
            return "']'";
        case TokenKind::Comma:
            return "','";
        case TokenKind::Dot:
            return "'.'";
        case TokenKind::DotDot:
            return "'..'";
        case TokenKind::Semicolon:
            return "';'";
        case TokenKind::Plus:
            return "'+'";
        case TokenKind::Minus:
            return "'-'";
        case TokenKind::Star:
            return "'*'";
        case TokenKind::Slash:
            return "'/'";
        case TokenKind::Percent:
            return "'%'";
        case TokenKind::Equal:
            return "'='";
        case TokenKind::EqualEqual:
            return "'=='";
        case TokenKind::BangEqual:
            return "'!='";
        case TokenKind::FatArrow:
            return "'=>'";
        case TokenKind::Less:
            return "'<'";
        case TokenKind::LessEqual:
            return "'<='";
        case TokenKind::Greater:
            return "'>'";
        case TokenKind::GreaterEqual:
            return "'>='";
        case TokenKind::AmpAmp:
            return "'&&'";
        case TokenKind::PipePipe:
            return "'||'";
        case TokenKind::Bang:
            return "'!'";
        case TokenKind::Question:
            return "'?'";
        default:
            break;
    }
    return "'?'";
}

} // namespace vela
