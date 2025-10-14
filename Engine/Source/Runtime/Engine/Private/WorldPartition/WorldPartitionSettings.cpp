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

const TSet<FTopLevelAssetPath>& UWorldPartitionSettings::GetEDLCookFilters()
{
	// Caches the current EDL cooking filters from the commandline and config
	struct EDLCookFilterCommandLineLoader
	{
		EDLCookFilterCommandLineLoader()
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
						Filters.Add(Path);
					}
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
					Filters.Add(Path.GetAssetPath());
				}
			}
		}

		TSet<FTopLevelAssetPath> Filters;
	};

	static EDLCookFilterCommandLineLoader Loader;
	return Loader.Filters;
}

#endif // #if WITH_EDITOR
