// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFGameFeatureOps.h"

#include "E2E/MTFOpMacros.h"

#include "GameFeatureTypes.h"
#include "GameFeaturesSubsystem.h"

namespace
{
	void CollectGameFeatures(FMTFListGameFeaturesResult& OutResult)
	{
		UGameFeaturesSubsystem& Subsystem = UGameFeaturesSubsystem::Get();

		Subsystem.ForEachGameFeature([&OutResult](FGameFeatureInfo&& Info)
		{
			FMTFGameFeaturePluginInfo Entry;

			Entry.PluginName = MoveTemp(Info.Name);
			Entry.PluginURL = MoveTemp(Info.URL);
			Entry.StateName = FName(*UE::GameFeatures::ToString(Info.CurrentState));
			Entry.bLoadedAsBuiltIn = Info.bLoadedAsBuiltIn;

			OutResult.Plugins.Add(MoveTemp(Entry));
		});
	}
}

MTF_DEFINE_SERVER_OPERATION(UMTFGameFeatureServerOps, FMTFListGameFeaturesResult, ListGameFeatures)

FMTFListGameFeaturesResult UMTFGameFeatureServerOps::ListGameFeatures_Impl()
{
	FMTFListGameFeaturesResult Result;
	CollectGameFeatures(Result);
	return Result;
}

MTF_DEFINE_CLIENT_OPERATION(UMTFGameFeatureClientOps, FMTFListGameFeaturesResult, ListGameFeatures)

FMTFListGameFeaturesResult UMTFGameFeatureClientOps::ListGameFeatures_Impl()
{
	FMTFListGameFeaturesResult Result;
	CollectGameFeatures(Result);
	return Result;
}
