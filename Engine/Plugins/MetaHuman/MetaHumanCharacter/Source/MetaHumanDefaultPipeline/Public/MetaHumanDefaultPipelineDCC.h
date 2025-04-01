// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCollectionPipeline.h"

#include "MetaHumanDefaultPipelineDCC.generated.h"

class UMetaHumanCharacterEditorPipeline;

/**
 * 
 */
UCLASS(Abstract, Blueprintable, EditInlineNew)
class METAHUMANDEFAULTPIPELINE_API UMetaHumanDefaultPipelineDCC : public UMetaHumanCollectionPipeline
{
	GENERATED_BODY()

	//~Begin UObject interface
	virtual void PostInitProperties() override;
	//~End UObject interface

public:
#if WITH_EDITOR
	virtual void SetDefaultEditorPipeline() override;
	virtual const UMetaHumanCollectionEditorPipeline* GetEditorPipeline() const;
#endif

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, NoClear, Instanced, Category = "Character", meta = (FullyExpand, AllowedClasses = "/Script/MetaHumanDefaultEditorPipeline.MetaHumanDefaultEditorPipelineDCC"))
	TObjectPtr<UMetaHumanCollectionEditorPipeline> EditorPipeline;
#endif

};
