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
		FLaunchExtensionInstance::InternalInitialize();
	}

	void FUATCommandLaunchExtensionInstance::OnCustomValidation()
	{
		ILauncherProfileUATCommandPtr UATCommand = GetUATCommand();
		if (UATCommand.IsValid() && UATCommand->IsEnabled())
		{
			OnValidateProfile();
		}
	}

	bool FUATCommandLaunchExtensionInstance::ManagesUATCommand( const ILauncherProfileUATCommandRef& UATCommand ) const
	{
		return UATCommand == GetUATCommand();
	}



	FLaunchProfileTreeNode& FUATCommandLaunchExtensionInstance::AddDefaultHeadingInternal(ProjectLauncher::FLaunchProfileTreeData& ProfileTreeData, FText DisplayName, int32 SortOrder) const
	{
		ILauncherProfileUATCommandPtr UATCommand = GetUATCommand();
		if (UATCommand.IsValid())
		{
			return ProfileTreeData.FindOrAddHeading(UATCommand.ToSharedRef(), true );
		}

		return FLaunchExtensionInstance::AddDefaultHeadingInternal(ProfileTreeData, DisplayName, SortOrder);
	}

	void FUATCommandLaunchExtensionInstance::OnAdded()
	{
		bool bIsNew = false;
		ILauncherProfileUATCommandPtr UATCommand = GetUATCommand();
		if (!UATCommand.IsValid())
		{
			UATCommand = GetProfile()->FindOrAddUATCommand(*GetUATCommandInternalName());
			bIsNew = true;
		}
		OnUATCommandAdded(UATCommand.ToSharedRef());

		if (bIsNew)
		{
			int32 Order = GetUATCommandOrder();
			UATCommand->SetOrder(Order);
			UATCommand->SetDescription( GetExtension()->GetDisplayName().ToString() );
		}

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
