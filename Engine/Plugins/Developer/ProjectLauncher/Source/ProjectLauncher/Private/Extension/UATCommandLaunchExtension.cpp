// Copyright Epic Games, Inc. All Rights Reserved.

#include "Extension/UATCommandLaunchExtension.h"

#define LOCTEXT_NAMESPACE "FUATCommandLaunchExtensionInstance"


namespace ProjectLauncher
{
	FUATCommandLaunchExtensionInstance::FUATCommandLaunchExtensionInstance( FArgs& InArgs )
		: FLaunchExtensionInstance(InArgs)
	{
	}

	void FUATCommandLaunchExtensionInstance::InternalInitialize()
	{
		ILauncherProfileUATCommandPtr UATCommand = GetUATCommand();
		if (UATCommand.IsValid())
		{
			OnUATCommandAdded(UATCommand.ToSharedRef());
			UATCommand->SetOrder(GetUATCommandOrder());
		}
	}

	void FUATCommandLaunchExtensionInstance::OnAdded()
	{
		ILauncherProfileUATCommandRef UATCommand = GetProfile()->FindOrAddUATCommand(*GetUATCommandInternalName());
		OnUATCommandAdded(UATCommand);
		UATCommand->SetOrder(GetUATCommandOrder());
		BroadcastPropertyChanged();
	}
	void FUATCommandLaunchExtensionInstance::OnRemoved()
	{
		ILauncherProfileUATCommandPtr ExistingUATCommand = GetUATCommand();
		if (ExistingUATCommand.IsValid())
		{
			OnUATCommandRemoved(ExistingUATCommand.ToSharedRef());
			GetProfile()->RemoveUATCommand(*GetUATCommandInternalName());
		}
		BroadcastPropertyChanged();
	}

	bool FUATCommandLaunchExtensionInstance::IsUATCommandActive() const
	{
		return GetUATCommand() != nullptr;
	}

	ILauncherProfileUATCommandPtr FUATCommandLaunchExtensionInstance::GetUATCommand() const
	{
		return GetProfile()->GetUATCommand(*GetUATCommandInternalName());
	}


	bool FUATCommandLaunchExtensionInstance::CustomizeUATCommandLine( const ILauncherProfileUATCommandRef& InUATCommand, FString& InOutCommandLine )
	{
		if (InUATCommand == GetUATCommand())
		{
			CustomizeUATCommandLine(InOutCommandLine);
			return true;
		}

		return false;
	}





	void FUATCommandLaunchExtension::GetExtensionsMenuEntry( FExtensionsMenuEntry& MenuEntry ) const
	{
		MenuEntry = FExtensionsMenuEntry::UATCommands;
	}
}

#undef LOCTEXT_NAMESPACE
