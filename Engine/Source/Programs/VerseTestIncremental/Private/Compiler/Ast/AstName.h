// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/ULangNessContainerBindings.h"
#include "NessCtti.h"
#include "QueryEngine/NessCoreBindings.h"
#include "QueryEngine/QueryHandle.h"

#include "uLang/Common/Containers/Array.h"
#include "uLang/Common/Containers/Map.h"
#include "uLang/Common/Text/Symbol.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Text/UTF8StringView.h"

#include <cstdint>

namespace VerseInc
{
// The names of one snippet's Ast. A text is in the list once.
class CAstNameList
{
public:
    CAstNameList();

    // The index of Text, added if it is new. Only for the query that makes the list.
    uint32_t Add(const uLang::CUTF8StringView& Text);

    uLang::CUTF8StringView GetText(uint32_t Index) const;

    // [0] is the empty name
    uLang::TArray<uLang::CUTF8String> _Texts;

private:
    // Not saved
    uLang::TMap<uLang::CUTF8String, uint32_t> _IndexByText;
};
NESS_REFLECT_STRUCT(VerseInc, CAstNameList, void, _Texts);

// A name in a snippet's Ast, or one analysis made from a symbol. Null if it has neither.
struct SAstName
{
    SAstName() = default;

    SAstName(const TQueryHandle<CAstNameList>& List, uint32_t Index)
        : _List(List)
        , _Index(Index)
    {
    }

    SAstName(const uLang::CSymbol& Symbol)
        : _Symbol(Symbol)
    {
    }

    // The list that has the text
    TQueryHandle<CAstNameList> _List;
    uint32_t _Index = 0;

    // Set by analysis: the name's symbol, for a name of the list once it is interned
    uLang::CSymbol _Symbol;

    bool IsNull() const { return _Index == 0 && _Symbol.IsNull(); }

    // Only for a name analysis has, so one with a symbol or a null one.
    const uLang::CSymbol& AsSymbol() const;
    operator const uLang::CSymbol&() const { return AsSymbol(); }

    // Opens _List, so not for the query that is making the list.
    uLang::CUTF8StringView GetText() const;

    // Names of different lists are equal if their text is, which opens both lists.
    bool operator==(const SAstName& Other) const;
    bool operator!=(const SAstName& Other) const { return !(*this == Other); }
};
} // namespace VerseInc
