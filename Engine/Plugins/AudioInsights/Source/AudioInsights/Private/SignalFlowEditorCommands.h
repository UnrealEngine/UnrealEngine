// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Framework/Commands/Commands.h"
#include "Templates/SharedPointer.h"

class FUICommandInfo;

namespace UE::Audio::Insights
{
	class FSignalFlowEditorCommands : public TCommands<FSignalFlowEditorCommands>
	{
	public:
		FSignalFlowEditorCommands();

		virtual void RegisterCommands() override;

		// Toggles
		TSharedPtr<const FUICommandInfo> GetToggleHorizontalViewCommand() const { return ToggleHorizontalView; }
		TSharedPtr<const FUICommandInfo> GetJustifyBottomCommand() const { return JustifyBottom; }
		TSharedPtr<const FUICommandInfo> GetJustifyHorizontalCenterCommand() const { return JustifyHorizontalCenter; }
		TSharedPtr<const FUICommandInfo> GetJustifyTopCommand() const { return JustifyTop; }
		TSharedPtr<const FUICommandInfo> GetJustifyLeftCommand() const { return JustifyLeft; }
		TSharedPtr<const FUICommandInfo> GetJustifyVerticalCenterCommand() const { return JustifyVerticalCenter; }
		TSharedPtr<const FUICommandInfo> GetJustifyRightCommand() const { return JustifyRight; }
		TSharedPtr<const FUICommandInfo> GetShowNodeDetailsCommand() const { return ShowNodeDetails; }
		TSharedPtr<const FUICommandInfo> GetPauseOnSelectCommand() const { return PauseOnSelect; }
		TSharedPtr<const FUICommandInfo> GetToggleAnimateWiresCommand() const { return ToggleAnimateWires; }

		// Actions
		TSharedPtr<const FUICommandInfo> GetCenterViewCommand() const { return CenterView; }
		TSharedPtr<const FUICommandInfo> GetResetTimestampPauseCommand() const { return ResetTimestampPause; }

	private:
		// Toggles
		TSharedPtr<FUICommandInfo> ToggleHorizontalView;
		TSharedPtr<FUICommandInfo> JustifyBottom;
		TSharedPtr<FUICommandInfo> JustifyHorizontalCenter;
		TSharedPtr<FUICommandInfo> JustifyTop;
		TSharedPtr<FUICommandInfo> JustifyLeft;
		TSharedPtr<FUICommandInfo> JustifyVerticalCenter;
		TSharedPtr<FUICommandInfo> JustifyRight;
		TSharedPtr<FUICommandInfo> ShowNodeDetails;
		TSharedPtr<FUICommandInfo> PauseOnSelect;
		TSharedPtr<FUICommandInfo> ToggleAnimateWires;

		// Actions
		TSharedPtr<FUICommandInfo> CenterView;
		TSharedPtr<FUICommandInfo> ResetTimestampPause;
	};
} // namespace UE::Audio::Insights
