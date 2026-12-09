// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Streaming/Entity/EntityInitializerIncremental.h"
#include "EntityStreamingLog.h"

FEntityInitializerIncremental::FEntityInitializerIncremental(const FParams& InParams, TArray<TNotNull<verse::entity*>>& InEntities)
	: IEntityInitializer(InParams)
	, Entities(InEntities)
	, EntityIndex(0)
{}

bool FEntityInitializerIncremental::Update(const UE::FTimeout& InTimeout)
{
	while (!InTimeout.IsExpired() && Entities.IsValidIndex(EntityIndex))
	{
		TNotNull<verse::entity*> Entity = Entities[EntityIndex++];
		TNotNull<verse::entity*> ParentEntity = CastChecked<verse::entity>(Entity->GetOuter());

		switch (Params.Mode)
		{
			case EMode::Initialize:
			{
				UE_LOGF(LogEntityStreaming, Verbose, "Incrementally initializing '%ls'", *Entity->GetPathName());
				ParentEntity->AddEntitiesNative(MakeArrayView(&Entity, 1));
				break;
			}

			case EMode::Uninitialize:
			{
				UE_LOGF(LogEntityStreaming, Verbose, "Incrementally uninitializing '%ls'", *Entity->GetPathName());
				ParentEntity->RemoveEntitiesNative(MakeArrayView(&Entity, 1));
				break;
			}
		}
	}

	return !Entities.IsValidIndex(EntityIndex);
}