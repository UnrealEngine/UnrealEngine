// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProfileWizard/ProfileWizardLaunchExtension.h"
#include "Model/ProjectLauncherModel.h"

#define LOCTEXT_NAMESPACE "FProfileWizardLaunchExtensionInstance"


FProfileWizardLaunchExtensionInstance::FProfileWizardLaunchExtensionInstance( FArgs& InArgs ) 
	: ProjectLauncher::FLaunchExtensionInstance(InArgs)
{
}


void FProfileWizardLaunchExtensionInstance::MakeCustomExtensionSubmenu( FMenuBuilder& MenuBuilder )
{
	auto CreateSubMenu = [this]( FMenuBuilder& MenuBuilder )
	{
		for (const ILauncherProfileWizardPtr& ProfileWizard : GetModel()->GetProfileManager()->GetProfileWizards())
		{
			auto RunWizard = [this, ProfileWizard]()
			{
				ProfileWizard->HandleCreateLauncherProfile( GetModel()->GetProfileManager() );
			};

			MenuBuilder.AddMenuEntry(
				ProfileWizard->GetName(),
				ProfileWizard->GetDescription(),
				FSlateIcon(),
				FUIAction( FExecuteAction::CreateLambda(RunWizard) ),
				NAME_None);
		}
	};

	MenuBuilder.AddSubMenu( GetExtension()->GetDisplayName(), FText::GetEmpty(), FNewMenuDelegate::CreateLambda(CreateSubMenu));
}


void FProfileWizardLaunchExtensionInstance::GetExtensionsMenuEntry( FExtensionsMenuEntry& MenuEntry ) const
{
	MenuEntry.SectionName = FString();

	MenuEntry.Type = FExtensionsMenuEntry::Type_SubMenu;
	MenuEntry.SubmenuName = TEXT("Deprecated");
	MenuEntry.SubmenuDisplayName = LOCTEXT("DeprecatedSubmenu", "Deprecated");
}



TSharedPtr<ProjectLauncher::FLaunchExtensionInstance> FProfileWizardLaunchExtension::CreateInstanceForProfile( ProjectLauncher::FLaunchExtensionInstance::FArgs& InArgs )
{
	if (InArgs.Model->GetProfileManager()->GetProfileWizards().Num() > 0)
	{
		return MakeShared<FProfileWizardLaunchExtensionInstance>(InArgs);
	}

	// there's no profile wizards - don't need to create the extension
	return nullptr;
}


const TCHAR* FProfileWizardLaunchExtension::GetInternalName() const
{
	return TEXT("ProfileWizard");
}


FText FProfileWizardLaunchExtension::GetDisplayName() const
{
	return LOCTEXT("ExtensionName", "New Profile Wizard");
}


#undef LOCTEXT_NAMESPACE
