// Copyright Epic Games, Inc. All Rights Reserved.

#include "WorldPartition/WorldPartitionSettings.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UObject/SoftObjectPath.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WorldPartitionSettings)

UWorldPartitionSettings::UWorldPartitionSettings(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{}

#if WITH_EDITOR
UWorldPartitionSettings::EDLCookFilterCommandLineLoader::EDLCookFilterCommandLineLoader()
{
	// First parse EDL filters passed through commandline like -EDLCookFilters=Value1+Value2+Value3
	FString SwitchValue;
	if (FParse::Value(FCommandLine::Get(), TEXT("-EDLCookFilters="), SwitchValue))
	{
		TArray<FString> Tokens;
		SwitchValue.ParseIntoArray(Tokens, TEXT("+"));
		for (const FString& Filter : Tokens)
		{
			FTopLevelAssetPath Path;
			if (Path.TrySetPath(Filter))
			{
				EDLFilters.Add(Path);
			}
		}
	}

	// Second parse generators filters passed through commandline like -EDLFilterGenerator=Value1+Value2+Value3
	// These restrict if the generator should be cooked more than once. When specified the generator will not be saved again.
	FString EDLFilterGeneratorString;
	if (FParse::Value(FCommandLine::Get(), TEXT("-EDLFilterGenerator="), EDLFilterGeneratorString))
	{
		TArray<FString> Tokens;
		EDLFilterGeneratorString.ParseIntoArray(Tokens, TEXT("+"));
		for (const FString& Filter : Tokens)
		{
			EDLGeneratorFilters.Add(FName(Filter));
		}
	}

	// Then append filters found in config, e.g. in [Base/Default/etc.]Engine.ini
	// [/Script/Engine.WorldPartitionSettings]
	// +EDLCookFilters=/MyGFP/DataLayer/MyEDL.MyEDL
	for (const TSoftObjectPtr<UExternalDataLayerAsset>& EDL : GetDefault<UWorldPartitionSettings>()->EDLCookFilters)
	{
		FSoftObjectPath Path = EDL.ToSoftObjectPath();
		if (Path.IsValid())
		{
			EDLFilters.Add(Path.GetAssetPath());
		}
	}
}

const UWorldPartitionSettings::EDLCookFilterCommandLineLoader& UWorldPartitionSettings::GetEDLCookFilterLoader()
{
	static UWorldPartitionSettings::EDLCookFilterCommandLineLoader Loader;
	return Loader;
}

const TSet<FTopLevelAssetPath>& UWorldPartitionSettings::GetEDLCookFilters()
{
	return GetEDLCookFilterLoader().EDLFilters;
}

const bool UWorldPartitionSettings::ShouldCookEDLGenerator(const UPackage* Generator)
{
	if (!UWorldPartitionSettings::GetEDLCookFilters().IsEmpty())
	{
		return false;
	}

	return !GetEDLCookFilterLoader().EDLGeneratorFilters.Contains(Generator->GetFName());
}

#endif // #if WITH_EDITOR
