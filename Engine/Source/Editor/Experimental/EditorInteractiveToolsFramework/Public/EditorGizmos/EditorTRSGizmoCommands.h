// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Framework/Commands/Commands.h"
#include "Styling/AppStyle.h"

class FUICommandInfo;

/**
 * Commands for the Editor TRS Gizmo nudge feature.
 * Nudge commands allow translating, rotating, or scaling selection using keyboard shortcuts.
 */
class EDITORINTERACTIVETOOLSFRAMEWORK_API FEditorTRSGizmoCommands : public TCommands<FEditorTRSGizmoCommands>
{
public:
	FEditorTRSGizmoCommands();

	virtual void RegisterCommands() override;

	TSharedPtr<FUICommandInfo> NudgeLeft;
	TSharedPtr<FUICommandInfo> NudgeRight;
	TSharedPtr<FUICommandInfo> NudgeUp;
	TSharedPtr<FUICommandInfo> NudgeDown;
	TSharedPtr<FUICommandInfo> NudgeForward;
	TSharedPtr<FUICommandInfo> NudgeBackward;
};
