// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassNetEditorHelpers.h"
#include "Iris/ReplicationSystem/Prioritization/NetObjectPrioritizer.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassNetEditorHelpers)

TArray<FString> UMassNetEditorHelpers::GetMassPrioritizerProfiles()
{
	TArray<FString> Result;
	Result.Add(TEXT("None"));

	if (GConfig == nullptr)
	{
		return Result;
	}

	// Resolve each NetObjectPrioritizerDefinitions entry's ConfigClassName and accept the
	// profile when the resolved UNetObjectPrioritizerConfig subclass carries the UCLASS meta
	// tag `MassEntityProfile`. MassIrisReplication's four built-in configs
	// (UMassEntity{Default,VIP,NoLimit,CountLimited}PrioritizerConfig) declare the meta;
	// project-side configs opt in via the same meta tag.
	//
	// NetObjectPrioritizerDefinitions entries are repeated lines under
	// [/Script/IrisCore.NetObjectPrioritizerDefinitions] of the form
	//   +NetObjectPrioritizerDefinitions=(PrioritizerName=Foo, ClassName=..., ConfigClassName=/Script/Module.ConfigClass)
	// GConfig::GetArray returns the parenthesised RHS for each entry.
	static const TCHAR* SectionName = TEXT("/Script/IrisCore.NetObjectPrioritizerDefinitions");
	static const TCHAR* KeyName     = TEXT("NetObjectPrioritizerDefinitions");

	TArray<FString> Entries;
	GConfig->GetArray(SectionName, KeyName, Entries, GEngineIni);

	for (const FString& Entry : Entries)
	{
		FString Name;
		FString ConfigClassPath;
		if (!FParse::Value(*Entry, TEXT("PrioritizerName="), Name)
			|| !FParse::Value(*Entry, TEXT("ConfigClassName="), ConfigClassPath)
			|| ConfigClassPath.IsEmpty())
		{
			continue;
		}

		// Use StaticLoadClass(UNetObjectPrioritizerConfig::StaticClass(), ...) to match Iris's
		// own resolver in NetObjectPrioritizerDefinitions.cpp:47. LOAD_Quiet so a missing
		// project-side class doesn't spam the log - it just gets skipped from the dropdown.
		const UClass* ConfigClass = StaticLoadClass(UNetObjectPrioritizerConfig::StaticClass()
			, nullptr, *ConfigClassPath, nullptr, LOAD_Quiet);
		if (ConfigClass == nullptr)
		{
			continue;
		}

#if WITH_EDITOR
		if (ConfigClass->HasMetaData(TEXT("MassEntityProfile")))
		{
			Result.AddUnique(Name);
		}
#endif
	}

	return Result;
}
