// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Streaming/EntityStreamingContainerInterface.h"
#include "Math/StaticSpatialIndex.h"
#include "ProfilingDebugging/ScopedTimers.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Engine/LevelStreaming.h"
#include "LevelUtils.h"
#include "Entity.h"

namespace UE::EntityStreaming::Config
{
#if UE_ENABLE_DEBUG_DRAWING
	bool DebugDraw = false;
	static FAutoConsoleCommand CVarDebugDraw(
		TEXT("Entity.Streaming.ToggleDebugDraw"),
		TEXT("Toggles debug display of streamed entities."),
		FConsoleCommandDelegate::CreateLambda([]{ DebugDraw ^= 1; }));
#endif // UE_ENABLE_DEBUG_DRAWING
};

void IEntityStreamingContainerInterface::AddReferencedObjects(FReferenceCollector& Collector)
{
#if WITH_EDITOR
	Collector.AddReferencedObjects(Entities);
#endif // WITH_EDITOR
}

TArray<TObjectPtr<UObject>>& FEntityOwnedEntitiesAccess::Get(TNotNull<verse::entity*> InEntity)
{
	return InEntity->OwnedEntities;
}

IEntityStreamingContainerInterface::IEntityStreamingContainerInterface(UEntityStreamingAssetUserData* InEntityStreamingAssetUserData)
	: Level(InEntityStreamingAssetUserData->GetTypedOuter<ULevel>())
	, EntityStreamingAssetUserData(InEntityStreamingAssetUserData)
{
	if (const ULevelStreaming* LevelStreaming = FLevelUtils::FindStreamingLevel(Level))
	{
		if (!LevelStreaming->LevelTransform.Equals(FTransform::Identity))
		{
			WorldToLocal = LevelStreaming->LevelTransform.Inverse();
		}
	}
}

void IEntityStreamingContainerInterface::GetSpatialDesc(FSpatialDesc& OutSpatialDesc) const
{
	OutSpatialDesc.LocalBounds = LocalBounds;
	OutSpatialDesc.LocalToWorld = WorldToLocal.Inverse();
}

bool IEntityStreamingContainerInterface::IsActive() const
{
	return EntityStreamingAssetUserData->IsActive();
}

void IEntityStreamingContainerInterface::UpdateStreaming(const FUpdateStreamingStateContext& InContext)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(GatherStreamingContexts);

	LocalStreamContexts.Empty(InContext.StreamContexts.Num());
	for (const FStreamContext& StreamContext : InContext.StreamContexts)
	{
		LocalStreamContexts.Add(
		{
			.Location = WorldToLocal.TransformPosition(StreamContext.Location),
			.Rotation = WorldToLocal.TransformRotation(StreamContext.Rotation.Quaternion()).Rotator(),
			.Velocity = StreamContext.Velocity,
			.Radius = StreamContext.Radius,
			.bInit = StreamContext.bInit
		});
	}
}