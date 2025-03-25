// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Framework/Commands/Commands.h"
#include "Templates/SharedPointer.h"

class FUICommandInfo;

namespace UE::Audio::Insights
{
	class FSoundDashboardCommands : public TCommands<FSoundDashboardCommands>
	{
	public:
		FSoundDashboardCommands();

		virtual void RegisterCommands() override;

		TSharedPtr<const FUICommandInfo> GetPinCommand() const    { return Pin; }
		TSharedPtr<const FUICommandInfo> GetBrowseCommand() const { return Browse; }
		TSharedPtr<const FUICommandInfo> GetEditCommand() const   { return Edit; }
		TSharedPtr<const FUICommandInfo> GetHideCommand() const   { return Hide; }
		TSharedPtr<const FUICommandInfo> GetInfoCommand() const   { return Info; }
		
	private:
		TSharedPtr<FUICommandInfo> Pin;
		TSharedPtr<FUICommandInfo> Browse;
		TSharedPtr<FUICommandInfo> Edit;
		TSharedPtr<FUICommandInfo> Hide;
		TSharedPtr<FUICommandInfo> Info;
	};
} // namespace UE::Audio::Insights
