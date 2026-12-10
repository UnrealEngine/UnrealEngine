// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WidgetBlueprintAnalysisExtensions.h"

#include "WidgetConnectionMapper.h"
#include "WidgetBlueprintAnalysisTypes.h"

namespace UE::WidgetAnalysis
{
namespace
{
	struct FRegisteredExtension
	{
		int32 Id = INDEX_NONE;
		FAnalysisExtension Extension;
	};

	struct FRegistry
	{
		TArray<FRegisteredExtension> Extensions;
		int32 NextId = 0;

		static FRegistry& Get()
		{
			static FRegistry Registry;
			return Registry;
		}
	};
}

FAnalysisExtensionHandle RegisterAnalysisExtension(FAnalysisExtension Extension)
{
	FRegistry& Registry = FRegistry::Get();
	const int32 Id = Registry.NextId++;
	Registry.Extensions.Add({ Id, MoveTemp(Extension) });
	return FAnalysisExtensionHandle{ Id };
}

void UnregisterAnalysisExtension(const FAnalysisExtensionHandle Handle)
{
	if (!Handle.IsValid())
	{
		return;
	}
	FRegistry::Get().Extensions.RemoveAll([Handle](const FRegisteredExtension& Entry) { return Entry.Id == Handle.Id; });
}

TArray<FWidgetConnectionEntry> MapConnections(const UWidgetBlueprint& WidgetBlueprint)
{
	return FWidgetConnectionMapper::MapConnections(&WidgetBlueprint);
}

namespace Private
{
	void ForEachAnalysisExtension(TFunctionRef<void(const FAnalysisExtension& Extension)> Visit)
	{
		for (const FRegisteredExtension& Entry : FRegistry::Get().Extensions)
		{
			Visit(Entry.Extension);
		}
	}
}
}
