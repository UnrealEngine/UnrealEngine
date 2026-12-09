// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityStreamingCellAsset.h"
#if WITH_EDITOR
#include "Entity.h"
#include "UObject/ObjectSaveContext.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityStreamingCellAsset)

UEntityStreamingCellAsset::UEntityStreamingCellAsset(const FObjectInitializer& ObjectInitializer)
: Super(ObjectInitializer)
{}

#if WITH_EDITOR
void UEntityStreamingCellAsset::PreSaveRoot(FObjectPreSaveRootContext ObjectSaveContext)
{
	Super::PreSaveRoot(ObjectSaveContext);

	for (UObject* Object : Entities)
	{
		if (verse::entity* Entity = Cast<verse::entity>(Object))
		{
			Entity->PreSaveFromRoot(ObjectSaveContext);
		}
	}
}

void UEntityStreamingCellAsset::PostSaveRoot(FObjectPostSaveRootContext ObjectSaveContext)
{
	Super::PostSaveRoot(ObjectSaveContext);

	for (UObject* Object : Entities)
	{
		if (verse::entity* Entity = Cast<verse::entity>(Object))
		{
			Entity->PostSaveFromRoot(ObjectSaveContext);
		}
	}
}
#endif
