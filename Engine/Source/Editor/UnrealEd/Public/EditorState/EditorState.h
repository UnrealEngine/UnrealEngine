// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "Templates/SubclassOf.h"
#include "EditorState.generated.h"

/**
 * EditorState is a container that can capture the state of a given editor subsystem and restore it at a later time.
 * To capture/restore states, you must use the UEditorStateSubsystem subsystem rather than dealing with this class directly.
 * @see UEditorStateSubsystem
 */
UCLASS(MinimalAPI, Abstract)
class UEditorState : public UObject
{
	GENERATED_BODY()

public:
	/** Get the category under which this state's properties should be displayed. */
	UNREALED_API virtual FText GetCategoryText() const PURE_VIRTUAL(UEditorState::GetCategoryText, return FText::GetEmpty(); );
	
protected:
	/** Get a list of state types this editor state depends on. Dependent types will be restored after their dependencies. */
	virtual TArray<TSubclassOf<UEditorState>> GetDependencies() const { return {}; }

	/** Capture the state of the editor. Must be subclassed. */
	virtual bool CaptureState() PURE_VIRTUAL(UEditorState::CaptureState, return false; );

	/** Restore the state of the editor. Must be subclassed. */
	virtual bool RestoreState() const PURE_VIRTUAL(UEditorState::RestoreState, return false; );

private:
	/** Prevent access to UObject::GetWorld() as it's not relevant for this class and is error prone. */
	virtual class UWorld* GetWorld() const override final 
	{
		return nullptr;
	}

	friend class UEditorStateSubsystem;
};
