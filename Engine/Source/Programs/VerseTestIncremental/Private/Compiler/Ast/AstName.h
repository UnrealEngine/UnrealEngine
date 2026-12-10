// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compiler/ULangNessBindings.h"
#include "NessCtti.h"
#include "QueryEngine/NessCoreBindings.h"
#include "QueryEngine/QueryHandle.h"

#include "uLang/Common/Containers/Array.h"
#include "uLang/Common/Containers/Map.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Text/UTF8StringView.h"

#include <cstdint>

namespace VerseInc
{
// The names of one top-level member's Ast, or of all the members of a script snippet. A text is in the list once.
class CAstNameList
{
public:
    CAstNameList();

    // The index of Text, added if it is new. Only for the query that makes the list.
    uint32_t Add(const uLang::CUTF8StringView& Text);

    uLang::CUTF8StringView GetText(uint32_t Index) const;

    // [0] is the empty name
    uLang::TArray<uLang::CUTF8String> Texts;

private:
    // Not saved
    uLang::TMap<uLang::CUTF8String, uint32_t> IndexByText;
};
NESS_REFLECT_STRUCT(VerseInc, CAstNameList, void, Texts);

// A name in a top-level member's Ast. Null if Index is 0.
struct SAstName
{
    // The list that has the text
    TQueryHandle<CAstNameList> List;
    uint32_t Index = 0;

    bool IsNull() const { return Index == 0; }

    // Opens List, so not for the query that is making the list.
    uLang::CUTF8StringView GetText() const;

    // Names of different lists are equal if their text is, which opens both lists.
    bool operator==(const SAstName& Other) const;
    bool operator!=(const SAstName& Other) const { return !(*this == Other); }
};
} // namespace VerseInc
