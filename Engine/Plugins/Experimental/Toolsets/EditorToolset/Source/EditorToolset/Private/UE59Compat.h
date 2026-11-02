// Copyright Epic Games, Inc. All Rights Reserved.

// UE 5.9 compat (MCP-6): force-included into EditorToolset by its Build.cs (5.9-only file; ports/tools.md).

#pragma once

#if UE59_COMPAT

#include "Editor.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"

// UE6's UE::Editor::PIE delegates (Engine Editor/EditorEngineDelegates.h, 55522778 and 59509143) are FEditorDelegates in
// 5.8. OnStartupFailed has no 5.8 source (5.8's PIE start-up shows a message dialog instead, which -unattended suppresses):
// it never fires, so a failed start-up ends in the watcher's timeout.
namespace UE::Editor::PIE
{
	inline FEditorDelegates::FOnPIEEvent& OnPostStarted = FEditorDelegates::PostPIEStarted;
	inline FEditorDelegates::FOnPIEEvent& OnShutdown = FEditorDelegates::ShutdownPIE;
	inline FEditorDelegates::FOnPIEEvent& OnEnd = FEditorDelegates::EndPIE;
	inline FEditorDelegates::FOnPIEEvent& OnPreEnd = FEditorDelegates::PrePIEEnded;
	inline TMulticastDelegate<void(const FText&)> OnStartupFailed;
}

#endif
