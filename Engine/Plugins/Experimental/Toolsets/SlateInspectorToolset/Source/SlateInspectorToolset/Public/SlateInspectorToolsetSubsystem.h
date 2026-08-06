// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"

#include "SlateInspectorToolsetSubsystem.generated.h"

class FSubsystemCollectionBase;

UCLASS(MinimalAPI)
class USlateInspectorToolsetSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

	virtual void Deinitialize() override;

	/** Register or unregister the toolset at runtime. */
	void SetToolsetEnabled(bool bEnabled);

private:

	/** Forwarded from FSlateApplication::OnPostTick to drive observer updates. */
	void OnSlatePostTick(float DeltaTime);

	/** Purges refs to widgets destroyed when a PIE session ends, so stale refs fail fast. */
	void OnEndPIE(bool bIsSimulating);

	bool bToolsetRegistered = false;

	FDelegateHandle PostTickDelegateHandle;

	FDelegateHandle EndPIEDelegateHandle;

	FString RootObserverIdentifier;
};
