// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compiler/Ast/AstName.h"

#include "Compiler/ULangNessBindings.h"

#include "uLang/Common/Common.h"

namespace VerseInc
{
CAstNameList::CAstNameList()
{
    Texts.Add(uLang::CUTF8String());
}

uint32_t CAstNameList::Add(const uLang::CUTF8StringView& Text)
{
    if (Text.IsEmpty())
    {
        return 0;
    }

    uLang::CUTF8String Key(Text);
    if (const uint32_t* Index = IndexByText.Find(Key))
    {
        return *Index;
    }

    const uint32_t NewIndex = static_cast<uint32_t>(Texts.Num());
    Texts.Add(Key);
    IndexByText.Insert(uLang::Move(Key), NewIndex);
    return NewIndex;
}

uLang::CUTF8StringView CAstNameList::GetText(uint32_t Index) const
{
    return Texts[static_cast<int32_t>(Index)].ToStringView();
}

uLang::CUTF8StringView SAstName::GetText() const
{
    if (IsNull())
    {
        return uLang::CUTF8StringView();
    }

    const CAstNameList* Names = List.Get();
    ULANG_ASSERTF(Names != nullptr, "A name refers to a list that has no value.");
    return Names->GetText(Index);
}

bool SAstName::operator==(const SAstName& Other) const
{
    if (IsNull() || Other.IsNull())
    {
        return IsNull() == Other.IsNull();
    }
    if (List == Other.List)
    {
        return Index == Other.Index;
    }
    return GetText() == Other.GetText();
}
} // namespace VerseInc
