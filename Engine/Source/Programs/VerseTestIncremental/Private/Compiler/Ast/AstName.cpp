// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/Ast/AstName.h"

#include "Compiler/ULangNessBindings.h"

#include "uLang/Common/Common.h"

namespace VerseInc
{
CAstNameList::CAstNameList()
{
    _Texts.Add(uLang::CUTF8String());
}

uint32_t CAstNameList::Add(const uLang::CUTF8StringView& Text)
{
    if (Text.IsEmpty())
    {
        return 0;
    }

    uLang::CUTF8String Key(Text);
    if (const uint32_t* Index = _IndexByText.Find(Key))
    {
        return *Index;
    }

    const uint32_t NewIndex = static_cast<uint32_t>(_Texts.Num());
    _Texts.Add(Key);
    _IndexByText.Insert(uLang::Move(Key), NewIndex);
    return NewIndex;
}

uLang::CUTF8StringView CAstNameList::GetText(uint32_t Index) const
{
    return _Texts[static_cast<int32_t>(Index)].ToStringView();
}

uLang::CUTF8StringView SAstName::GetText() const
{
    if (IsNull())
    {
        return uLang::CUTF8StringView();
    }

    const CAstNameList* List = _List.Get();
    ULANG_ASSERTF(List != nullptr, "A name refers to a list that has no value.");
    return List->GetText(_Index);
}

bool SAstName::operator==(const SAstName& Other) const
{
    if (IsNull() || Other.IsNull())
    {
        return IsNull() == Other.IsNull();
    }
    if (_List.Identity == Other._List.Identity)
    {
        return _Index == Other._Index;
    }
    return GetText() == Other.GetText();
}
} // namespace VerseInc
