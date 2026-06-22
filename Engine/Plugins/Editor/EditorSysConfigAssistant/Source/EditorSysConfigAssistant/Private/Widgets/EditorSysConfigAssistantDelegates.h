// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Templates/SharedPointer.h"

struct FEditorSysConfigIssue;

/**
 * Delegate type for Editor System Configuration Assistant action running.
 *
 * The first parameter is the FEditorSysConfigIssue that you want to resolve issues on.
 */
DECLARE_DELEGATE_OneParam(FOnApplySysConfigChange, const TSharedPtr<FEditorSysConfigIssue>&)

/**
 * Delegate type for dismissing a system configuration issue for the current editor session
 * only. The issue is removed from the active list but will be re-detected next session.
 *
 * The first parameter is the FEditorSysConfigIssue the user wants to ignore.
 */
DECLARE_DELEGATE_OneParam(FOnIgnoreSysConfigIssueForSession, const TSharedPtr<FEditorSysConfigIssue>&)

/**
 * Delegate type for permanently dismissing a system configuration issue. The feature's
 * version GUID is persisted to GEditorSettingsIni so the issue stays suppressed across
 * editor sessions on this machine until the feature bumps its GetVersion().
 *
 * The first parameter is the FEditorSysConfigIssue the user wants to ignore permanently.
 */
DECLARE_DELEGATE_OneParam(FOnIgnoreSysConfigIssueForever, const TSharedPtr<FEditorSysConfigIssue>&)
