// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SymbolHelper.h"

#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ConfigContext.h"

namespace TraceServices
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// FSymbolHelper
////////////////////////////////////////////////////////////////////////////////////////////////////

void FSymbolHelper::GetSymbolSearchPaths(const FLogCategoryAlias& LogCategory, TArray<FString>& OutSearchPaths)
{
	GetPathsFromEnvVars(LogCategory, OutSearchPaths);
	GetPathsFromSettings(LogCategory, OutSearchPaths);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FSymbolHelper::MatchBuildId(TConstArrayView<uint8> ImageId, TConstArrayView<uint8> BuildId)
{
	if (BuildId.IsEmpty() || !ImageId.ContainsByPredicate([](uint8 Byte) { return Byte != 0; }))
	{
		return true;
	}

	const int32 CompareSize = FMath::Min(ImageId.Num(), BuildId.Num());
	if (FMemory::Memcmp(ImageId.GetData(), BuildId.GetData(), CompareSize) != 0)
	{
		return false;
	}

	for (uint8 Byte : ImageId.RightChop(CompareSize))
	{
		if (Byte != 0)
		{
			return false;
		}
	}
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FSymbolHelper::GetPathsFromEnvVars(const FLogCategoryAlias& LogCategory, TArray<FString>& OutSearchPaths)
{
	auto SplitEnvPaths = [](FStringView EnvVariable, TArray<FString>& OutList)
		{
			FString SymbolPathPart, SymbolPathRemainder(EnvVariable);
			while (SymbolPathRemainder.Split(TEXT(";"), &SymbolPathPart, &SymbolPathRemainder))
			{
				SymbolPathPart.TrimQuotesInline();
				if (!SymbolPathPart.IsEmpty())
				{
					OutList.Emplace(SymbolPathPart);
				}
			}
			SymbolPathRemainder.TrimQuotesInline();
			if (!SymbolPathRemainder.IsEmpty())
			{
				OutList.Emplace(SymbolPathRemainder);
			}
		};

	const FString InsightsSymbolPath = FPlatformMisc::GetEnvironmentVariable(TEXT("UE_INSIGHTS_SYMBOL_PATH"));
	UE_LOGF_REF(LogCategory, Log, "UE_INSIGHTS_SYMBOL_PATH: %ls", InsightsSymbolPath.IsEmpty() ? TEXT("not set") : *InsightsSymbolPath);
	SplitEnvPaths(InsightsSymbolPath, OutSearchPaths);

#if PLATFORM_WINDOWS
	const FString NTSymbolPath = FPlatformMisc::GetEnvironmentVariable(TEXT("_NT_SYMBOL_PATH"));
	UE_LOGF_REF(LogCategory, Log, "_NT_SYMBOL_PATH: %ls", NTSymbolPath.IsEmpty() ? TEXT("not set") : *NTSymbolPath);
	SplitEnvPaths(NTSymbolPath, OutSearchPaths);
#endif
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FSymbolHelper::GetPathsFromSettings(const FLogCategoryAlias& LogCategory, TArray<FString>& OutSearchPaths)
{
	FString SettingsIni;
	TArray<FString> SymbolSearchPaths;

	if (FConfigContext::ReadIntoGConfig().Load(TEXT("UnrealInsightsSettings"), SettingsIni))
	{
		GConfig->GetArray(TEXT("Insights"), TEXT("SymbolSearchPaths"), SymbolSearchPaths, SettingsIni);
	}

#if !NO_LOGGING
	if (SymbolSearchPaths.IsEmpty())
	{
		UE_LOGF_REF(LogCategory, Log, "SymbolSearchPaths not set in the UnrealInsightsSettings.ini file.");
	}
	else
	{
		for (const FString& Path : SymbolSearchPaths)
		{
			UE_LOGF_REF(LogCategory, Log, "+SymbolSearchPaths=%ls", *Path);
		}
	}
#endif

	OutSearchPaths += SymbolSearchPaths;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace TraceServices
