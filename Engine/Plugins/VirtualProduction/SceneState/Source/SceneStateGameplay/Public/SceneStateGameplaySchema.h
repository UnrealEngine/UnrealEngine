// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneStateSchema.h"
#include "Templates/SubclassOf.h"
#include "SceneStateGameplaySchema.generated.h"

#define UE_API SCENESTATEGAMEPLAY_API

/** Schema for scene states played via the Scene State Component / Actor context */
UCLASS(MinimalAPI)
class USceneStateGameplaySchema : public USceneStateSchema
{
	GENERATED_BODY()

protected:
	//~ Begin USceneStateSchema
#if WITH_EDITOR
	UE_API virtual bool OnIsTaskStructAllowed(TSubScriptStructOf<FSceneStateTask> InTaskStruct) const override;
#endif
	UE_API virtual TSubclassOf<UObject> OnGetContextObjectClass() const override;
	//~ End USceneStateSchema
};

#undef UE_API
