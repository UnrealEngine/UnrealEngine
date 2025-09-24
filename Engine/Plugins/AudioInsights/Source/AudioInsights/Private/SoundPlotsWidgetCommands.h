// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Framework/Commands/Commands.h"
#include "Templates/SharedPointer.h"

class FUICommandInfo;

namespace UE::Audio::Insights
{
	class FSoundPlotsWidgetCommands : public TCommands<FSoundPlotsWidgetCommands>
	{
	public:
		FSoundPlotsWidgetCommands();

		virtual void RegisterCommands() override;

		TSharedPtr<const FUICommandInfo> GetResetInspectTimestampCommand() const { return ResetInspectTimestamp; }

	private:
		TSharedPtr<FUICommandInfo> ResetInspectTimestamp;
	};
} // namespace UE::Audio::Insights
