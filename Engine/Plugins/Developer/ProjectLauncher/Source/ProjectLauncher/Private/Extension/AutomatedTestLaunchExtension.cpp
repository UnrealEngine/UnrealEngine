// Copyright Epic Games, Inc. All Rights Reserved.

#include "Extension/AutomatedTestLaunchExtension.h"
#include "Styling/ProjectLauncherStyle.h"

#define LOCTEXT_NAMESPACE "FAutomatedTestLaunchExtensionInstance"


namespace ProjectLauncher
{
	FAutomatedTestLaunchExtensionInstance::FAutomatedTestLaunchExtensionInstance( FArgs& InArgs )
		: FLaunchExtensionInstance(InArgs)
	{
	}

	void FAutomatedTestLaunchExtensionInstance::InternalInitialize()
	{
	}

	void FAutomatedTestLaunchExtensionInstance::OnCustomValidation()
	{
		ILauncherProfileAutomatedTestPtr AutomatedTest = GetTest();
		if (AutomatedTest.IsValid() && AutomatedTest->IsEnabled())
		{
			OnValidateProfile();
		}
	}

	bool FAutomatedTestLaunchExtensionInstance::ManagesUATCommand( const ILauncherProfileUATCommandRef& UATCommand ) const
	{
		return UATCommand == GetTest();
	}



	FLaunchProfileTreeNode& FAutomatedTestLaunchExtensionInstance::AddDefaultHeadingInternal(ProjectLauncher::FLaunchProfileTreeData& ProfileTreeData, FText DisplayName, int32 SortOrder) const
	{
		ILauncherProfileAutomatedTestPtr AutomatedTest = GetTest();
		if (AutomatedTest.IsValid())
		{
			return ProfileTreeData.FindOrAddHeading(AutomatedTest.ToSharedRef(), true );
		}

		return FLaunchExtensionInstance::AddDefaultHeadingInternal(ProfileTreeData, DisplayName, SortOrder);
	}


	void FAutomatedTestLaunchExtensionInstance::OnAdded()
	{
		bool bIsNew = false;
		ILauncherProfileAutomatedTestPtr AutomatedTest = GetTest();
		if (!AutomatedTest.IsValid())
		{
			AutomatedTest = GetProfile()->FindOrAddAutomatedTest(*GetTestInternalName());
			bIsNew = true;
		}
		OnTestAdded(AutomatedTest.ToSharedRef());

		if (bIsNew)
		{
			int32 Order = GetTestOrder();
			AutomatedTest->SetOrder(Order);
			AutomatedTest->SetDescription( GetExtension()->GetDisplayName().ToString() );
		}

		BroadcastPropertyChanged();

	}

	void FAutomatedTestLaunchExtensionInstance::OnRemoved()
	{
		ILauncherProfileAutomatedTestPtr ExistingAutomatedTest = GetTest();
		if (ExistingAutomatedTest.IsValid())
		{
			OnTestRemoved(ExistingAutomatedTest.ToSharedRef());
			GetProfile()->RemoveAutomatedTest(*GetTestInternalName());
		}
		BroadcastPropertyChanged();
		RequestFullTreeRebuild(); // @fixme: still needed?
	}

	bool FAutomatedTestLaunchExtensionInstance::IsTestActive() const
	{
		return GetTest() != nullptr;
	}

	ILauncherProfileAutomatedTestPtr FAutomatedTestLaunchExtensionInstance::GetTest() const
	{
		return GetProfile()->GetAutomatedTest(*GetTestInternalName());
	}


	bool FAutomatedTestLaunchExtensionInstance::CustomizeAutomatedTestCommandLine( const ILauncherProfileAutomatedTestRef& InAutomatedTest, FString& InOutCommandLine )
	{
		if (InAutomatedTest == GetTest())
		{
			CustomizeAutomatedTestCommandLine(InOutCommandLine);
			return true;
		}

		return false;
	}



	void FAutomatedTestLaunchExtension::GetExtensionsMenuEntry( FExtensionsMenuEntry& MenuEntry ) const
	{
		MenuEntry = FExtensionsMenuEntry::AutomatedTests;
	}

	FSlateIcon FAutomatedTestLaunchExtension::GetIcon() const
	{
		return FSlateIcon( FProjectLauncherStyle::GetStyleSetName(), "Icons.Task.TestAutomation");
	}

}

#undef LOCTEXT_NAMESPACE
