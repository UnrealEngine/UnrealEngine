// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorState/WorldEditorState.h"
#include "ActorEditorContextEditorState.generated.h"

class AActor;

UCLASS(MinimalAPI)
class UActorEditorContextEditorState : public UWorldDependantEditorState
{
	GENERATED_UCLASS_BODY()

public:
	//~ Begin UEditorState Interface
	virtual FText GetCategoryText() const override;

protected:
	virtual FOperationResult CaptureState() override;
	virtual FOperationResult RestoreState() const override;
	//~ End UEditorState Interface

	//~ Begin UObject Interface
	virtual void PostInitProperties() override;
	virtual void PostDuplicate(bool bDuplicateForPIE) override;
	//~ End UObject Interface

	// Actor used to store the editor context, will be used to restore context when loading the bookmark.
	UPROPERTY(DuplicateTransient)
	TObjectPtr<AActor> ActorEditorContext;

	UPROPERTY(EditAnywhere, Category = ActorEditorContext)
	bool bApplyActorEditorContextOnLoad;
};
