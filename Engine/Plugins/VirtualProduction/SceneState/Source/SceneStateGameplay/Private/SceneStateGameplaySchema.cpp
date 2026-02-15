// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneStateGameplaySchema.h"
#include "GameFramework/Actor.h"

#if WITH_EDITOR
#include "SceneStateUtils.h"
#include "Tasks/SceneStateTask.h"
#include "Tasks/SceneStateTaskMetadata.h"
#endif

#if WITH_EDITOR
bool USceneStateGameplaySchema::OnIsTaskStructAllowed(TSubScriptStructOf<FSceneStateTask> InTaskStruct) const
{
	constexpr bool bIncludeSuperStructs = true;
	return UE::SceneState::Editor::StructHasMetaData(InTaskStruct, UE::SceneState::Editor::MD_CoreTask, bIncludeSuperStructs);
}
#endif

TSubclassOf<UObject> USceneStateGameplaySchema::OnGetContextObjectClass() const
{
	return AActor::StaticClass();
}
