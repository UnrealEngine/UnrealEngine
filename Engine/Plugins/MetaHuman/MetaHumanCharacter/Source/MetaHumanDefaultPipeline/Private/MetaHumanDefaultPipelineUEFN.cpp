// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDefaultPipelineUEFN.h"

#include "MetaHumanCollectionEditorPipeline.h"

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

	const TSoftClassPtr<UMetaHumanCollectionEditorPipeline> SoftEditorPipelineClass{ FSoftObjectPath(DefaultUEFNPipeline) };

	const TSubclassOf<UMetaHumanCollectionEditorPipeline> EditorPipelineClass(SoftEditorPipelineClass.Get());
	if (EditorPipelineClass)
	{
		EditorPipeline = NewObject<UMetaHumanCollectionEditorPipeline>(this, EditorPipelineClass);
	}
}

#endif

void UMetaHumanDefaultPipelineUEFN::SetUEFNProjectFile(const FString& InFilePath)
{
	UefnProjectFilePath.FilePath = InFilePath;
}

FString UMetaHumanDefaultPipelineUEFN::GetUEFNProjectFile() const
{
	return UefnProjectFilePath.FilePath;
}