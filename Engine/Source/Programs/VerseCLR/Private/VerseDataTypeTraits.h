// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include <inttypes.h>

#include "VerseString.h"
#include "uLang/Common/Text/UTF8String.h"
#include "ULangUEUtils.h"

namespace CmdRunner
{

template <typename HeadType> struct VerseDataTypeTraits {};

template <> struct VerseDataTypeTraits<void>
{
    using CType = void;
    static const char* GetDecoratedType() { return "void"; }
    static const char* GetVerseType() { return "void"; }
    static uLang::CUTF8String ToString()
    {
        return uLang::CUTF8String::GetEmpty();
    }
};

template <> struct VerseDataTypeTraits<int>
{
    using CType = int64;
    static const char* GetDecoratedType() { return "int"; }
    static const char* GetVerseType() { return "int"; }
    static int64 GetSize() { return sizeof(CType); }
    static CType* FromString(const uLang::CUTF8String& Text)
    {            
        return new CType(FPlatformString::Atoi64(*Text));
    }
    static uLang::CUTF8String ToString(CType Value)
    {
        return {"%" PRId64 "", Value};
    }
};

template <> struct VerseDataTypeTraits<double>
{
    using CType = double;
    static const char* GetDecoratedType() { return "float"; }
    static const char* GetVerseType() { return "float"; }
    static int64 GetSize() { return sizeof(CType); }
    static CType* FromString(const uLang::CUTF8String& Text)
    {
        CType Actual = FPlatformString::Atod(*Text);
        return new CType(Actual);
    }
    static uLang::CUTF8String ToString(CType Value)
    {
        return {"%f", Value};
    }
};

template <> struct VerseDataTypeTraits<::verse::string>
{
    using CType = ::verse::string;
    static const char* GetDecoratedType() { return "[]char"; }
    static const char* GetVerseType() { return "string"; }
    static int64 GetSize() { return sizeof(CType*); }
    static CType* FromString(const uLang::CUTF8String& Text)
    { 
        return new CType(Text.AsCString());
    }
    static uLang::CUTF8String ToString(const CType& Value)
    {
        return FULangConversionUtils::FUtf8StringViewToULangString(Value);
    }
};

template <> struct VerseDataTypeTraits<bool>
{
    using CType = bool;
    static const char* GetDecoratedType() { return "logic"; }
    static const char* GetVerseType() { return "logic"; }
    static uLang::CUTF8String ToString(CType Value)
    {
        return Value ? "true" : "false";
    }
};

}