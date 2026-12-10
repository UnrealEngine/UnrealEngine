// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"

namespace UE::VerseTestScript
{
struct FOptions
{
    TArray<FString> FrameworkModules;
    TFunction<FString()> GetDefaultTestsPath;
    bool bUseAllHostPackages = false;
    bool bSupportsLargeAllocations = true;
};

AUTORTFM_DISABLE VERSETESTSCRIPTCORE_API size_t Run(int32 ArgC, TCHAR* ArgV[], const FOptions& Options);
} // namespace UE::VerseTestScript
