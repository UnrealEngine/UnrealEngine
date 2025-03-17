// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDefaultPipeline.h"

#if WITH_EDITOR
void UMetaHumanDefaultPipeline::SetDefaultEditorPipeline()
{
	EditorPipeline = nullptr;

	const TSoftClassPtr<UMetaHumanCharacterEditorPipeline> SoftEditorPipelineClass(FSoftObjectPath(TEXT("/Script/MetaHumanDefaultEditorPipeline.MetaHumanDefaultEditorPipeline")));
	const TSubclassOf<UMetaHumanCharacterEditorPipeline> EditorPipelineClass(SoftEditorPipelineClass.Get());
	if (EditorPipelineClass)
	{
		EditorPipeline = NewObject<UMetaHumanCharacterEditorPipeline>(this, EditorPipelineClass);
	}
}

const UMetaHumanCharacterEditorPipeline* UMetaHumanDefaultPipeline::GetEditorPipeline() const
{
	return EditorPipeline;
}
#endif // WITH_EDITOR

TSubclassOf<AActor> UMetaHumanDefaultPipeline::GetActorClass() const
{
	return ActorClass;
}
