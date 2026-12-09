// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Streaming/Entity/EntityInitializerImmediate.h"

FEntityInitializerImmediate::FEntityInitializerImmediate(const FParams& InParams, TArray<TNotNull<verse::entity*>>& InEntities)
	: IEntityInitializer(InParams)
	, Entities(InEntities)
{}

bool FEntityInitializerImmediate::Update(const UE::FTimeout& InTimeout)
{
	TMap<TNotNull<verse::entity*>, TArray<TNotNull<verse::entity*>>> EntitiesToInit;
	for (verse::entity* Entity : Entities)
	{
		EntitiesToInit.FindOrAdd(CastChecked<verse::entity>(Entity->GetOuter())).Add(Entity);
	}

	switch (Params.Mode)
	{
		case EMode::Initialize:
		{
			for (TPair<TNotNull<verse::entity*>, TArray<TNotNull<verse::entity*>>>& EntityPair : EntitiesToInit)
			{
				EntityPair.Key->AddEntitiesNative(EntityPair.Value);
			}
			break;
		}

		case EMode::Uninitialize:
		{
			for (TPair<TNotNull<verse::entity*>, TArray<TNotNull<verse::entity*>>>& EntityPair : EntitiesToInit)
			{
				EntityPair.Key->RemoveEntitiesNative(EntityPair.Value);
			}
			break;
		}
	}

	return true;
}