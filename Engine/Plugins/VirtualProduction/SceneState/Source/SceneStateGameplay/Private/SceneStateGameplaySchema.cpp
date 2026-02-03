// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneStateGameplaySchema.h"
#include "GameFramework/Actor.h"

TSubclassOf<UObject> USceneStateGameplaySchema::OnGetContextObjectClass() const
{
	return AActor::StaticClass();
}
