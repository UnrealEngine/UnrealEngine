// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "VerseString.h"

#include "uLang/Syntax/VstNode.h"
#include "Templates/UniquePtr.h"

#include "VerseDataTypeTraits.h"

namespace CmdRunner
{

struct ArgumentDeleter
{
    using Deleter = void (*)(void*);
    void operator()(uint8* Ptr) const { _Deleter(static_cast<void*>(Ptr)); }
    Deleter _Deleter = [](void*) {};
};

struct VerseArgument
{
    uLang::CUTF8String _StringValue;
    uLang::CUTF8String _DecoratedType;
    uLang::CUTF8String _VerseType;
    TUniquePtr<uint8, ArgumentDeleter> _Bytes;
};

template <typename HeadType> struct VerseArgumentTraits {};

template <typename HeadType> struct VerseArgumentHelper
{
    ArgumentDeleter CreateArgumentDeleter()
    {
        return ArgumentDeleter{
            [](void* Ptr) { delete static_cast<typename VerseArgumentTraits<HeadType>::DataType::CType*>(Ptr); }};
    }

    TUniquePtr<uint8, ArgumentDeleter> GetArgumentBytes(const uLang::CUTF8String& Text)
    {
        void* Data = VerseArgumentTraits<HeadType>::DataType::FromString(Text);
        return TUniquePtr<uint8, ArgumentDeleter>(static_cast<uint8*>(Data), CreateArgumentDeleter());
    }
};

template <typename HeadType> static VerseArgument CreateVerseArgument(const HeadType& V)
{
    const uLang::CUTF8String& Text = V.GetSourceText();
    VerseArgumentHelper<HeadType> TraitsHelper;
    return {Text,
            VerseArgumentTraits<HeadType>::DataType::GetDecoratedType(),
            VerseArgumentTraits<HeadType>::DataType::GetVerseType(),
            TraitsHelper.GetArgumentBytes(Text)};
}

template <> struct VerseArgumentTraits<Verse::Vst::IntLiteral>
{
    using DataType = VerseDataTypeTraits<int>;
};

template <> struct VerseArgumentTraits<Verse::Vst::FloatLiteral>
{
    using DataType = VerseDataTypeTraits<double>;
};

template <> struct VerseArgumentTraits<Verse::Vst::StringLiteral>
{
    using DataType = VerseDataTypeTraits<::verse::string>;
};
}