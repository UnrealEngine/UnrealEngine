// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDefaultPipelineDCC.h"

#if WITH_EDITOR
#include "MetaHumanCollectionEditorPipeline.h"

void UMetaHumanDefaultPipelineDCC::SetDefaultEditorPipeline()
{
	EditorPipeline = nullptr;

	const TSoftClassPtr<UMetaHumanCollectionEditorPipeline> SoftEditorPipelineClass(FSoftObjectPath(TEXT("/Script/MetaHumanDefaultEditorPipeline.MetaHumanDefaultEditorPipelineDCC")));
	const TSubclassOf<UMetaHumanCollectionEditorPipeline> EditorPipelineClass(SoftEditorPipelineClass.Get());
	if (EditorPipelineClass)
	{
		EditorPipeline = NewObject<UMetaHumanCollectionEditorPipeline>(this, EditorPipelineClass);
	}
}

const UMetaHumanCollectionEditorPipeline* UMetaHumanDefaultPipelineDCC::GetEditorPipeline() const
{
	return EditorPipeline;
}
#endif // WITH_EDITOR


constexpr FStringView DefaultDCCPipeline = TEXTVIEW("/Script/MetaHumanDefaultEditorPipeline.UMetaHumanDefaultPipelineDCC");

void UMetaHumanDefaultPipelineDCC::PostInitProperties()
{
	Super::PostInitProperties();

#if WITH_EDITOR
	// Replace which classes are allowed to be selected for the default Editor UEFN pipeline
	if (FProperty* EditorPipelineProperty = GetClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(ThisClass, EditorPipeline)))
	{
		EditorPipelineProperty->SetMetaData(TEXT("AllowedClasses"), FString{ DefaultDCCPipeline });
	}
#endif
}

TNotNull<const UMetaHumanCharacterPipelineSpecification*> UMetaHumanDefaultPipelineDCC::GetSpecification() const
{
	return NewObject<UMetaHumanCharacterPipelineSpecification>();
}
