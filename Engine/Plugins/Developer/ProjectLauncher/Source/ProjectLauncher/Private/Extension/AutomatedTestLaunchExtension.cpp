// Copyright Epic Games, Inc. All Rights Reserved.

#include "Extension/AutomatedTestLaunchExtension.h"

#define LOCTEXT_NAMESPACE "FAutomatedTestLaunchExtensionInstance"


namespace ProjectLauncher
{
	FAutomatedTestLaunchExtensionInstance::FAutomatedTestLaunchExtensionInstance( FArgs& InArgs )
		: FLaunchExtensionInstance(InArgs)
	{
	}

	void FAutomatedTestLaunchExtensionInstance::InternalInitialize()
	{
		ILauncherProfileAutomatedTestPtr AutomatedTest = GetTest();
		if (AutomatedTest.IsValid())
		{
			OnTestAdded(AutomatedTest.ToSharedRef());

			int32 Order = GetTestOrder();
			check(Order > 0);
			AutomatedTest->SetOrder(Order);
		}
	}


	void FAutomatedTestLaunchExtensionInstance::OnAdded()
	{
		ILauncherProfileAutomatedTestRef AutomatedTest = GetProfile()->FindOrAddAutomatedTest(*GetTestInternalName());
		OnTestAdded(AutomatedTest);

		int32 Order = GetTestOrder();
		check(Order > 0);
		AutomatedTest->SetOrder(Order);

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
}

#undef LOCTEXT_NAMESPACE
