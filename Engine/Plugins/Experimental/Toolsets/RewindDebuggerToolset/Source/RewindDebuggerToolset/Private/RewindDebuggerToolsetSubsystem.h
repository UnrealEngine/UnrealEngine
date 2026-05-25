// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"

#include "RewindDebuggerToolsetSubsystem.generated.h"

class FSubsystemCollectionBase;

/**
 * Registers the RewindDebuggerToolset with UToolsetRegistry. The registration can be toggled at
 * runtime via the `RewindDebuggerToolset.Enable` console variable.
 */
UCLASS(MinimalAPI)
class URewindDebuggerToolsetSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

	virtual void Deinitialize() override;

	/** Register or unregister the toolset at runtime. */
	void SetToolsetEnabled(bool bEnabled);

private:

	bool bToolsetRegistered = false;
};
