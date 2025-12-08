// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

namespace UE::SandboxedEditing
{
class FSandboxSystemModel;

/** Information about the active sandbox. */
class FActiveSandboxDetailsViewModel : public FNoncopyable
{
public:
	
	explicit FActiveSandboxDetailsViewModel(const TSharedRef<FSandboxSystemModel>& InModel);
	
	/** @return Whether currently in an active sandbox */
	bool HasActiveSandbox() const;
	
	/** Leaves the active sandbox. */
	void LeaveSandbox();
	/** @return Whether the sandbox can be left */
	bool CanLeaveSandbox(FText* OutReason = nullptr) const; 
	
	/** @return Name of the active sandbox. */
	FString GetSandboxName() const;
	/** @return Path to active sandbox root. */
	FString GetSandboxPath() const;

private:
	
	/** The model used to interact with the sandbox system. */
	const TSharedRef<FSandboxSystemModel> Model;
};
}

