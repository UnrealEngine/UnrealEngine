// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CommandMappings.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "ViewModels/SandboxSystemViewModel.h"

namespace UE::SandboxedEditing
{
/**
 * Creates all relevant systems to deliver the sandboxed editing experience in the editor.
 * This is a coordinator: It sets up editor hooks. It manages the creation and binding of view-models and views.
 */
class FSandboxedEditingApp : public FNoncopyable
{
public:

	FSandboxedEditingApp();

private:

	/**
	 * View model for interacting with sandbox system.
	 * Shared pointer in case the UI to avoid crash in case that though some bug the UI outlives this app for whatever reason.
	 */
	const TSharedRef<FSandboxSystemViewModel> SandboxViewModel;

	/** Handles all the input commands to this app. */
	const FCommandMappings CommandMappings;
};
}

