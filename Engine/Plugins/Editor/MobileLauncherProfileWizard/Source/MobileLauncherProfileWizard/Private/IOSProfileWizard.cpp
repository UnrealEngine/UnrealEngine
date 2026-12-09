// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IOSProfileWizard.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"
#include "Widgets/SWindow.h"
#include "Framework/Application/SlateApplication.h"
#include "SProfileWizardUI.h"

#define LOCTEXT_NAMESPACE "MobileLauncherProfileWizard"

FText FIOSProfileWizard::GetName() const
{
	return LOCTEXT("IOSWizardName", "Minimal IOS App + DLC...");
}

FText FIOSProfileWizard::GetDescription() const
{
	return LOCTEXT("IOSWizardDescription", "This wizard will help to create two launcher profiles, one for minimal IOS App and another for downloadable content.");
}

namespace IOSProfileConstants
{
	const FString AppPlatformName(TEXT("IOS"));
	const FString AppReleaseName(TEXT("1.0"));
	const FString DLCName(TEXT("DLC1.0"));
}

static void SetupIOSAppProfile(ILauncherProfileRef& AppProfile, const FProfileParameters& Params, const FString& ProjectPath)
{
	// profiles created by AddNewProfile always have a first BuildCookRun (created by SetDefaults)
	ILauncherProfileBuildCookRunRef BuildCookRun = AppProfile->GetFirstBuildCookRun().ToSharedRef();

	AppProfile->SetProjectSpecified(true);
	AppProfile->SetProjectPath(ProjectPath);

	AppProfile->SetBuildUAT(true);
	// App build configuration
	BuildCookRun->SetBuildMode(ELauncherProfileBuildModes::Auto);
	BuildCookRun->SetBuildConfiguration(Params.BuildConfiguration);
	
	//// Cooking
	BuildCookRun->SetCookMode(ELauncherProfileCookModes::ByTheBook);
	BuildCookRun->SetCookConfiguration(Params.BuildConfiguration);
	for (const FString& MapName : Params.AppMaps)
	{
		BuildCookRun->AddCookedMap(MapName);
	}
	BuildCookRun->AddCookedPlatform(IOSProfileConstants::AppPlatformName);

	// Release settings
	BuildCookRun->SetCreateReleaseVersion(true);
	BuildCookRun->SetCreateReleaseVersionName(IOSProfileConstants::AppReleaseName);
	BuildCookRun->SetIncrementalCooking(false);
	BuildCookRun->SetCompressed(false);
	BuildCookRun->SetDeployWithUnrealPak(true);

	// Packaging
	BuildCookRun->SetPackagingMode(ELauncherProfilePackagingModes::Locally);

	// Archive
	BuildCookRun->SetArchive(true);
	{
		FString AppDir = Params.ArchiveDirectory / TEXT("App/") / IOSProfileConstants::AppReleaseName;
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		
		if (!PlatformFile.DirectoryExists(*AppDir))
		{
			PlatformFile.CreateDirectoryTree(*AppDir);
		}
		
		BuildCookRun->SetArchiveDirectory(AppDir);
	}
	
	// Deploy
	BuildCookRun->SetDeploymentMode(ELauncherProfileDeploymentModes::DoNotDeploy);

	// Launch
	BuildCookRun->SetLaunchMode(ELauncherProfileLaunchModes::DoNotLaunch);
}

static void SetupIOSDLCProfile(ILauncherProfileRef& DLCProfile, const FProfileParameters& Params, const FString& ProjectPath)
{
	// profiles created by AddNewProfile always have a first BuildCookRun (created by SetDefaults)
	ILauncherProfileBuildCookRunRef BuildCookRun = DLCProfile->GetFirstBuildCookRun().ToSharedRef();

	DLCProfile->SetProjectSpecified(true);
	DLCProfile->SetProjectPath(ProjectPath);

	DLCProfile->SetBuildUAT(true);
	// App build configuration
	BuildCookRun->SetBuildMode(ELauncherProfileBuildModes::DoNotBuild);
	BuildCookRun->SetBuildConfiguration(Params.BuildConfiguration);
	
	//// Cooking
	BuildCookRun->SetCookMode(ELauncherProfileCookModes::ByTheBook);
	BuildCookRun->SetCookConfiguration(Params.BuildConfiguration);
	for (const FString& MapName : Params.DLCMaps)
	{
		BuildCookRun->AddCookedMap(MapName);
	}
	
	BuildCookRun->AddCookedPlatform(IOSProfileConstants::AppPlatformName);
	
	// Release settings
	BuildCookRun->SetCreateReleaseVersion(false);
	BuildCookRun->SetBasedOnReleaseVersionName(IOSProfileConstants::AppReleaseName);
	BuildCookRun->SetCreateDLC(true);
	BuildCookRun->SetDLCName(IOSProfileConstants::DLCName);
	BuildCookRun->SetDLCIncludeEngineContent(true);
		
	BuildCookRun->SetIncrementalCooking(false);
	BuildCookRun->SetCompressed(false);
	BuildCookRun->SetDeployWithUnrealPak(true);

	// HTTP chunk data
	BuildCookRun->SetGenerateHttpChunkData(true);
	BuildCookRun->SetHttpChunkDataReleaseName(IOSProfileConstants::DLCName);
	{
		FString CloudDir = Params.ArchiveDirectory / TEXT("HTTPchunks/") / IOSProfileConstants::DLCName;
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		
		if (!PlatformFile.DirectoryExists(*CloudDir))
		{
			PlatformFile.CreateDirectoryTree(*CloudDir);
		}
		
		BuildCookRun->SetHttpChunkDataDirectory(CloudDir);
	}

	// Packaging
	BuildCookRun->SetPackagingMode(ELauncherProfilePackagingModes::DoNotPackage);
	
	// Deploy
	BuildCookRun->SetDeploymentMode(ELauncherProfileDeploymentModes::DoNotDeploy);

	// Launch
	BuildCookRun->SetLaunchMode(ELauncherProfileLaunchModes::DoNotLaunch);
}

static void CreateIOSProfiles(const FProfileParameters& Params, FString ProjectPath, ILauncherProfileManagerRef ProfileManager)
{
	const FString ProjectName = FPaths::GetBaseFilename(ProjectPath);
	const FString AppProfileName = ProjectName + TEXT(" - IOS App");
	const FString DLCProfileName = ProjectName + TEXT(" - IOS DLC");

	// Make profile names unique
	FString AppProfileNameUnique = AppProfileName;
	FString DLCProfileNameUnique = DLCProfileName;
	int32 UniqueCounter = 1;
	while (ProfileManager->FindProfile(AppProfileNameUnique).IsValid() 
			|| ProfileManager->FindProfile(DLCProfileNameUnique).IsValid())
	{
		AppProfileNameUnique = AppProfileName + FString::FromInt(UniqueCounter);
		DLCProfileNameUnique = DLCProfileName + FString::FromInt(UniqueCounter);
		UniqueCounter++;
	}

	// Create archive directory
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	if (!PlatformFile.DirectoryExists(*Params.ArchiveDirectory))
	{
		PlatformFile.CreateDirectoryTree(*Params.ArchiveDirectory);
	}
	
	// Add App profile
	ILauncherProfileRef AppProfile = ProfileManager->AddNewProfile();
	SetupIOSAppProfile(AppProfile, Params, ProjectPath);
	ProfileManager->ChangeProfileName(AppProfile, AppProfileNameUnique);
	ProfileManager->SaveJSONProfile(AppProfile);

	// Add DLC profile
	ILauncherProfileRef DLCProfile = ProfileManager->AddNewProfile();
	SetupIOSDLCProfile(DLCProfile, Params, ProjectPath);
	ProfileManager->ChangeProfileName(DLCProfile, DLCProfileNameUnique);
	ProfileManager->SaveJSONProfile(DLCProfile);
}

void FIOSProfileWizard::HandleCreateLauncherProfile(const ILauncherProfileManagerRef& ProfileManager)
{
	const FVector2f WindowSize = FVector2f(940, 540);

	FText WindowTitle = LOCTEXT("CreateIOSProfileWizardTitle", "IOS App + DLC");
	FString ProjectPath = ProfileManager->GetProjectPath();
	
	TSharedRef<SWindow> AddProfileWindow =
		SNew(SWindow)
		.Title(WindowTitle)
		.ClientSize(WindowSize)
		.SizingRule(ESizingRule::FixedSize)
		.SupportsMinimize(false).SupportsMaximize(false);

	TSharedRef<SProfileWizardUI> ProfilesDialog =
		SNew(SProfileWizardUI)
		.ProfilePlatform(EProfilePlatform::IOS)
		.ProjectPath(ProjectPath)
		.OnCreateProfileEvent(FCreateProfileEvent::CreateStatic(&CreateIOSProfiles, ProjectPath, ProfileManager));

	AddProfileWindow->SetContent(ProfilesDialog);
	FSlateApplication::Get().AddWindow(AddProfileWindow);
}

#undef LOCTEXT_NAMESPACE
