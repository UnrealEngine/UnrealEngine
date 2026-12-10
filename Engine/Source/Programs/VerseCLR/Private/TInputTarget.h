// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Misc/AssertionMacros.h"
#include "CoreTypes.h"

#include "VerseString.h"
#include "CProgramBuilder.h"
#include "VerseArgument.h"

namespace CmdRunner {
constexpr const char* DefaultVerseTarget = "Main";

class TNameComparator : public uLang::CSharedMix
{
public:
    virtual bool Matches(const char* Target) const = 0;

    static uLang::TSRef<TNameComparator> CreateRegexComparator(const char* Pattern);
    static uLang::TSRef<TNameComparator> CreateWildcardComparator(const char* Pattern);
    static uLang::TSRef<TNameComparator> CreateSimpleStringComparator(const char* Value);
};

class AUTORTFM_DISABLE TInputTarget
{
public:
    static TInputTarget CreateFromTargetArgs(const uLang::CUTF8String& Target,
                                             const uLang::CUTF8String& Args,
                                             CmdRunner::CProgramBuilder& ProgrammBuilder);

    static TInputTarget CreateFromFunctionCall(const uLang::CUTF8String& FunctionCall,
                                               CmdRunner::CProgramBuilder& ProgrammBuilder);

    static TInputTarget CreateFromTargetArgs(const uLang::CUTF8String& Target,
                                             const uLang::CUTF8String& Args,
                                             const uLang::CUTF8String& FunctionCallString,
                                             uLang::TSRef<TNameComparator>&& TargetComparator,
                                             CmdRunner::CProgramBuilder& ProgrammBuilder);

    bool IsValid() const;

    bool MatchesVerseFunction(const uLang::CUTF8String& Name) const;

    const uLang::TArray<VerseArgument>& GetArguments() const { return _Arguments; }

    const uLang::CUTF8String& GetName() const { return _Name; }

    const uLang::CUTF8String& GetFunctionCallString() const { return _FunctionCallString; }

private:
    TInputTarget();

private:
    uLang::CUTF8String _Name;
    uLang::TArray<VerseArgument> _Arguments;
    uLang::TSPtr<TNameComparator> _FunctionNameComparator;
    uLang::CUTF8String _FunctionCallString;
};

AUTORTFM_DISABLE
uLang::TArray<uLang::CUTF8String> SplitStringByDelimeter(const uLang::CUTF8String& Src, uLang::UTF8Char Char);

AUTORTFM_DISABLE
uLang::TArray<TInputTarget> GenerateInputTargets(const uLang::TArray<uLang::CUTF8String>& FunctionCalls,
                                                 CmdRunner::CProgramBuilder& ProgramBuilder);

AUTORTFM_DISABLE
uLang::TArray<TInputTarget> GenerateInputTargets(const uLang::CUTF8String& FunctionCall,
                                                 CmdRunner::CProgramBuilder& ProgramBuilder);

AUTORTFM_DISABLE
uLang::TArray<TInputTarget> GenerateInputTargets(const uLang::CUTF8String& TargetValue,
                                                 const uLang::CUTF8String& ArgumentsValue,
                                                 CmdRunner::CProgramBuilder& ProgramBuilder);

AUTORTFM_DISABLE
uLang::TArray<TInputTarget> GenerateDefaultTarget(CmdRunner::CProgramBuilder& ProgramBuilder);
}
