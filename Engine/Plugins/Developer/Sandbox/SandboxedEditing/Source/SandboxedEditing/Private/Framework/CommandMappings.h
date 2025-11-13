// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

class FUICommandList;

namespace UE::SandboxedEditing
{
class FSandboxSystemViewModel;
	
/** Handles all commands for our app. Has the FUICommandList and binds all commands. */
class FCommandMappings : public FNoncopyable
{
public:
	
	explicit FCommandMappings(const TSharedRef<FSandboxSystemViewModel>& InSandboxViewModel);
	~FCommandMappings();

	const TSharedRef<FUICommandList>& GetCommandList() const { return CommandList; }

private: 

	/** Required to handle the commands. */
	const TSharedRef<FSandboxSystemViewModel> SandboxViewModel;
	
	/** Holds our command bindings */
	const TSharedRef<FUICommandList> CommandList;
	
	void HandleLeaveSandbox();
	void HandlePersistAll();
	void HandleDiscardAll();
};
}

