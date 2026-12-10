// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Extension/CustomUATCommandLaunchExtension.h"
#include "Experimental/BuildServerInterface.h"
#include "BuildSync/BuildInfoHelper.h"
#include "Textures/SlateIcon.h"

#include <atomic>

#define UE_API COMMONLAUNCHEXTENSIONS_API

namespace PlatformInfo
{
	struct FTargetPlatformInfo;
}

class FBuildSyncLaunchExtensionInstance : public ProjectLauncher::FCustomUATCommandLaunchExtensionInstance
{
public:
	FBuildSyncLaunchExtensionInstance( FArgs& InArgs );
	virtual ~FBuildSyncLaunchExtensionInstance();

	virtual void InternalInitialize() override;

	virtual void CustomizeTree( ProjectLauncher::FLaunchProfileTreeData& ProfileTreeData ) override;
	virtual void CustomizeUATCommandLine( FString& InOutCommandLine ) override;
	virtual void CustomizeUATCommandTasks( TArray<FCommandDesc>& InOutCommands, FString& InOutCommandStart ) override;

	virtual void OnUATCommandAdded( ILauncherProfileUATCommandRef UATCommand ) override;
	void OnOtherUATCommandAdded(const ILauncherProfileUATCommandRef& UATCommand);


	virtual void OnValidateProfile() override;
	virtual void OnProjectChanged() override;
	virtual void OnPropertyChanged() override;

	UE_API TArray<FString> GetSelectedBuildBackends() const;

private:
	UE::Zen::Build::FBuildServiceInstance::EConnectionState GetBuildServiceConnectionState() const;
	void OnBuildsRefreshed();
	void RefreshFilteredBuilds();

	void SetBuildType( FString InBuildType );
	FString GetBuildType() const;
	void SetNamedArtifacts( TArray<FString> InNamedArtifacts );
	TArray<FString> GetNamedArtifacts() const;
	void SetPlatformFilter( TArray<FString> InPlatformFilter );
	TArray<FString> GetPlatformFilter() const;
	TArray<FString> GetAvailablePlatformFilters() const;
	TSet<FString> GetPlatformsInBuilds() const;
	FSlateIcon GetPlatformIcon( const FString& Platform ) const;
	TSet<FString> GetBucketPlatforms( const TSharedPtr<FBuildInfoHelper::FBuildInfo>& Build ) const;
	bool MatchesPlatformFilter( const TSharedPtr<FBuildInfoHelper::FBuildInfo>& Build ) const;
	void SetDestinationDirectory(FString InPath);
	FString GetDestinationDirectory() const;

	void AutoSelectBestBuild();
	void AutoSelectNamedArtifacts();
	void AutoSelectPlatformFilter();

	TSharedRef<SWidget> CreateBuildStorageConnectionWidget();
	TSharedRef<SWidget> CreateBuildFilterWidget();
	TSharedRef<SWidget> CreateBuildTypeSelectionWidget();
	TSharedRef<SWidget> CreateNamedArtifactSelectionWidget();
	TSharedRef<SWidget> CreatePlatformFilterWidget();

	void SetSelectedBuild(TSharedPtr<FBuildInfoHelper::FBuildInfo> Build);
	TSharedPtr<FBuildInfoHelper::FBuildInfo> GetSelectedBuild() const;
	TArray<FString> GetAvailableArtifactsForSelectedBuild() const;

	bool GetBuildSuitability( TSharedPtr<FBuildInfoHelper::FBuildInfo> Build, FText* OutReason ) const;
	FText GetBuildCountSummary() const;
	void CacheUnsuitableBuilds();
	
	TSharedPtr<FBuildInfoHelper::FBuildInfo> SelectedBuild;

	TSharedPtr<FBuildInfoHelper> BuildInfo;
	TSharedRef<class FBuildSyncLaunchExtension> Owner;
	TSharedPtr<class SBuildSyncBuildCombo> BuildCombo;
	TArray<FString> CachedNamedArtifacts;
	TArray<FString> CachedPlatformFilter;
	// once set, an empty platform filter means "Any" and is kept when the build list refreshes. changing the profile's cook platforms re-derives the filter
	bool bPlatformFilterInitialised = false;
	TMap<TSharedPtr<FBuildInfoHelper::FBuildInfo>, FText> CachedUnsuitableBuilds;
	TArray<TSharedPtr<FBuildInfoHelper::FBuildInfo>> FilteredBuildInfos;
	int32 NumHiddenPreflights = 0; // builds hidden by RefreshFilteredBuilds, attributed to the first filter that hid them
	int32 NumHiddenUnsuitable = 0;
	int32 NumHiddenBySearch = 0;

	bool bShowPreflights = false;
	bool bShowUnsuitable = false;
	FString FilterText;
	FString DestinationDirectory;

	TSet<const PlatformInfo::FTargetPlatformInfo*> GetCookPlatforms() const;
	TSet<const PlatformInfo::FTargetPlatformInfo*> CachedCookPlatforms;
};


class FBuildSyncLaunchExtension : public ProjectLauncher::FCustomUATCommandLaunchExtension
{
public:
	FBuildSyncLaunchExtension();

	virtual TSharedPtr<ProjectLauncher::FLaunchExtensionInstance> CreateInstanceForProfile( ProjectLauncher::FLaunchExtensionInstance::FArgs& InArgs ) override;
	virtual const TCHAR* GetInternalName() const override;
	virtual FText GetDisplayName() const override;
};

#undef UE_API