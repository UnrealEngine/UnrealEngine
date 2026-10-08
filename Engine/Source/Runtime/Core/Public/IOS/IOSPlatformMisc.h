// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================================
	IOSPlatformMisc.h: iOS platform misc functions
==============================================================================================*/

#pragma once
#include "GenericPlatform/GenericPlatformMisc.h"
#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_8
#include "IOS/IOSSystemIncludes.h"
#endif // UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_8

#ifdef __OBJC__
@class Protocol;
#endif

#include "Apple/ApplePlatformMisc.h"

template <typename FuncType>
class TFunction;

/**
* iOS implementation of the misc OS functions
**/
struct FIOSPlatformMisc : public FApplePlatformMisc
{
    static CORE_API void PlatformPreInit();
	static CORE_API void PlatformInit();
	static CORE_API void PlatformTearDown();
    static CORE_API void PlatformHandleSplashScreen(bool ShowSplashScreen = false);
	static CORE_API const TCHAR* GetPlatformFeaturesModuleName();

	FORCEINLINE static constexpr int32 GetMaxPathLength()
	{
		return IOS_MAX_PATH;
	}

	static CORE_API bool AllowThreadHeartBeat();

	static CORE_API EAppReturnType::Type MessageBoxExt( EAppMsgType::Type MsgType, const TCHAR* Text, const TCHAR* Caption );
	static CORE_API void SetMemoryWarningHandler(void (* Handler)(const FGenericMemoryWarningContext& Context));
	static CORE_API bool HasMemoryWarningHandler();
	static CORE_API bool HasPlatformFeature(const TCHAR* FeatureName);
	static CORE_API bool SetStoredValue(const FString& InStoreId, const FString& InSectionName, const FString& InKeyName, const FString& InValue);
	static CORE_API bool GetStoredValue(const FString& InStoreId, const FString& InSectionName, const FString& InKeyName, FString& OutValue);
	static CORE_API bool DeleteStoredValue(const FString& InStoreId, const FString& InSectionName, const FString& InKeyName);
	static CORE_API bool DeleteStoredSection(const FString& InStoreId, const FString& InSectionName);
	static CORE_API void GetValidTargetPlatforms(class TArray<class FString>& TargetPlatformNames);
	static CORE_API const TCHAR* GamePersistentDownloadDir();
    static CORE_API bool HasSeparateChannelForDebugOutput();

	static CORE_API void RequestExit(bool Force, const TCHAR* CallSite = nullptr);
	static CORE_API void RequestExitWithStatus(bool Force, uint8 ReturnCode, const TCHAR* CallSite = nullptr);

	UE_DEPRECATED(4.21, "Use GetDeviceVolume, it is now callable on all platforms.")
	static CORE_API int GetAudioVolume();

	static CORE_API bool AreHeadphonesPluggedIn();
	static CORE_API int GetBatteryLevel();
	static CORE_API bool IsRunningOnBattery();
	static CORE_API float GetDeviceTemperatureLevel();
	static CORE_API EDeviceThermalState GetDeviceThermalState();
	static CORE_API EDeviceScreenOrientation GetDeviceOrientation();
	// The OS sensor owns the orientation here, so simulating one would report a value the device is not actually in.
	static void SetSimulatedDeviceOrientation(EDeviceScreenOrientation NewDeviceOrientation) = delete;
	static CORE_API void SetAllowedDeviceOrientation(EDeviceScreenOrientation NewAllowedDeviceOrientation);
	static CORE_API int32 GetDeviceVolume();
	static CORE_API void SetBrightness(float Brightness);
	static CORE_API float GetBrightness();
	static bool SupportsBrightness() { return true; }
    static CORE_API bool IsInLowPowerMode();

	// These two functions can be used to see if we're in designed for ipad mode explicltly
	// on vision os or mac. This check may not be valid in the future, but will do the trick for now
	static CORE_API bool IsDesignedForIpadOnVisionOS();
	static CORE_API bool IsDesignedForIpadOnMacOS();

	//////// Notifications
	static CORE_API void RegisterForRemoteNotifications();
	static CORE_API bool IsRegisteredForRemoteNotifications();
	static CORE_API void UnregisterForRemoteNotifications();
	// Check if notifications are allowed if min iOS version is < 10
	UE_DEPRECATED(4.21, "IsAllowedRemoteNotifications is deprecated. Use FIOSLocalNotificationService::CheckAllowedNotifications instead.")
	static CORE_API bool IsAllowedRemoteNotifications();
	static CORE_API void SetBadgeCount(int32 Count);

	enum EIOSAuthNotificationStatus
	{
		NotDetermined,
		Denied,
		Authorized,
		Provisional,
		Ephemeral,
		Unknown
	};
	static CORE_API EIOSAuthNotificationStatus GetNotificationAuthorizationStatus();
    
	static CORE_API FString GetPendingActivationProtocol();
	
    static CORE_API bool IsEntitlementEnabled(const char *EntitlementToCheck);
	
	static CORE_API class IPlatformChunkInstall* GetPlatformChunkInstall();

	static CORE_API bool SupportsForceTouchInput();

	static CORE_API void PrepareMobileHaptics(EMobileHapticsType Type);
	static CORE_API void TriggerMobileHaptics();
	static CORE_API void ReleaseMobileHaptics();

	static CORE_API void ShareURL(const FString& URL, const FText& Description, int32 LocationHintX, int32 LocationHintY);

	static CORE_API FString LoadTextFileFromPlatformPackage(const FString& RelativePath);
	static CORE_API bool FileExistsInPlatformPackage(const FString& RelativePath);

	static CORE_API void EnableVoiceChat(bool bEnable);
	static CORE_API bool IsVoiceChatEnabled();
	static CORE_API bool HasRecordPermission();

	/**
	 * Tri-state microphone (Apple "record") permission query, parallel to GetNotificationAuthorizationStatus.
	 * HasRecordPermission can't distinguish "user explicitly denied" from "user has never been asked", which
	 * callers need in order to decide between triggering the OS popup and opening app settings.
	 */
	enum class EIOSAuthMicrophonePermissionStatus : uint8
	{
		NotDetermined,
		Denied,
		Granted,
		Unknown
	};
	static CORE_API EIOSAuthMicrophonePermissionStatus GetMicrophonePermissionStatus();

	//////// Platform specific
	static CORE_API int GetDefaultStackSize();
	static CORE_API void HandleLowMemoryWarning();
	static CORE_API bool IsPackagedForDistribution();
	/**
	 * Implemented using UIDevice::identifierForVendor,
	 * so all the caveats that apply to that API call apply here.
	 */
	static CORE_API FString GetDeviceId();
	static CORE_API FString GetOSVersion();
	static CORE_API FString GetUniqueAdvertisingId();

	// bInIncludeFreeable determines whether to use the "Important" iOS free space value or the actual free space (Capacity). 
	// The "Important" value is almost certainly what you want - but it's slow (upwards of 100ms).
	static CORE_API bool GetDiskTotalAndFreeSpace(const FString& InPath, uint64& OutTotalNumberOfBytes, uint64& OutNumberOfFreeBytes, bool bInIncludeFreeable = true);
	
	static CORE_API void RequestStoreReview();

	static CORE_API bool IsUpdateAvailable();
	
	// GetIOSDeviceType is deprecated in 4.26 and is no longer updated. See below.
	enum EIOSDevice
	{
		// add new devices to the top, and add to IOSDeviceNames below!
		IOS_IPhone4,
		IOS_IPhone4S,
		IOS_IPhone5, // also the IPhone5C
		IOS_IPhone5S,
		IOS_IPodTouch5,
		IOS_IPodTouch6,
		IOS_IPad2,
		IOS_IPad3,
		IOS_IPad4,
		IOS_IPadMini,
		IOS_IPadMini2, // also the iPadMini3
		IOS_IPadMini4,
		IOS_IPadAir,
		IOS_IPadAir2,
		IOS_IPhone6,
		IOS_IPhone6Plus,
		IOS_IPhone6S,
		IOS_IPhone6SPlus,
        IOS_IPhone7,
        IOS_IPhone7Plus,
		IOS_IPhone8,
		IOS_IPhone8Plus,
		IOS_IPhoneX,
		IOS_IPadPro,
		IOS_AppleTV,
		IOS_AppleTV4K,
		IOS_IPhoneSE,
		IOS_IPadPro_129,
		IOS_IPadPro_97,
		IOS_IPadPro_105,
		IOS_IPadPro2_129,
		IOS_IPad5,
        IOS_IPhoneXS,
        IOS_IPhoneXSMax,
        IOS_IPhoneXR,
		IOS_IPhone11,
		IOS_IPhone11Pro,
		IOS_IPhone11ProMax,
		IOS_IPad6,
		IOS_IPadPro_11,
		IOS_IPadPro3_129,
        IOS_IPadAir3,
        IOS_IPadMini5,
		IOS_IPodTouch7,
		IOS_IPad7,
		IOS_IPhoneSE2,
		IOS_IPadPro2_11,
		IOS_IPadPro4_129,

		// We can use the entries below for any iOS devices released during the hotfix cycle
		// They should be moved to real device enum above these values in the next full release.
		IOS_NewDevice1,
		IOS_NewDevice2,
		IOS_NewDevice3,
		IOS_NewDevice4,
		IOS_NewDevice5,
		IOS_NewDevice6,
		IOS_NewDevice7,
		IOS_NewDevice8,

		IOS_RealityPro,
		
		IOS_Unknown,
	};

	UE_DEPRECATED(4.26, "Use GetDefaultDeviceProfileName() which uses the [IOSDeviceMappings] entries in BaseDeviceProfiles.ini and can be updated to support newly released devices.")
	static CORE_API EIOSDevice GetIOSDeviceType();

	static CORE_API const TCHAR* GetDefaultDeviceProfileName();

	static CORE_API FString GetCPUVendor();
	static CORE_API FString GetCPUBrand();
	static CORE_API void GetOSVersions(FString& out_OSVersionLabel, FString& out_OSSubVersionLabel);
	static CORE_API int32 IOSVersionCompare(uint8 Major, uint8 Minor, uint8 Revision);
	static CORE_API FString GetProjectVersion();
	static CORE_API FString GetBuildNumber();

    /**
     * @return true if the app is able to refresh in the background
     */
    static CORE_API bool IsBackgroundAppRefreshAvailable();

    /**
     * Open the Settings app at the Notification page for this app.
     */
    static CORE_API void OpenAppNotificationSettings();
	
    /**
     * Open the app's custom settings in the Settings App.
     */
    static CORE_API void OpenAppCustomSettings();

	static CORE_API void SetGracefulTerminationHandler();
	static CORE_API void SetCrashHandler(void(*CrashHandler)(const FGenericCrashContext& Context));

	static bool SupportsDeviceCheckToken()
	{
		return true;
	}

	static CORE_API bool RequestDeviceCheckToken(TFunction<void(const TArray<uint8>&)> QuerySucceededFunc, TFunction<void(const FString&, const FString&)> QueryFailedFunc);
	
   
	FORCEINLINE static void ChooseHDRDeviceAndColorGamut(uint32 DeviceId, uint32 DisplayNitLevel, EDisplayOutputFormat& OutputDevice, EDisplayColorGamut& ColorGamut)
	{
		// Output PQ-encoded Rec. 2020 to match PF_PLATFORM_HDR_0 in FMetalDynamicRHI
		// and the layer color space in ResizeMetalLayer.
		OutputDevice = (DisplayNitLevel == 1000) ? EDisplayOutputFormat::HDR_ACES_1000nit_ST2084 : EDisplayOutputFormat::HDR_ACES_2000nit_ST2084;
		ColorGamut = EDisplayColorGamut::Rec2020_D65;
	}

	static CORE_API float GetVirtualKeyboardInputHeight();
	
	static CORE_API FString GetTimeZoneId();

	static CORE_API int32 GetMaxRefreshRate();

    // added these for now because Crashlytics doesn't properly break up different callstacks all ending in UE_LOGF(LogXXX, Fatal, ...)
    static CORE_API FORCENOINLINE CA_NO_RETURN void GPUAssert();
    static CORE_API FORCENOINLINE CA_NO_RETURN void MetalAssert();

	static CORE_API bool CPUHasHwCrcSupport();
	static CORE_API bool CPUHasHwAesSupport();

	UE_DEPRECATED(6.0, "GetDiscardableCacheDir() is deprecated, please use FPlatformProcess::UserCachesDir() instead.")
	static CORE_API FString GetDiscardableCacheDir();

#if !UE_BUILD_SHIPPING
	static CORE_API bool IsConsoleOpen();
#endif

	static CORE_API const class TMap<FString, FString>& GetConfigRuleVars();
};

typedef FIOSPlatformMisc FPlatformMisc;
