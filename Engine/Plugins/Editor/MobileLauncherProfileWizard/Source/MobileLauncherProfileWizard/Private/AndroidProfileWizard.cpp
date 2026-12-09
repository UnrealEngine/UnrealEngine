// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AndroidProfileWizard.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"
#include "Widgets/SWindow.h"
#include "Framework/Application/SlateApplication.h"
#include "SProfileWizardUI.h"

#define LOCTEXT_NAMESPACE "MobileLauncherProfileWizard"

FText FAndroidProfileWizard::GetName() const
{
	return LOCTEXT("AndroidWizardName", "Minimal Android APK + DLC...");
}

FText FAndroidProfileWizard::GetDescription() const
{
	return LOCTEXT("AndroidWizardDescription", "This wizard will help to create two launcher profiles, one for minimal Android APK and another for downloadable content.");
}

namespace AndroidProfileConstants
{
	const FString AppPlatformName(TEXT("Android_ETC2"));
	const FString AppReleaseName(TEXT("1.0"));
	const FString DLCName(TEXT("DLC1.0"));
}

static void SetupAndroidAppProfile(ILauncherProfileRef& AppProfile, const FProfileParameters& Params, const FString& ProjectPath)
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
	BuildCookRun->AddCookedPlatform(AndroidProfileConstants::AppPlatformName);

	// Release settings
	BuildCookRun->SetCreateReleaseVersion(true);
	BuildCookRun->SetCreateReleaseVersionName(AndroidProfileConstants::AppReleaseName);
	BuildCookRun->SetIncrementalCooking(false);
	BuildCookRun->SetCompressed(false);
	BuildCookRun->SetDeployWithUnrealPak(true);

	// Packaging
	BuildCookRun->SetPackagingMode(ELauncherProfilePackagingModes::Locally);

	// Archive
	BuildCookRun->SetArchive(true);
	{
		FString AppDir = Params.ArchiveDirectory / TEXT("App/") / AndroidProfileConstants::AppReleaseName;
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

static void SetupAndroidDLCProfile(ILauncherProfileRef& DLCProfile, const FProfileParameters& Params, const FString& ProjectPath)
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
	
	for (const FString& CookFlavor : Params.DLCCookFlavors)
	{
		BuildCookRun->AddCookedPlatform(CookFlavor);
	}
	
	// Release settings
	BuildCookRun->SetCreateReleaseVersion(false);
	BuildCookRun->SetBasedOnReleaseVersionName(AndroidProfileConstants::AppReleaseName);
	BuildCookRun->SetCreateDLC(true);
	BuildCookRun->SetDLCName(AndroidProfileConstants::DLCName);
	BuildCookRun->SetDLCIncludeEngineContent(true);
		
	BuildCookRun->SetIncrementalCooking(false);
	BuildCookRun->SetCompressed(false);
	BuildCookRun->SetDeployWithUnrealPak(true);

	// HTTP chunk data
	BuildCookRun->SetGenerateHttpChunkData(true);
	BuildCookRun->SetHttpChunkDataReleaseName(AndroidProfileConstants::DLCName);
	{
		FString CloudDir = Params.ArchiveDirectory / TEXT("HTTPchunks/") / AndroidProfileConstants::DLCName;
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

static void CreateAndroidProfiles(const FProfileParameters& Params, FString ProjectPath, ILauncherProfileManagerRef ProfileManager)
{
	const FString ProjectName = FPaths::GetBaseFilename(ProjectPath);
	const FString AppProfileName = ProjectName + TEXT(" - Android APK");
	const FString DLCProfileName = ProjectName + TEXT(" - Android DLC");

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
	SetupAndroidAppProfile(AppProfile, Params, ProjectPath);
	ProfileManager->ChangeProfileName(AppProfile, AppProfileNameUnique);
	ProfileManager->SaveJSONProfile(AppProfile);

	// Add DLC profile
	ILauncherProfileRef DLCProfile = ProfileManager->AddNewProfile();
	SetupAndroidDLCProfile(DLCProfile, Params, ProjectPath);
	ProfileManager->ChangeProfileName(DLCProfile, DLCProfileNameUnique);
	ProfileManager->SaveJSONProfile(DLCProfile);
}

void FAndroidProfileWizard::HandleCreateLauncherProfile(const ILauncherProfileManagerRef& ProfileManager)
{
	const FVector2f WindowSize = FVector2f(940, 540);

	FText WindowTitle = LOCTEXT("CreateAndroidProfileWizardTitle", "Android APK + DLC");
	FString ProjectPath = ProfileManager->GetProjectPath();

	TSharedRef<SWindow> AddProfileWindow =
		SNew(SWindow)
		.Title(WindowTitle)
		.ClientSize(WindowSize)
		.SizingRule(ESizingRule::FixedSize)
		.SupportsMinimize(false).SupportsMaximize(false);

	TSharedRef<SProfileWizardUI> ProfilesDialog =
		SNew(SProfileWizardUI)
		.ProfilePlatform(EProfilePlatform::Android)
		.ProjectPath(ProjectPath)
		.OnCreateProfileEvent(FCreateProfileEvent::CreateStatic(&CreateAndroidProfiles, ProjectPath, ProfileManager));

	AddProfileWindow->SetContent(ProfilesDialog);
	FSlateApplication::Get().AddWindow(AddProfileWindow);
}

#undef LOCTEXT_NAMESPACE
