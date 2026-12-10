// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ParseExternalMappings.h"

#include "llvm/Support/LineIterator.h"

#include <cstddef>
#include <initializer_list>
#include <iostream>
#include <string_view>
#include <string>
#include <system_error>
#include <unordered_map>
#include <variant>

namespace llvm::AutoRTFM
{

namespace
{

// A single lexed token
struct FToken
{
    enum EKind
    {
        RightArrow,   // '->'
        Identifier,   // any sequence of alpha-numeric or '_', '?', '@', '$'
    };

    EKind Kind;
    size_t Line = 0; // Zero-based
    size_t Column = 0; // Zero-based
    size_t Length = 0;
};

/// Parser error.
class ParseError final : public llvm::ErrorInfo<ParseError> {
public:
    ParseError(std::string_view Message, std::string_view FileName, size_t Line, size_t Column)
        : Message(Message)
        , FileName(FileName)
        , Line(Line)
        , Column(Column)
        {}

    void log(llvm::raw_ostream &OS) const override {
        OS << FileName << ":" << (Line + 1) << ":" << (Column + 1) << " error: " << Message;
    }

    std::error_code convertToErrorCode() const override
    {
        return std::make_error_code(std::errc::invalid_argument);
    }

    static char ID;

private:
    std::string Message;
    std::string FileName;
    size_t Line{0};
    size_t Column{0};
};

char ParseError::ID = 0;

// A vector of FToken
using FTokens = std::vector<FToken>;

// A vector of std::string
using FLines = std::vector<std::string>;

// Returns a string describing the token kind
std::string ToString(FToken::EKind Kind)
{
    switch (Kind)
    {
        case FToken::RightArrow:
            return "->";
        case FToken::Identifier:
            return "identifier";
    }
    return "<unknown>";
}

// Returns true iff Char is a whitespace, tab or new-line character
bool IsSpace(char Char)
{
    switch (Char)
    {
        case ' ':
        case '\t':
        case '\n':
        case '\r':
            return true;
        default:
            return false;
    }
}

// Returns true iff Char is an alpha-numeric character
bool IsAlphaNum(char Char)
{
    return (Char >= 'a' && Char <= 'z') ||
           (Char >= 'A' && Char <= 'Z') ||
           (Char >= '0' && Char <= '9');
}

// Returns true iff Char is an alpha-numeric character, or any of the following:
// '_', '?', '@', '$'
bool IsIdentifier(char Char)
{
    return IsAlphaNum(Char) || Char == '_' || Char == '?' || Char == '@' || Char == '$';
}

// Trims characters from the front of String until the first character is not a space
void SkipSpace(std::string_view& String)
{
    while (!String.empty() && IsSpace(String.front()))
    {
        String.remove_prefix(1);
    }
}

// Removes and returns the run of identifier characters from the start of String
std::string_view TakeIdentifier(std::string_view& String)
{
    size_t I = 0;
    for (; I < String.size() && IsIdentifier(String[I]); I++) {}
    std::string_view Identifier = String.substr(0, I);
    String = String.substr(I);
    return Identifier;
}

// If String starts with Prefix then remove Prefix from the start of String and
// return true, otherwise return false and do not modify String.
bool TakePrefix(std::string_view& String, std::string_view Prefix)
{
    size_t N = Prefix.length();
    if (String.length() >= N && String.substr(0, N) == Prefix)
    {
        String = String.substr(N);
        return true;
    }

    return false;
}

// If String starts with Keyword followed by a non-identifier character, or if
// String is exactly Keyword, then then remove Keyword from the start of String
// and return true, otherwise return false and do not modify String.
bool TakeKeyword(std::string_view& String, std::string_view Keyword)
{
    size_t N = Keyword.length();
    if (String.length() >= N && 
        String.substr(0, N) == Keyword && 
        (String.length() == N || !IsIdentifier(String[N])))
    {
        String = String.substr(N);
        return true;
    }

    return false;
}

// The parser implementation.
class FParser
{
    struct FileAndLine
    {
        std::string_view File;
        size_t Line = 0; // Zero-based
    };
    using OpenFnToFirstDef = std::unordered_map<std::string, FileAndLine>;

public:
    // Parses and returns the mappings from all the files in Paths.
    static llvm::Expected<FExternalMappings> ParseFiles(
        llvm::vfs::FileSystem& VFS,
        const std::vector<std::string>& Paths)
    {
        FExternalMappings Mappings;
        OpenFnToFirstDef Definitions;
        for (const std::string& Path : Paths)
        {
            if (llvm::Error Error = ParseFile(VFS, Path, Mappings, Definitions))
            {
                return Error;
            }
        }
        // Build the open-name index now that Functions is fully populated:
        // entries are stable in memory from here on, so the pointers stored
        // in ByOpenName won't dangle.
        Mappings.ByOpenName.clear();
        for (const FExternalMapping& M : Mappings.Functions)
        {
            Mappings.ByOpenName[M.Open.Name] = &M;
        }
        return Mappings;
    }

private:
    // Parses and returns the mappings from the file Path.
    static llvm::Error ParseFile(
        llvm::vfs::FileSystem& VFS,
        const std::string& Path,
        FExternalMappings& Mappings,
        OpenFnToFirstDef& Definitions)
    {
        Mappings.Files.push_back(Path);

        FParser Parser{Path, Mappings, Definitions};
        if (llvm::Error Error = Parser.ReadFile(VFS))
        {
            return createFileError(Path, std::move(Error));
        }
        if (llvm::Error Error = Parser.Lex())
        {
            return Error;
        }
        if (llvm::Error Error = Parser.Parse())
        {
            return Error;
        }
        return llvm::Error::success();
    }
    
    FParser(std::string_view FilePath, FExternalMappings& Mappings, OpenFnToFirstDef& Definitions)
        : FilePath{FilePath}, Mappings{Mappings}, Definitions{Definitions} {} 

    // Populates Lines with the content of the file at FilePath.
    llvm::Error ReadFile(llvm::vfs::FileSystem& VFS)
    {
        llvm::Expected<std::unique_ptr<llvm::MemoryBuffer>> Buffer =
            llvm::errorOrToExpected(VFS.getBufferForFile(FilePath));
        if (!Buffer)
        {
            return Buffer.takeError();
        }

        std::string Line;
        for (llvm::line_iterator I(*Buffer->get(), /* SkipBlanks */ false); !I.is_at_eof(); ++I)
        {
            Lines.push_back(std::string((*I).trim()));
        }

        return llvm::Error::success();
    }

    // Lexes the content of Lines, populating Tokens.
    llvm::Error Lex()
    {
        for (size_t LineIdx = 0; LineIdx < Lines.size(); LineIdx++)
        {
            std::string_view Chars = Lines[LineIdx];
            while (true)
            {
                SkipSpace(Chars);

                if (Chars.empty())
                {
                    break;
                }

                size_t ColumnIdx = &Chars[0] - &Lines[LineIdx][0];

                if (TakePrefix(Chars, "#"))
                {
                    break; // Line comment
                }
                if (TakeKeyword(Chars, "->"))
                {
                    Tokens.push_back(FToken{FToken::RightArrow, LineIdx, ColumnIdx, 2});
                    continue;
                }
                if (std::string_view Ident = TakeIdentifier(Chars); !Ident.empty())
                {
                    Tokens.push_back(FToken{FToken::Identifier, LineIdx, ColumnIdx, Ident.length()});
                    continue;
                }

                return llvm::make_error<ParseError>("unexpected character '" + std::string(1, Chars[0]) + "'", FilePath, LineIdx, ColumnIdx);
            }
        }

        return llvm::Error::success();
    }

    // Parses Tokens, populating Mappings.
    llvm::Error Parse()
    {
        for (size_t TokenIndex = 0; TokenIndex < Tokens.size();)
        {
            const FToken& Token = Tokens[TokenIndex];

            FExternalMapping Mapping;
            Mapping.File = Mappings.Files.size() - 1;
            Mapping.Line = Token.Line;

            if (MatchIdentifier(TokenIndex, "map"))
            {
                // 'map' function '->' function
                auto OpenResult = ParseFunction(TokenIndex);
                if (!OpenResult)
                {
                    return OpenResult.takeError();
                }

                if (llvm::Error Error = ExpectToken(TokenIndex, FToken::RightArrow))
                {
                    return Error;
                }

                auto ClosedResult = ParseFunction(TokenIndex);
                if (!ClosedResult)
                {
                    return ClosedResult.takeError();
                }

                Mapping.Open = *OpenResult;
                Mapping.Closed = *ClosedResult;
            }
            else if (MatchIdentifier(TokenIndex, "same"))
            {
                // 'same' function
                auto FnResult = ParseFunction(TokenIndex);
                if (!FnResult)
                {
                    return FnResult.takeError();
                }

                Mapping.Open = *FnResult;
                Mapping.Closed = *FnResult;
            }
            else if (MatchIdentifier(TokenIndex, "disable"))
            {
                // 'disable' function
                auto FnResult = ParseFunction(TokenIndex);
                if (!FnResult)
                {
                    return FnResult.takeError();
                }

                Mapping.Open = *FnResult;
            }
            else
            {
                return llvm::make_error<ParseError>(
                    "unexpected " + ToString(Token.Kind) + " '" + TokenText(TokenIndex) + "'",
                    FilePath, Token.Line, Token.Column);
            }

            if (llvm::Error Error = AddMapping(std::move(Mapping), Token))
            {
                return Error;
            }
        }
        return llvm::Error::success();
    }

    // Appends Mapping to Mappings, erroring if a mapping has already
    // been added with the same open function.
    llvm::Error AddMapping(FExternalMapping&& Mapping, const FToken& CurrentToken)
    {
        auto [It, bAdded] = Definitions.insert({Mapping.Open.Name, FileAndLine{FilePath, CurrentToken.Line}});
        if (bAdded)
        {
            Mappings.Functions.push_back(Mapping);
            return llvm::Error::success();
        }

        return llvm::make_error<ParseError>(
            "duplicate definition for '" + Mapping.Open.Name + "'. First declared at: " +
                std::string(It->second.File) + ":" + std::to_string(It->second.Line + 1),
            FilePath, CurrentToken.Line, CurrentToken.Column);
    }

    // Parses a function declaration with the syntax:
    // identifier
    llvm::Expected<FFunctionInfo> ParseFunction(size_t& TokenIndex)
    {
        FFunctionInfo FnInfo;
        if (auto Error = ExpectToken(TokenIndex, FToken::Identifier))
        {
            return Error;
        }
        FnInfo.Name = TokenText(TokenIndex - 1);
        return FnInfo;
    }

    // Checks that the next N tokens starting with TokenIndex have the token 
    // kinds in Kinds. Returns an error for the first kind mismatch.
    // If the token kinds match, then TokenIndex is incremented by the number of
    // kinds in Kinds.
    llvm::Error ExpectTokenSequence(size_t& TokenIndex, std::initializer_list<FToken::EKind> Kinds)
    {
        for (FToken::EKind Kind : Kinds)
        {
            if (llvm::Error Error = ExpectToken(TokenIndex, Kind))
            {
                return Error;
            }
        }
        return llvm::Error::success();
    }

    // Checks that the token with index TokenIndex has the kind Kind, returning
    // an error if they do not match. 
    // Increments TokenIndex if the token kind matches.
    llvm::Error ExpectToken(size_t& TokenIndex, FToken::EKind Kind)
    {
        if (TokenIndex >= Tokens.size())
        {
            return llvm::make_error<ParseError>("expected " + ToString(Kind) + " but reached end of the file", FilePath, Lines.size(), 0);
        }
        const FToken& Token = Tokens[TokenIndex];
        if (Token.Kind != Kind)
        {
            return llvm::make_error<ParseError>("expected " + ToString(Kind) + " but found " + ToString(Token.Kind), FilePath, Token.Line, Token.Column);
        }
        TokenIndex++;
        return llvm::Error::success();
    }

    // Returns true and increments TokenKind iff token with index TokenIndex has 
    // the kind Kind.
    bool MatchToken(size_t& TokenIndex, FToken::EKind Kind)
    {
        if (TokenIndex >= Tokens.size() || Tokens[TokenIndex].Kind != Kind)
        {
            return false;
        }
        TokenIndex++;
        return true;
    }

    // Returns true and increments TokenKind iff token with index TokenIndex is 
    // an identifier with the text Text.
    bool MatchIdentifier(size_t& TokenIndex, std::string_view Text)
    {
        if (TokenIndex >= Tokens.size() || 
            Tokens[TokenIndex].Kind != FToken::Identifier || 
            TokenText(TokenIndex) != Text)
        {
            return false;
        }
        TokenIndex++;
        return true;
    }

    // Returns the text of the token with index TokenIndex.
    std::string TokenText(size_t TokenIndex)
    {
        if (TokenIndex >= Tokens.size())
        {
            return "";
        }
        const FToken& Token = Tokens[TokenIndex];
        return Lines[Token.Line].substr(Token.Column, Token.Length);
    }

    std::string_view FilePath;
    FExternalMappings& Mappings;
    OpenFnToFirstDef& Definitions;
    FLines Lines;
    FTokens Tokens;
};

} //  anonymous namespace

llvm::Expected<FExternalMappings> ParseExternalMappings(llvm::vfs::FileSystem& VFS, const std::vector<std::string>& Paths)
{
    return FParser::ParseFiles(VFS, Paths);
}

}  // namespace llvm::AutoRTFM
