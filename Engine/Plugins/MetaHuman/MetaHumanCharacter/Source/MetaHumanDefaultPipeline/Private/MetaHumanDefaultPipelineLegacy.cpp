// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDefaultPipelineLegacy.h"

#include "GameFramework/Actor.h"

#if WITH_EDITOR
void UMetaHumanDefaultPipelineLegacy::SetDefaultEditorPipeline()
{
	EditorPipeline = nullptr;

	const TSoftClassPtr<UMetaHumanCharacterEditorPipeline> SoftEditorPipelineClass(FSoftObjectPath(TEXT("/Script/MetaHumanDefaultEditorPipeline.MetaHumanDefaultEditorPipelineLegacy")));
	const TSubclassOf<UMetaHumanCharacterEditorPipeline> EditorPipelineClass(SoftEditorPipelineClass.Get());
	if (EditorPipelineClass)
	{
		EditorPipeline = NewObject<UMetaHumanCharacterEditorPipeline>(this, EditorPipelineClass);
	}
}

const UMetaHumanCharacterEditorPipeline* UMetaHumanDefaultPipelineLegacy::GetEditorPipeline() const
{
	return EditorPipeline;
}
#endif // WITH_EDITOR

TSubclassOf<AActor> UMetaHumanDefaultPipelineLegacy::GetActorClass() const
{
	return AActor::StaticClass();
}
