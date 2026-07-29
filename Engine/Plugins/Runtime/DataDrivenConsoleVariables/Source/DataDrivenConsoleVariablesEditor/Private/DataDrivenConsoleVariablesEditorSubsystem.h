// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataConsoleVariableAssetListener.h"
#include "EditorSubsystem.h"
#include "DataDrivenConsoleVariablesEditorSubsystem.generated.h"

struct FPropertyChangedEvent;

// Registers all data-driven CVars on editor startup and live-updates them as the assets are added, edited or removed.
// Only active in editor builds, in non-editor builds UDataDrivenConsoleVariablesRuntimeSubsystem is used.
UCLASS()
class UDataDrivenConsoleVariablesEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem interface
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem interface

private:
	// Re-register when a console variable asset is edited in the editor.
	void OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent);

	// Unregister when a console variable asset is deleted in the editor which does not raise an Asset Registry removal for the in-memory object.
	void OnInMemoryAssetDeleted(UObject* Object);

	FDataConsoleVariableAssetListener AssetListener;

	FDelegateHandle PropertyChangedHandle;
	FDelegateHandle InMemoryAssetDeletedHandle;
};
