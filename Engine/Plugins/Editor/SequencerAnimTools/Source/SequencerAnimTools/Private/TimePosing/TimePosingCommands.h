// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Framework/Commands/Commands.h"
#include "Styling/AppStyle.h"

namespace UE::AIE::TimePosing
{
	/** Commands for the Time Posing tool. Registered/unregistered by the SequencerAnimTools module. */
	class FTimePosingCommands : public TCommands<FTimePosingCommands>
	{
	public:
		FTimePosingCommands()
			: TCommands<FTimePosingCommands>(
				TEXT("TimePosing"),
				NSLOCTEXT("Contexts", "TimePosing", "Time Posing"),
				NAME_None,
				FAppStyle::GetAppStyleSetName())
		{
		}

		/** Toggle the Time Posing tool. Bound by FCurveEditorTimePosingToolExtension::BindCommands. */
		TSharedPtr<FUICommandInfo> ActivateTimePosingTool;

		virtual void RegisterCommands() override;
	};
}
