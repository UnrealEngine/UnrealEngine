// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class FString;

namespace UE::SandboxedEditing
{
/** Shows a notification that the user joined a sandbox. */
void ShowCreatedSandbox(const FString& InSandboxName);
	
/** Shows the sandbox was loaded successfully. */
void ShowLoadedSandbox(const FString& InSandboxName);
/** Show that the sandbox could not be loaded. */
void ShowFailedToLoadSandbox(const FString& InSandboxName);

/** Shows notification that the user left a sandbox. */
void ShowLeftSandbox(const FString& InSandboxName);
}
