// Copyright Epic Games, Inc. All Rights Reserved.

#include "Marshalling/BasicProfileMarshaller.h"

#define LOCTEXT_NAMESPACE "BasicProfileMarshaller"

namespace CustomLaunchUI
{
	FBasicProfileMarshaller::FBasicProfileMarshaller( const ILauncherProfileRef& InProfile, const TSharedRef<FModel>& InModel )
		: FGenericProfileMarshaller( InProfile, InModel->GetDefaultBasicLaunchProfile(), InModel )
	{
	}


	void FBasicProfileMarshaller::Construct()
	{
		FGenericProfileMarshaller::Construct();

		FLaunchProfileTreeNode& GeneralSettingsHeader = TreeData->AddHeading( LOCTEXT("GeneralSettingsHeading", "General Settings") );
		AddProjectProperty(GeneralSettingsHeader);
		AddTargetProperty(GeneralSettingsHeader);
		AddConfigurationProperty(GeneralSettingsHeader);
		AddContentSchemeProperty(GeneralSettingsHeader);
		AddCommandLineProperty(GeneralSettingsHeader);
		AddTargetDeviceProperty(GeneralSettingsHeader);
	}



	TSharedPtr<ILaunchProfileMarshaller> FBasicProfileMarshallerFactory::TryCreateMarshaller( const ILauncherProfileRef& InProfile, const TSharedRef<FModel>& InModel )
	{
		return MakeShared<FBasicProfileMarshaller>(InProfile, InModel);
	}


}

#undef LOCTEXT_NAMESPACE
