// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Templates/UnrealTemplate.h"

template<typename OptionalType> struct TOptional;

namespace UE::SandboxedEditing
{
struct FCreateSandboxArgs;
struct FSandboxItem;
	
/**
 * View model for creating, loading, and querying the active sandbox.
 * 
 * Bridges the sandbox system without exposing it directly.
 * Members added here should have direct corresponding UI elements.
 */
class FSandboxSystemViewModel : public FNoncopyable
{
public:

	/** Creates a new sandbox with the given name. */
	bool CreateNewSandbox(const FCreateSandboxArgs& InArgs);
	/** @return Whether it is valid to call CreateNewSandbox. */
	bool CanCreateNewSandbox(const FString& InName, FText* Reason = nullptr);

	/** Loads the specified sandbox. */
	bool LoadSandbox(const FString& InRootDirectory);
	/** @return Whether the user can join this sandbox (i.e. not yet in this sandbox) */
	bool CanLoadSandbox(const FString& InRootDirectory);
	/** @return Whether this is the active sandbox. */
	bool IsActiveSandbox(const FString& InRootDirectory) const;

	/** Leaves the current sandbox. */
	void LeaveSandbox() const;
	/** @return Whether the sandbox can be left (false if there is no active one). */
	bool CanLeaveSandbox() const;

	/** Persists all changes */
	void PersistAllChanges() const;
	/** @return Whether all changes can be persisted */
	bool CanPersistAllChanges() const;

	/** Discards all changes */
	void DiscardAllChanges() const;
	/** @return Whether all changes can be discarded */
	bool CanDiscardAllChanges() const; 

	/** @return Name of the currently active sandbox. Empty if none active. */
	FString GetActiveSandboxName() const;

	/** @return Whether there is an active sandbox */
	bool HasActiveSandbox() const;

	/** @return The sandboxes we know of. */
	TArray<FSandboxItem> GetKnownSandboxes() const;
};
}

