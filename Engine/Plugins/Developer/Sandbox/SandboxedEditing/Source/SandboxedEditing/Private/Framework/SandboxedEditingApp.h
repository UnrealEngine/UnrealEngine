// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/StatusBar/StatusBarFeature.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

namespace UE::SandboxedEditing
{
class FSandboxSystemModel;
	
/**
 * Creates all relevant systems to deliver the sandboxed editing experience in the editor.
 * This is a coordinator: It sets up features, which are isolated areas in the editor that interact with sandboxing.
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
	const TSharedRef<FSandboxSystemModel> SandboxViewModel;
	
	/** Extends the status bar for Sandboxed Editing. */
	const FStatusBarFeature StatusBarFeature;
};
}

