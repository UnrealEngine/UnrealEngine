// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDefaultPipelineUEFN.h"

constexpr FStringView DefaultUEFNPipeline = TEXTVIEW("/Script/MetaHumanDefaultEditorPipeline.MetaHumanDefaultEditorPipelineUEFN");

void UMetaHumanDefaultPipelineUEFN::PostInitProperties()
{
	Super::PostInitProperties();

#if WITH_EDITOR
	// Replace which classes are allowed to be selected for the default Editor UEFN pipeline
	if (FProperty* EditorPipelineProperty = GetClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(ThisClass, EditorPipeline)))
	{
		EditorPipelineProperty->SetMetaData(TEXT("AllowedClasses"), FString{ DefaultUEFNPipeline });
	}
#endif

}

#if WITH_EDITOR

void UMetaHumanDefaultPipelineUEFN::SetDefaultEditorPipeline()
{
	EditorPipeline = nullptr;

	const TSoftClassPtr<UMetaHumanCharacterEditorPipeline> SoftEditorPipelineClass{ FSoftObjectPath(DefaultUEFNPipeline) };

	const TSubclassOf<UMetaHumanCharacterEditorPipeline> EditorPipelineClass(SoftEditorPipelineClass.Get());
	if (EditorPipelineClass)
	{
		EditorPipeline = NewObject<UMetaHumanCharacterEditorPipeline>(this, EditorPipelineClass);
	}
}

#endif