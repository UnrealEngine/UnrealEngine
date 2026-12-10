// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseFunctionToCall.h"

#include "ULangUEUtils.h" // for FULangConversionUtils
#include "uLang/Common/Text/UTF8StringBuilder.h"
#if WITH_VERSE_BPVM
#include"Misc/Paths.h"
#include "VerseVM/VVMPackageName.h"
#endif
#include "VerseVM/VVMNames.h"

namespace CmdRunner {

uLang::CUTF8String CreateDecoratedString(const FunctionToCall& Function)
{
    auto Name = Verse::Names::GetDecoratedName(FULangConversionUtils::ULangStrToFUtf8StringView(Function.VersePath),
                                               FULangConversionUtils::ULangStrToFUtf8StringView(Function.ModuleName),
                                               FULangConversionUtils::ULangStrToFUtf8StringView(Function.Name));
    return FULangConversionUtils::FUtf8StringViewToULangStringView(Name.ToView());
}

#if WITH_VERSE_BPVM
FString GetFunctionAssetPath(const FunctionToCall& Function)
{
    const FString PackageName = FULangConversionUtils::ULangStrToFString(Function.PackageName);
    const FString VersePath = FULangConversionUtils::ULangStrToFString(Function.VersePath);
    FString QualifiedClassName = FULangConversionUtils::ULangStrToFString(Function.ModuleName);
    if (Function.ModuleName.IsEmpty())
    {
        QualifiedClassName = FULangConversionUtils::ULangStrToFString(Verse::FPackageName::RootModuleClassName);
    }
    const FString PackagePath = FString(Verse::Names::GetUPackagePath<TCHAR>(*PackageName));
    const FString FunctionAssetPath = PackagePath + TEXT(".") + QualifiedClassName;
    return FunctionAssetPath;
}
#endif

uLang::CUTF8String CreateBeautifiedString(const FunctionToCall& Function)
{
    uLang::CUTF8StringBuilder Builder;
    Builder.AppendFormat("(%s)%s", Function.VersePath.AsCString(), Function.Name.AsCString());
    if (!BuildArgumentsList(Builder, Function.Arguments))
    {
        Builder.Append("()");
    }
    for (int i = 0; i < Function.Effects.Num(); i++)
    {
        Builder.AppendFormat("<%s>", Function.Effects[i].AsCString());
    }
    Builder.AppendFormat(":%s", Function.ReturnType.AsCString());
    return Builder.ToStringView();
}

uLang::CUTF8String ToString(const FunctionToCall& Function)
{
    uLang::CUTF8StringBuilder Builder;
    Builder.AppendFormat("name: %s\n", Function.Name.AsCString());
    Builder.AppendFormat("file: %s\n", Function.VerseFilePath.AsCString());
    Builder.AppendFormat("package: %s\n", Function.PackageName.AsCString());
    if (Function.ModuleName.IsFilled())
    {
        Builder.AppendFormat("module: %s\n", Function.ModuleName.AsCString());
    }
    Builder.AppendFormat("verse path: %s\n", Function.VersePath.AsCString());
    if (Function.Doc.IsFilled())
    {
        Builder.AppendFormat("doc: %s\n", Function.Doc.AsCString());
    }    
    Builder.AppendFormat("function: %s\n", CreateBeautifiedString(Function).AsCString());
    return Builder.ToStringView();
}
}
