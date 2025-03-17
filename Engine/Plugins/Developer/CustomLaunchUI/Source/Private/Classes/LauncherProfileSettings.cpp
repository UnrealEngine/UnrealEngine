// Copyright Epic Games, Inc. All Rights Reserved.

#include "LauncherProfileSettings.h"
#include "GameProjectHelper.h"
#include "PlatformInfo.h"

#define LOCTEXT_NAMESPACE "LauncherProfileSettings"

/* @todo: which is better

   LAUNCHER_USE_GLOBAL_PROJECTPATH=0
   Each device profile manages its own project & build target.
   This means that in editor "Current Project" is always the loaded project and cannot be changed
   In UnrealFrontend, "Current Project" will be selectable via an additional toolbar @todo
   Custom Profiles are not affected

   LAUNCHER_USE_GLOBAL_PROJECTPATH=1
   Each device profile shares the global project & build target.
   In editor, changing the project/target in one device will affect all device profiles - and, crucially, all Custom Profiles that use "Current Project"
   This is how Project Launcher operated - however, Project Launcher presented this as "Any Project" rather than "Current Project" & the global project combo was always visible

*/
#define LAUNCHER_USE_GLOBAL_PROJECTPATH 0

namespace Private
{
	ELaunchProfileBuildConfiguration Translate( EBuildConfiguration Configuration )
	{
		switch (Configuration)
		{
			case EBuildConfiguration::Debug:       return ELaunchProfileBuildConfiguration::Debug;
			case EBuildConfiguration::Development: return ELaunchProfileBuildConfiguration::Development;
			case EBuildConfiguration::Shipping:    return ELaunchProfileBuildConfiguration::Shipping;
			case EBuildConfiguration::Test:        return ELaunchProfileBuildConfiguration::Test;
		}
		return ELaunchProfileBuildConfiguration::Development;
	}

	EBuildConfiguration Translate( ELaunchProfileBuildConfiguration Configuration )
	{
		switch (Configuration)
		{
			case ELaunchProfileBuildConfiguration::Debug:       return EBuildConfiguration::Debug;
			case ELaunchProfileBuildConfiguration::Development: return EBuildConfiguration::Development;
			case ELaunchProfileBuildConfiguration::Shipping:    return EBuildConfiguration::Shipping;
			case ELaunchProfileBuildConfiguration::Test:        return EBuildConfiguration::Test;
		}
		return EBuildConfiguration::Unknown;
	}
}


void UBaseLauncherProfileSettings::SetProfile( TSharedPtr<CustomLaunchUI::FModel> InModel, ILauncherProfilePtr InProfile )
{
	Model = InModel;
	Profile = InProfile;
}

void UBaseLauncherProfileSettings::RefreshProfile()
{
	SetProfile(Model, Profile);
}






ULauncherBasicLaunchProfileSettings::ULauncherBasicLaunchProfileSettings(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}


void ULauncherBasicLaunchProfileSettings::SetProfile( TSharedPtr<CustomLaunchUI::FModel> InModel, ILauncherProfilePtr InProfile )
{
	Super::SetProfile(InModel, InProfile);

	ProjectPath = Profile->HasProjectSpecified() ? Profile->GetProjectPath() : FString();
	bHasProjectSpecified = Profile->HasProjectSpecified();
	Target = Profile->HasBuildTargetSpecified() ? Profile->GetBuildTarget() : FString();
	bHasTargetSpecified = Profile->HasBuildTargetSpecified();

	Configuration = Private::Translate(Profile->GetBuildConfiguration());
	ContentScheme = (uint8)Model->DetermineProfileContentScheme(Profile.ToSharedRef());
	CommandLine = Profile->GetAdditionalCommandLineParameters();

	TArray<FString> DeployDeviceIDs = InProfile->GetDeployedDeviceGroup()->GetDeviceIDs();
	DeployDeviceID = DeployDeviceIDs.Num() > 0 ? DeployDeviceIDs[0] : FString();
}

void ULauncherBasicLaunchProfileSettings::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	FProperty* Property = PropertyChangedEvent.MemberProperty ? PropertyChangedEvent.MemberProperty : PropertyChangedEvent.Property;
	if (Property == nullptr)
	{
		return;
	}

    const FName PropertyName = Property->GetFName();

    if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherBasicLaunchProfileSettings, ProjectPath))
	{
		bHasProjectSpecified = !ProjectPath.IsEmpty();
		Profile->SetProjectPath(ProjectPath);
		Profile->SetProjectSpecified(bHasProjectSpecified);

		// updating the project can reset the Taret
		Target = Profile->HasBuildTargetSpecified() ? Profile->GetBuildTarget() : FString();
		bHasTargetSpecified = Profile->HasBuildTargetSpecified();
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherBasicLaunchProfileSettings, Target))
	{
		bHasTargetSpecified = !Target.IsEmpty();
		Profile->SetBuildTarget(Target);
		Profile->SetBuildTargetSpecified(bHasTargetSpecified);

		Model->UpdatedCookedPlatformsFromDeployDeviceProxy(Profile.ToSharedRef());
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherBasicLaunchProfileSettings, Configuration))
	{
		Profile->SetBuildConfiguration(Private::Translate(Configuration));
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherBasicLaunchProfileSettings, ContentScheme))
	{
		Model->SetProfileContentScheme((CustomLaunchUI::EContentScheme)ContentScheme, Profile.ToSharedRef(), ELauncherProfileDeploymentModes::CopyToDevice );
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherBasicLaunchProfileSettings, CommandLine))
	{
		Profile->SetAdditionalCommandLineParameters(CommandLine);
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherBasicLaunchProfileSettings, DeployDeviceID))
	{
		Profile->GetDeployedDeviceGroup()->RemoveAllDevices();
		if (!DeployDeviceID.IsEmpty())
		{
			Profile->GetDeployedDeviceGroup()->AddDevice(DeployDeviceID);
			Model->UpdatedCookedPlatformsFromDeployDeviceProxy(Profile.ToSharedRef());
		}
	}
}









ULauncherCustomProfileSettings::ULauncherCustomProfileSettings(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void ULauncherCustomProfileSettings::SetProfile( TSharedPtr<CustomLaunchUI::FModel> InModel, ILauncherProfilePtr InProfile )
{
	Super::SetProfile(InModel, InProfile);

	// -- general settings --
	ProjectPath = Profile->HasProjectSpecified() ? Profile->GetProjectPath() : FString();
	bHasProjectSpecified = Profile->HasProjectSpecified();
	Target = Profile->HasBuildTargetSpecified() && !Profile->GetBuildTarget().IsEmpty() ? Profile->GetBuildTarget() : FString();
	bHasTargetSpecified = Profile->HasBuildTargetSpecified();
	Platforms = Profile->GetCookedPlatforms();
	Configuration = Private::Translate(Profile->GetBuildConfiguration());

	// -- source content options --
	ContentScheme = (uint8)Model->DetermineProfileContentScheme(Profile.ToSharedRef());
	bCompressPakFiles = Profile->IsCompressed();
	bUseIoStore = Profile->IsUsingIoStore();
	bGenerateChunks = Profile->IsGeneratingChunks();
	bImportBestMatchZenSnapshot = Profile->IsImportingZenSnapshot();
	ZenPakStreamingPath.Path = Profile->GetZenPakStreamingPath();
	bIncrementalCook = Profile->IsCookingIncrementally();
	AdditionalCookerOptions = Profile->GetCookOptions();
	MapsToCook = Profile->GetCookedMaps();

	// -- stage options --
	CustomStageDirectory.Path = Profile->GetPackageDirectory();
	bAchiveBuild = Profile->IsArchiving();
	ArchiveDirectory.Path = Profile->GetArchiveDirectory();

	// -- code options --
	bBuildCode = (Profile->GetBuildMode() != ELauncherProfileBuildModes::DoNotBuild);
	bBuildAlways = (Profile->GetBuildMode() == ELauncherProfileBuildModes::Build);
	bBuildUAT = Profile->IsBuildingUAT();

	// -- deploy and run options ---
	bDeployToDevice = Profile->GetDeploymentMode() != ELauncherProfileDeploymentModes::DoNotDeploy;
	bOnlyDeployModifiedContent = Profile->IsDeployingIncrementally();
	if (Profile->GetDeployedDeviceGroup() != nullptr)
	{
		DeployDeviceIDs = Profile->GetDeployedDeviceGroup()->GetDeviceIDs();
	}
	bRun = Profile->GetLaunchMode() != ELauncherProfileLaunchModes::DoNotLaunch;
	InitialMap = Profile->GetDefaultLaunchRole()->GetInitialMap(); // fixme: map picker UI

	// get unified command line from these two fields. the first is presented in "Build" for old Project Launcher, and the latter is presented in "Launch" for old Project Launcher)
	// when we save back to the profile, this will be stored just in the "Build" one for clarity (because multiple roles are not supported in old or new project launcher)
	CommandLine = Profile->GetAdditionalCommandLineParameters().TrimStartAndEnd() + TEXT(" ") + Profile->GetDefaultLaunchRole()->GetUATCommandLine().TrimStartAndEnd();
	CommandLine.TrimStartAndEndInline();


	// set up additional items for custom list pickers
	MapOption = MapsToCook.Num() > 0 ? EMapOption::Selected : EMapOption::Startup;
	CachedMapsToCook.Reset();

	DeployDeviceOption = DeployDeviceIDs.Num() > 0 ? EDeployDeviceOption::Selected : EDeployDeviceOption::Default;
	CachedDeployDeviceIDs.Reset();	
}

void ULauncherCustomProfileSettings::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	FProperty* Property = PropertyChangedEvent.MemberProperty ? PropertyChangedEvent.MemberProperty : PropertyChangedEvent.Property;
	if (Property == nullptr)
	{
		return;
	}

    const FName PropertyName = Property->GetFName();

    if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, ProjectPath))
	{
		Profile->SetProjectPath(ProjectPath);
		Profile->SetProjectSpecified(bHasProjectSpecified);

		// updating the project can reset the Taret
		Target = Profile->HasBuildTargetSpecified() && !Profile->GetBuildTarget().IsEmpty() ? Profile->GetBuildTarget() : FString();
		bHasTargetSpecified = Profile->HasBuildTargetSpecified();

		if (CustomLaunchUI::bUseFriendlyBuildTargetSelection)
		{
			Model->UpdateCookedPlatformsFromBuildTarget(Profile.ToSharedRef());
			Platforms = Profile->GetCookedPlatforms();
		}
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, Target))
	{
		bHasTargetSpecified = !Target.IsEmpty();
		Profile->SetBuildTarget( bHasTargetSpecified ? Target : FString());
		Profile->SetBuildTargetSpecified(bHasTargetSpecified);

		if (CustomLaunchUI::bUseFriendlyBuildTargetSelection)
		{
			Model->UpdateCookedPlatformsFromBuildTarget(Profile.ToSharedRef());
			Platforms = Profile->GetCookedPlatforms();
		}
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, Platforms))
	{
		Profile->ClearCookedPlatforms();
		for (const FString& Platform : Platforms)
		{
			Profile->AddCookedPlatform(Platform);
		}
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, Configuration))
	{
		Profile->SetBuildConfiguration(Private::Translate(Configuration));
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, bBuildCode) || PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, bBuildAlways))
	{ 
		if (!bBuildCode)
		{
			Profile->SetBuildMode(ELauncherProfileBuildModes::DoNotBuild);
		}
		else if (bBuildAlways)
		{
			Profile->SetBuildMode(ELauncherProfileBuildModes::Build);
		}
		else
		{
			Profile->SetBuildMode(ELauncherProfileBuildModes::Auto);
		}
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, bBuildUAT))
	{
		Profile->SetBuildUAT(bBuildUAT);
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, ContentScheme))
	{
		Model->SetProfileContentScheme((CustomLaunchUI::EContentScheme)ContentScheme, Profile.ToSharedRef(), bDeployToDevice ? ELauncherProfileDeploymentModes::CopyToDevice : ELauncherProfileDeploymentModes::DoNotDeploy );
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, bCompressPakFiles))
	{
		Profile->SetCompressed(bCompressPakFiles);
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, bUseIoStore))
	{
		Profile->SetUseIoStore(bUseIoStore);
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, bGenerateChunks))
	{
		Profile->SetGenerateChunks(bGenerateChunks);
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, bImportBestMatchZenSnapshot))
	{
		Profile->SetImportingZenSnapshot(bImportBestMatchZenSnapshot);
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, ZenPakStreamingPath))
	{
		Profile->SetZenPakStreamingPath(ZenPakStreamingPath.Path);
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, bIncrementalCook))
	{
		Profile->SetIncrementalCooking(bIncrementalCook);
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, AdditionalCookerOptions))
	{
		Profile->SetCookOptions(AdditionalCookerOptions);
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, MapsToCook))
	{
		// fixme: do better
		Profile->ClearCookedMaps(); 
		for (const FString& Map : MapsToCook)
		{
			Profile->AddCookedMap(Map);
		}
	} 
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, CustomStageDirectory))
	{
		Profile->SetPackageDirectory(CustomStageDirectory.Path);
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, bAchiveBuild))
	{
		Profile->SetArchive(bAchiveBuild);
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, ArchiveDirectory))
	{
		Profile->SetArchiveDirectory(ArchiveDirectory.Path);
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, bDeployToDevice))
	{
		if ((CustomLaunchUI::EContentScheme)ContentScheme != CustomLaunchUI::EContentScheme::CookOnTheFly)
		{
			Profile->SetDeploymentMode(bDeployToDevice ? ELauncherProfileDeploymentModes::CopyToDevice : ELauncherProfileDeploymentModes::DoNotDeploy );
		}
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, bOnlyDeployModifiedContent))
	{
		Profile->SetIncrementalDeploying(bOnlyDeployModifiedContent);
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, DeployDeviceIDs))
	{
		// fixme: do better?
		if (Profile->GetDeployedDeviceGroup() == nullptr)
		{
			Profile->SetDeployedDeviceGroup(Model->GetProfileManager()->AddNewDeviceGroup());
		}

		Profile->GetDeployedDeviceGroup()->RemoveAllDevices(); 
		for ( const FString& DeviceID : DeployDeviceIDs )
		{
			Profile->GetDeployedDeviceGroup()->AddDevice(DeviceID);
		}
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, bRun))
	{
		Profile->SetLaunchMode(bRun ? ELauncherProfileLaunchModes::DefaultRole : ELauncherProfileLaunchModes::DoNotLaunch);
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, CommandLine))
	{
		// unify command line to the primary field because multi-role deploy is not supported in any tool
		Profile->SetAdditionalCommandLineParameters(CommandLine);
		Profile->GetDefaultLaunchRole()->SetCommandLine(TEXT(""));
	}
    else if (PropertyName == GET_MEMBER_NAME_CHECKED(ULauncherCustomProfileSettings, InitialMap))
	{
		Profile->GetDefaultLaunchRole()->SetInitialMap(InitialMap );
	}

	Model->GetProfileManager()->SaveJSONProfile(Profile.ToSharedRef());
}


bool ULauncherCustomProfileSettings::ForPak()
{
	return (CustomLaunchUI::EContentScheme)ContentScheme == CustomLaunchUI::EContentScheme::PakFiles || (CustomLaunchUI::EContentScheme)ContentScheme == CustomLaunchUI::EContentScheme::DevelopmentPackage;
}

bool ULauncherCustomProfileSettings::ForZenWS()
{
	return (CustomLaunchUI::EContentScheme)ContentScheme == CustomLaunchUI::EContentScheme::ZenPakStreaming;
}

bool ULauncherCustomProfileSettings::ForCooked()
{
	return (CustomLaunchUI::EContentScheme)ContentScheme != CustomLaunchUI::EContentScheme::ZenPakStreaming && (CustomLaunchUI::EContentScheme)ContentScheme != CustomLaunchUI::EContentScheme::CookOnTheFly;
}

bool ULauncherCustomProfileSettings::NeedsProject()
{
	return bHasProjectSpecified && !ProjectPath.IsEmpty();
}


TArray<FString> ULauncherCustomProfileSettings::GetAvailableMaps() const
{
	return FGameProjectHelper::GetAvailableMaps(Profile->GetProjectBasePath(), Profile->SupportsEngineMaps(), true);
}

#undef LOCTEXT_NAMESPACE
