// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProfileTree/BasicProfileTreeBuilder.h"

#define LOCTEXT_NAMESPACE "BasicProfileTreeBuilder"

namespace ProjectLauncher
{
	FBasicProfileTreeBuilder::FBasicProfileTreeBuilder( const ILauncherProfileRef& InProfile, const TSharedRef<FModel>& InModel )
		: FGenericProfileTreeBuilder( InProfile, InModel->GetDefaultBasicLaunchProfile(), InModel )
	{
		DefaultBuildCookRun = Model->GetBasicDefaultBuildCookRun();
	}


	void FBasicProfileTreeBuilder::Construct()
	{
		FGenericProfileTreeBuilder::Construct();

		ILauncherProfileBuildCookRunRef UATCommand = Profile->GetFirstBuildCookRun().ToSharedRef();
		FBuildCookRun& BuildCookRun = Get(UATCommand);

		FLaunchProfileTreeNode& GeneralSettingsHeader = TreeData->AddHeading( TEXT("GeneralSettings"), LOCTEXT("GeneralSettingsHeading", "General Settings"), INT32_MIN );
		GeneralSettingsHeader.UATCommand = UATCommand;

		AddProjectProperty(GeneralSettingsHeader);
		BuildCookRun.AddTargetProperty(GeneralSettingsHeader);
		BuildCookRun.AddConfigurationProperty(GeneralSettingsHeader);
		BuildCookRun.AddContentSchemeProperty(GeneralSettingsHeader);
		BuildCookRun.AddTargetDeviceProperty(GeneralSettingsHeader);
		BuildCookRun.AddCommandLineProperty(GeneralSettingsHeader);
	}



	TSharedPtr<ILaunchProfileTreeBuilder> FBasicProfileTreeBuilderFactory::TryCreateTreeBuilder( const ILauncherProfileRef& InProfile, const TSharedRef<FModel>& InModel )
	{
		return MakeShared<FBasicProfileTreeBuilder>(InProfile, InModel);
	}


}

#undef LOCTEXT_NAMESPACE
