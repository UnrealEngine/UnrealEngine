// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "uLang/Common/Text/UTF8String.h"

#include "uLang/Common/Containers/Array.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"

namespace CmdRunner {

struct FunctionToCall
{
    uLang::CUTF8String Name;
    uLang::CUTF8String Doc;
    uLang::CUTF8String ModuleName;
    uLang::CUTF8String PackageName;
    uLang::CUTF8String VersePath;
    uLang::TArray<uLang::CUTF8String> Arguments;
    uLang::TArray<uLang::CUTF8String> Effects;
    uLang::CUTF8String ReturnType;
    uLang::CUTF8String VerseFilePath;
};

// Correct this once you modify CFunction::GetDecoratedName from uLang\Semantics\SemanticFunction.cpp
template <typename T> bool BuildArgumentsList(uLang::CUTF8StringBuilder& Builder, const T& Arguments)
{
    if (Arguments.Num() > 0)
    {
        Builder.Append("(");
        for (int i = 0; i < Arguments.Num(); i++)
        {
            Builder.Append(":").Append(Arguments[i]);
            Builder.Append(i == Arguments.Num() - 1 ? ")" : ",");
        }
    }
    return Arguments.Num() > 0;
}

uLang::CUTF8String CreateDecoratedString(const FunctionToCall& Function);
FString GetFunctionAssetPath(const FunctionToCall& Function);
uLang::CUTF8String CreateBeautifiedString(const FunctionToCall& Function);
uLang::CUTF8String ToString(const FunctionToCall& Function);
}
