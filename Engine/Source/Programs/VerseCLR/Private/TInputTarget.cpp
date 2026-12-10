// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "TInputTarget.h"
#include "ArgumentsBuilder.h"

#include "Internationalization/Regex.h"

#include "ULangUEUtils.h" // for FULangConversionUtils

ULANG_THIRD_PARTY_INCLUDES_START
#include "Misc/WildcardString.h"
ULANG_THIRD_PARTY_INCLUDES_END

namespace CmdRunner
{
namespace
{
class TRegexNameComparator : public TNameComparator
{
public:
    TRegexNameComparator(const char* Pattern) : _RegexPattern(BuildPattern(Pattern).AsCString()) {}

    bool Matches(const char* Target) const override
    {
        FRegexMatcher FunctionMatcher(_RegexPattern, Target);
        return FunctionMatcher.FindNext();
    }

private:
    uLang::CUTF8String BuildPattern(const char* Pattern)
    {
        return uLang::CUTF8String("^") + uLang::CUTF8String(Pattern) + uLang::CUTF8String("$");
    }

private:
    FRegexPattern _RegexPattern;
};

class TWildcardNameComparator : public TNameComparator
{
public:
    TWildcardNameComparator(const char* Pattern) : _WildcardString(Pattern) {}
    bool Matches(const char* Target) const override { return _WildcardString.IsMatch(Target); }

private:
    FWildcardString _WildcardString;
};

class SimpleStringComparator : public TNameComparator
{
public:
    SimpleStringComparator(const char* Value) : _String(Value) {}
    bool Matches(const char* Target) const override 
    { 
        return _String == Target;
    }

private:
    uLang::CUTF8String _String;
};
}

uLang::TSRef<TNameComparator> TNameComparator::CreateRegexComparator(const char* Pattern)
{
    return uLang::TSRef<TRegexNameComparator>::New(Pattern);
}

uLang::TSRef<TNameComparator> TNameComparator::CreateWildcardComparator(const char* Pattern)
{
    return uLang::TSRef<TWildcardNameComparator>::New(Pattern);
}

uLang::TSRef<TNameComparator> TNameComparator::CreateSimpleStringComparator(const char* Value)
{
    return uLang::TSRef<SimpleStringComparator>::New(Value);
}


TInputTarget::TInputTarget() = default;

TInputTarget TInputTarget::CreateFromTargetArgs(const uLang::CUTF8String& Target,
                                                const uLang::CUTF8String& Args,
                                                const uLang::CUTF8String& FunctionCallString,
                                                uLang::TSRef<TNameComparator>&& TargetComparator,
                                                CmdRunner::CProgramBuilder& ProgramBuilder)
{

    ArgumentsBuilder ArgumentsBuilder;
    if (ProgramBuilder.ParseArgumentsAsVst(Args) &&
        ArgumentsBuilder.BuildArguments(ProgramBuilder.GetArgumentsVst()))
    {
        TInputTarget Out;        
        ArgumentsBuilder.ExtractArguments(Out._Arguments);
        Out._FunctionNameComparator = uLang::Move(TargetComparator);
        Out._Name = Target;
        Out._FunctionCallString = FunctionCallString;
        return Out;
    }
    return TInputTarget{};
}

TInputTarget TInputTarget::CreateFromTargetArgs(const uLang::CUTF8String& Target,
                                                const uLang::CUTF8String& Args,
                                                CmdRunner::CProgramBuilder& ProgramBuilder)
{
    uLang::CUTF8String ActualTarget = Target.IsEmpty() ? DefaultVerseTarget : Target;
    auto MakeSimpleFunctionCall = [&]() { return ActualTarget + "(" + Args + ")"; };
    uLang::TSRef<TNameComparator> TargetComparator =
        CmdRunner::TNameComparator::CreateWildcardComparator(ActualTarget.AsCString());
    return CreateFromTargetArgs(
        ActualTarget, Args, MakeSimpleFunctionCall(), uLang::Move(TargetComparator), ProgramBuilder);
}

TInputTarget TInputTarget::CreateFromFunctionCall(const uLang::CUTF8String& FunctionCall,
                                                  CmdRunner::CProgramBuilder& ProgramBuilder)
{
    static const FRegexPattern FunctionPattern(TEXT("(.*)[\\(\\[](.*)[\\)\\]]"));

    uLang::CUTF8String Args = "";
    uLang::CUTF8String Target = FunctionCall;
    uLang::CUTF8String FunctionCallString = FunctionCall;
    FRegexMatcher FunctionMatcher(FunctionPattern, FunctionCall.AsCString());
    if (FunctionMatcher.FindNext())
    {
        Target = FULangConversionUtils::FStringToULangStr(FunctionMatcher.GetCaptureGroup(1));
        Args = FULangConversionUtils::FStringToULangStr(FunctionMatcher.GetCaptureGroup(2));
    }
    else
    {
        FunctionCallString += "()";
    }
    uLang::TSRef<TNameComparator> TargetComparator =
        CmdRunner::TNameComparator::CreateSimpleStringComparator(Target.AsCString());
    return CreateFromTargetArgs(uLang::Move(Target),
                                uLang::Move(Args),
                                uLang::Move(FunctionCallString),
                                uLang::Move(TargetComparator),
                                ProgramBuilder);
}

bool TInputTarget::IsValid() const { return _Name.IsFilled() && _FunctionNameComparator.IsValid(); }

bool TInputTarget::MatchesVerseFunction(const uLang::CUTF8String& VerseFunctionName) const
{
    return IsValid() && _FunctionNameComparator->Matches(VerseFunctionName.AsCString());
}

uLang::TArray<uLang::CUTF8String> SplitStringByDelimeter(const uLang::CUTF8String& Src, uLang::UTF8Char Char)
{
    uLang::TArray<uLang::CUTF8String> Result;
    if (Src.IsEmpty())
    {
        return Result;
    }
    uLang::CUTF8String Rhs = Src;
    int32 SplitPosition = Rhs.ToStringView().Find(Char);
    while (SplitPosition != uLang::IndexNone)
    {
        Result.Add(Rhs.ToStringView().SubView(0, SplitPosition));
        Rhs = Rhs.ToStringView().SubView(SplitPosition + 1);
        SplitPosition = Rhs.ToStringView().Find(Char);
    }
    if (Rhs.IsFilled())
    {
        Result.Add(Rhs);
    }
    return Result;
}

uLang::TArray<TInputTarget> GenerateInputTargets(const uLang::TArray<uLang::CUTF8String>& FunctionCalls,
                                                 CmdRunner::CProgramBuilder& ProgramBuilder)
{
    uLang::TArray<TInputTarget> Targets;
    for (const uLang::CUTF8String& FunctionCall : FunctionCalls)
    {
        Targets.Add(TInputTarget::CreateFromFunctionCall(FunctionCall, ProgramBuilder));
    }
    return Targets;
}

uLang::TArray<TInputTarget> GenerateInputTargets(const uLang::CUTF8String& FunctionCall,
                                                 CmdRunner::CProgramBuilder& ProgramBuilder)
{
    uLang::TArray<uLang::CUTF8String> FunctionCalls = SplitStringByDelimeter(FunctionCall, ';');
    return GenerateInputTargets(FunctionCalls, ProgramBuilder);
}

uLang::TArray<TInputTarget> GenerateInputTargets(const uLang::CUTF8String& TargetValue,
                                                 const uLang::CUTF8String& ArgumentsValue,
                                                 CmdRunner::CProgramBuilder& ProgramBuilder)
{
    uLang::TArray<TInputTarget> Targets;
    Targets.Add(TInputTarget::CreateFromTargetArgs(TargetValue, ArgumentsValue, ProgramBuilder));
    return Targets;
}

uLang::TArray<TInputTarget> GenerateDefaultTarget(CmdRunner::CProgramBuilder& ProgramBuilder)
{
    return GenerateInputTargets(uLang::CUTF8String{DefaultVerseTarget}, ProgramBuilder);
}
}
