// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "ILauncherProfileManager.h"
#include "Templates/SharedPointer.h"
#include "Misc/DataDrivenPlatformInfoRegistry.h"

#define UE_API PROJECTLAUNCHER_API



namespace PlatformInfo
{
	struct FTargetPlatformInfo;
};

class ITargetDeviceProxyManager;
class ITargetDeviceProxy;
class ILauncher;
struct FTargetInfo;

namespace ProjectLauncher
{
	enum class EContentScheme : uint8
	{
		PakFiles,
		ZenStreaming,
		ZenPakStreaming,
		DevelopmentPackage,
		LooseFiles,
		CookOnTheFly,
		MAX
	};
	TArray<EContentScheme> GetAllContentSchemes();
	FText GetContentSchemeDisplayName(EContentScheme ContentScheme);
	FText GetContentSchemeToolTip(EContentScheme ContentScheme);
	FText GetProfileLaunchErrorMessage(ILauncherProfilePtr Profile, bool bWithAnnotations = false );
	const TCHAR* LexToString( const ProjectLauncher::EContentScheme& ContentScheme);
	bool LexTryParseString( ProjectLauncher::EContentScheme& OutContentScheme, const TCHAR* String );

	enum class EProfileType : uint8
	{
		Invalid,
		Basic,
		Custom,
		Advanced,
	};

	struct FLaunchLogMessage
	{
		TSharedRef<FString> Message;
		ELogVerbosity::Type Verbosity;

		FLaunchLogMessage(const FString& InMessage, ELogVerbosity::Type InVerbosity)
			: Message(MakeShared<FString>(InMessage))
			, Verbosity(InVerbosity)
		{}
	};

	struct FProjectSettings
	{
		// whether this project is the one that is currently open in the editor
		bool bIsCurrentEditorProject = false;

		// whether Zen Store is enabled via the project settings - in this case, we can't use Loose Files
		bool bUseZenStore = false;

		// whether Io Store is enabled via the project settings - we can only use zen workflows when this is enabled
		bool bUseIoStore = false;

		// whether a workspace will be created automatically when using Zen Pak streaming
		bool bHasAutomaticZenPakStreamingWorkspaceCreation = false;

		// whether Zen Server is allowed to accept connections from remote machines (i.e. console devkits, phones etc)
		bool bAllowRemoteNetworkService = false;

		// default build target name
		FString DefaultBuildTargetName;

		FConfigCacheIni* Config = nullptr;
	};


	DECLARE_DELEGATE_OneParam(FOnProfileClicked, const ILauncherProfilePtr&)

	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnSelectedProfileChanged, const ILauncherProfilePtr& /*new*/, const ILauncherProfilePtr& /*old*/)
	DECLARE_MULTICAST_DELEGATE(FOnSelectedProjectChanged)
	DECLARE_MULTICAST_DELEGATE(FOnBuildTargetChanged)
	DECLARE_MULTICAST_DELEGATE(FOnSelectedPlatformChanged)

	extern bool bUseFriendlyBuildTargetSelection;

	class FModel : public TSharedFromThis<FModel>
	{
	public:
		UE_API FModel(const TSharedRef<ITargetDeviceProxyManager>& InDeviceProxyManager, const TSharedRef<ILauncher>& InLauncher, const TSharedRef<ILauncherProfileManager>& InProfileManager);
		UE_API ~FModel();


		const TSharedRef<ITargetDeviceProxyManager>& GetDeviceProxyManager() const
		{
			return DeviceProxyManager;
		}

		const TSharedRef<ILauncher>& GetLauncher() const
		{
			return Launcher;
		}

		const TSharedRef<ILauncherProfileManager>& GetProfileManager() const
		{
			return ProfileManager;
		}


		const TArray<ILauncherProfilePtr>& GetAllProfiles() const
		{
			return AllProfiles;
		}

		ILauncherProfilePtr GetBasicLaunchProfile() const
		{
			return BasicLaunchProfile;
		}

		const ILauncherProfilePtr& GetSelectedProfile() const
		{
			return SelectedProfile;
		}

		FOnSelectedProfileChanged& OnProfileSelected()
		{
			return ProfileSelectedDelegate;
		}

		UE_API void SelectProfile(const ILauncherProfilePtr& Profile);
		UE_API void SortProfiles();

		UE_API EProfileType GetProfileType(const ILauncherProfileRef& Profile) const;
		UE_API bool IsAdvancedProfile(const ILauncherProfileRef& Profile) const;
		UE_API bool IsBasicLaunchProfile( const ILauncherProfilePtr& Profile ) const;

		UE_API ILauncherProfileRef CreateCustomProfile( const TCHAR* Name );
		UE_API ILauncherProfileRef CreateBasicLaunchProfile();
		UE_API ILauncherProfilePtr CloneCustomProfile(const ILauncherProfileRef& Profile);

		UE_API const ILauncherProfileRef GetDefaultBasicLaunchProfile() const;
		UE_API const ILauncherProfileRef GetDefaultCustomLaunchProfile() const;

		UE_API EContentScheme DetermineProfileContentScheme(const ILauncherProfileRef& Profile) const;
		UE_API void SetProfileContentScheme(EContentScheme ContentScheme, const ILauncherProfileRef& Profile, bool bWantToCook = true, ELauncherProfileDeploymentModes::Type DefaultDeploymentMode = ELauncherProfileDeploymentModes::CopyToDevice);

		UE_API TSharedPtr<FLaunchLogMessage> AddLogMessage( const FString& InMessage, ELogVerbosity::Type InVerbosity = ELogVerbosity::Log );
		UE_API void ClearLogMessages();
		int32 GetNumLogMessages() const { return LaunchLogMessages.Num(); }


		static UE_API const PlatformInfo::FTargetPlatformInfo* GetPlatformInfo(const ILauncherProfilePtr& Profile);
		static UE_API const PlatformInfo::FTargetPlatformInfo* GetPlatformInfo(FName PlatformName, const FTargetInfo& BuildTargetInfo);

		static UE_API bool IsHostPlatform(const ILauncherProfilePtr& Profile);
		static UE_API bool IsHostPlatform(FName PlatformName);

		UE_API FTargetInfo GetBuildTargetInfo( FString BuildTargetName, const FString& ProjectPath );
		UE_API FTargetInfo GetBuildTargetInfo( const ILauncherProfileRef& Profile );

		static UE_API TSharedPtr<ITargetDeviceProxy> GetDeviceProxy(const ILauncherProfileRef& Profile);
		UE_API void UpdatedCookedPlatformsFromDeployDeviceProxy(const ILauncherProfileRef& Profile, TSharedPtr<ITargetDeviceProxy> DeviceProxy = nullptr);
		UE_API void UpdateCookedPlatformsFromBuildTarget(const ILauncherProfileRef& Profile);

		static UE_API FString GetVanillaPlatformName( const FString& PlatformName );
		static UE_API FString GetBuildTargetPlatformName( const FString& PlatformName, const FTargetInfo& BuildTargetInfo );

		UE_API const FProjectSettings GetProjectSettings( const FString& ProjectPath );
		UE_API const FProjectSettings GetProjectSettings( const ILauncherProfileRef& Profile );

		UE_API const TCHAR* GetConfigSection() const;
		UE_API const FString& GetConfigIni() const;

		UE_API bool AreExtensionsEnabled() const;

		UE_API TArray<FString> GetAvailableProjectMapNames( const FString& InProjectPath, bool bIncludeNonContentDirMaps = false);
		UE_API TArray<FString> GetAvailableProjectMapPaths( const FString& InProjectPath, bool bIncludeNonContentDirMaps = false);
		UE_API TArray<FString> GetAvailableEngineMapNames();
		UE_API TArray<FString> GetAvailableEngineMapPaths();

	private:
		FString ConfigFileName;

		UE_API void LoadConfig();
		UE_API void SaveConfig();

		UE_API void HandleProfileManagerProfileAdded(const ILauncherProfileRef& Profile);
		UE_API void HandleProfileManagerProfileRemoved(const ILauncherProfileRef& Profile);
		UE_API void HandleDeviceProxyAdded(const TSharedRef<ITargetDeviceProxy>& DeviceProxy );
		UE_API void HandleDeviceProxyRemoved(const TSharedRef<ITargetDeviceProxy>& DeviceProxy );

		UE_API void ReadProjectSettingsFromConfig( FConfigCacheIni& InConfig, const FString& InProjectPath, FProjectSettings& OutResult );

		UE_API void OnModifyLaunchCommandLine( const ILauncherProfileRef& InProfile, FString& InOutCommandLine );
		UE_API void OnModifyAutomatedTestCommandLine( const ILauncherProfileAutomatedTestRef& InAutomatedTest, const ILauncherProfileRef& InProfile, FString& InOutCommandLine );


		UE_API TArray<FString> GetAndCacheMapPaths(const FString& InOptionalProjectPath, bool bIncludeNonContentDirMaps = false);

		TSharedRef<ITargetDeviceProxyManager> DeviceProxyManager;
		TSharedRef<ILauncher> Launcher;
		TSharedRef<ILauncherProfileManager> ProfileManager;

		ILauncherProfilePtr SelectedProfile;
		TArray<ILauncherProfilePtr> AllProfiles;
		ILauncherProfilePtr BasicLaunchProfile;
		bool bHasSetBasicLaunchProfilePlatform = false;

		friend class FLaunchLogTextLayoutMarshaller;
		TArray<TSharedPtr<FLaunchLogMessage>> LaunchLogMessages;

		TMap<FString,FProjectSettings> CachedProjectSettings;
		TMap<FString,TArray<FString>> CachedMapPaths;

		FOnSelectedProfileChanged ProfileSelectedDelegate;
		FOnSelectedPlatformChanged PlatformChangedDelegate;

		ILauncherProfilePtr DefaultBasicLaunchProfile;
		ILauncherProfilePtr DefaultCustomLaunchProfile;
	};
}

#undef UE_API
