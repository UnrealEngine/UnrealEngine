// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "MetaHumanCharacterEditorPipelineSpecification.generated.h"

UCLASS()
class METAHUMANCHARACTERPALETTE_API UMetaHumanCharacterEditorPipelineSpecification : public UObject
{
	GENERATED_BODY()

public:
	// Having this on the editor specification allows pipelines to have editor-only types on their build input struct
	UPROPERTY()
	TObjectPtr<UScriptStruct> BuildInputStruct;
};
