// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterTestPipeline.h"

#include "MetaHumanCharacterEditorPipeline.h"

void UMetaHumanCharacterTestPipeline::SetSpecification(UMetaHumanCharacterPipelineSpecification* InSpecification)
{
	Specification = InSpecification;
}

#if WITH_EDITOR
void UMetaHumanCharacterTestPipeline::SetDefaultEditorPipeline()
{
	EditorPipeline = nullptr;

	const TSoftClassPtr<UMetaHumanCharacterEditorPipeline> SoftEditorPipelineClass(FSoftObjectPath(TEXT("/Script/MetaHumanCharacterPaletteEditor.MetaHumanCharacterTestEditorPipeline")));
	const TSubclassOf<UMetaHumanCharacterEditorPipeline> EditorPipelineClass(SoftEditorPipelineClass.Get());
	if (EditorPipelineClass)
	{
		EditorPipeline = NewObject<UMetaHumanCharacterEditorPipeline>(this, EditorPipelineClass);
	}
}

const UMetaHumanCharacterEditorPipeline* UMetaHumanCharacterTestPipeline::GetEditorPipeline() const
{
	return EditorPipeline;
}
#endif // WITH_EDITOR

TObjectPtr<const UMetaHumanCharacterPipelineSpecification> UMetaHumanCharacterTestPipeline::GetSpecification() const
{
	return Specification;
}

void UMetaHumanCharacterTestPipeline::AssembleCharacterInstance(UMetaHumanCharacterInstance* CharacterInstance, const FOnAssemblyComplete& OnComplete) const
{
	unimplemented();
}

UScriptStruct* UMetaHumanCharacterTestPipeline::GetAssemblyOutputStruct() const
{
	return FMetaHumanCharacterTestAssemblyOutput::StaticStruct();
}

TSubclassOf<AActor> UMetaHumanCharacterTestPipeline::GetActorClass() const
{
	unimplemented();
	return nullptr;
}
