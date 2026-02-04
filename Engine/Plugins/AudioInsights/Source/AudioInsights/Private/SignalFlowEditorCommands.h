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

		TSharedPtr<const FUICommandInfo> GetToggleHorizontalViewCommand() const { return ToggleHorizontalView; }
		TSharedPtr<const FUICommandInfo> GetShowNodeDetailsCommand() const { return ShowNodeDetails; }
		TSharedPtr<const FUICommandInfo> GetToggleAnimateWiresCommand() const { return ToggleAnimateWires; }

	private:
		TSharedPtr<FUICommandInfo> ToggleHorizontalView;
		TSharedPtr<FUICommandInfo> ShowNodeDetails;
		TSharedPtr<FUICommandInfo> ToggleAnimateWires;
	};
} // namespace UE::Audio::Insights
