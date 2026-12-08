// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"

namespace UE::VerseTestScript
{
struct FOptions
{
    TArray<FString> FrameworkModules;
    FString DefaultTestsPath;
    bool bUseAllHostPackages = false;
    bool bSupportsLargeAllocations = true;
};

AUTORTFM_DISABLE VERSETESTSCRIPTCORE_API size_t Run(int32 ArgC, TCHAR* ArgV[], const FOptions& Options);
} // namespace UE::VerseTestScript
