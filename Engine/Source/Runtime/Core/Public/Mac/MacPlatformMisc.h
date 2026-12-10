// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================================
	MacPlatformMisc.h: Mac platform misc functions
==============================================================================================*/

#pragma once
#include "GenericPlatform/GenericPlatformMisc.h"
#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_8
#include "Mac/MacSystemIncludes.h"
#endif // UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_8

#ifdef __OBJC__
@class Protocol;
#endif

#include "Apple/ApplePlatformMisc.h"

class FMacGPUDescriptor;

/**
* Mac implementation of the misc OS functions
**/
struct FMacPlatformMisc : public FApplePlatformMisc
{
	static CORE_API void PlatformPreInit();
	static CORE_API void PlatformInit();
	static CORE_API void PlatformTearDown();

	UE_FORCEINLINE_HINT static constexpr int32 GetMaxPathLength()
	{
		return MAC_MAX_PATH;
	}

	static const TCHAR* GetPathVarDelimiter()
	{
		return TEXT(":");
	}

	static CORE_API TArray<uint8> GetMacAddress();

	static CORE_API void RequestExit(bool Force, const TCHAR* CallSite = nullptr);
	static CORE_API void RequestExitWithStatus(bool Force, uint8 ReturnCode, const TCHAR* CallSite = nullptr);
	static CORE_API EAppReturnType::Type MessageBoxExt( EAppMsgType::Type MsgType, const TCHAR* Text, const TCHAR* Caption );
	static CORE_API bool CommandLineCommands();
	static CORE_API int32 NumberOfCores();
	static CORE_API int32 NumberOfCoresIncludingHyperthreads();
	static CORE_API void NormalizePath(FString& InPath);
	static CORE_API void NormalizePath(FStringBuilderBase& InPath);
	static CORE_API FString GetPrimaryGPUBrand();
	static CORE_API struct FGPUDriverInfo GetGPUDriverInfo(const FString& DeviceDescription, bool bVerbose = true);
	static CORE_API void GetOSVersions( FString& out_OSVersionLabel, FString& out_OSSubVersionLabel );
	static CORE_API FString GetOSVersion();
	static CORE_API bool HasPlatformFeature(const TCHAR* FeatureName);
	static CORE_API bool GetDiskTotalAndFreeSpace(const FString& InPath, uint64& TotalNumberOfBytes, uint64& NumberOfFreeBytes);
	static CORE_API bool HasSeparateChannelForDebugOutput();
	static CORE_API FString GetBonjourName();

	/** 
	 * Determines the shader format for the plarform
	 *
	 * @return	Returns the shader format to be used by that platform
	 */
	static CORE_API const TCHAR* GetNullRHIShaderFormat();

	/**
	 * Uses cpuid instruction to get the vendor string
	 *
	 * @return	CPU vendor name
	 */
	static CORE_API FString GetCPUVendor();

	/**
	 * Uses cpuid instruction to get the CPU brand string
	 *
	 * @return    CPU brand string
	 */
	static CORE_API FString GetCPUBrand();

	/**
	 * Uses cpuid instruction to get the vendor string
	 *
	 * @return	CPU info bitfield
	 *
	 *			Bits 0-3	Stepping ID
	 *			Bits 4-7	Model
	 *			Bits 8-11	Family
	 *			Bits 12-13	Processor type (Intel) / Reserved (AMD)
	 *			Bits 14-15	Reserved
	 *			Bits 16-19	Extended model
	 *			Bits 20-27	Extended family
	 *			Bits 28-31	Reserved
	 */
	static CORE_API uint32 GetCPUInfo();

	static CORE_API void SetGracefulTerminationHandler();

	/** @return Get the name of the platform specific file manager (Finder) */
	static CORE_API FText GetFileManagerName();

	/**
	 * Returns whether the platform is running on battery power or not.
	 */
	static CORE_API bool IsRunningOnBattery();

	static CORE_API IPlatformChunkInstall* GetPlatformChunkInstall();

	/**
	 * An app bundle keeps the files packaged with it in Contents/Resources, outside
	 * RootDir (Contents/UE), so these look there first, then in RootDir like the generic versions.
	 */
	static CORE_API FString LoadTextFileFromPlatformPackage(const FString& RelativePath);
	static CORE_API bool FileExistsInPlatformPackage(const FString& RelativePath);

	/**
	 * Returns if current < target returns 1, if current > target returns 1, else current == target and returns 0.
	 */
	static CORE_API int32 MacOSXVersionCompare(uint8 Major, uint8 Minor, uint8 Revision);

	/**
	 * Gets a globally unique ID the represents a particular operating system install.
	 */
	static CORE_API FString GetOperatingSystemId();

	static CORE_API FString GetXcodePath();

	/**
	 * Returns if current < target returns 1, if current > target returns 1, else current == target and returns 0.
	 */
	static CORE_API int32 XCodeVersionCompare(uint8 Major, uint8 Minor, uint8 Revision);
	
	static CORE_API bool IsSupportedXcodeVersionInstalled();

#if WITH_EDITOR
	static CORE_API bool IsRunningOnRecommendedMinSpecHardware();
#endif // WITH_EDITOR

	static CORE_API void MergeDefaultArgumentsIntoCommandLine(FString& CommandLine, FString DefaultArguments);
	
	enum class EMacGPUNotification : uint8
	{
		Added,
		RemovalRequested,
		Removed
	};
	
	/** Handle GPU change notifications. */
	static CORE_API void GPUChangeNotification(uint64_t DeviceRegistryID, EMacGPUNotification Notification);
	
	using FGPUDescriptor = FMacGPUDescriptor;

	/** Returns the static list of GPUs in the current machine. */
	static CORE_API TArray<FGPUDescriptor> const& GetGPUDescriptors();
	
	/** Returns the index of the GPU to use or -1 if we should just use the default. */
	static CORE_API int32 GetExplicitRendererIndex();
    
    /** Update the driver monitor statistics for the given GPU - called once a frame by the Mac RHI's, no need to call otherwise - use GetPerformanceStatistics instead. */
    static CORE_API void UpdateDriverMonitorStatistics(int32 DeviceIndex);

	static CORE_API int GetDefaultStackSize();

	/** Updates variables in GMacAppInfo that cannot be initialized before PlatformPostInit() */
	static CORE_API void PostInitMacAppInfoUpdate();

	inline static void ChooseHDRDeviceAndColorGamut(uint32 DeviceId, uint32 DisplayNitLevel, EDisplayOutputFormat& OutputDevice, EDisplayColorGamut& ColorGamut)
	{
		// Match the layer color space in ResizeMetalLayer.
		OutputDevice = EDisplayOutputFormat::HDR_ST2084;
		ColorGamut = EDisplayColorGamut::Rec2020_D65;
	}
};

typedef FMacPlatformMisc FPlatformMisc;

enum EMacModifierKeys
{
	MMK_RightCommand	= 0xF754,
	MMK_LeftCommand		= 0xF755,
	MMK_LeftShift		= 0xF756,
	MMK_CapsLock		= 0xF757,
	MMK_LeftAlt			= 0xF758,
	MMK_LeftControl		= 0xF759,
	MMK_RightShift		= 0xF760,
	MMK_RightAlt		= 0xF761,
	MMK_RightControl	= 0xF762
};
