// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "Interfaces/ITargetDevice.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

class ITargetPlatform;
class ITargetPlatformControls;
class ITargetPlatformSettings;

DECLARE_MULTICAST_DELEGATE(FOnTargetPlatformsInvalidated);

/** Fired once per ITargetPlatform as it is created, for state that has to be pushed into each one. */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnTargetPlatformCreated, ITargetPlatform*);

/**
 * Module for the target platform manager
 */
class ITargetPlatformManagerModule
	: public IModuleInterface
{
public:

	static FORCEINLINE ITargetPlatformManagerModule* Get()
	{
		ITargetPlatformManagerModule* Module = FModuleManager::LoadModulePtr<ITargetPlatformManagerModule>("TargetPlatform");
		if (Module)
		{
			Module->Initialize();
		}
		return Module;
	}

	/**
	 * Finds an audio format with the specified name.
	 *
	 * @param Name Name of the format to find.
	 * @return The audio format, or nullptr if not found.
	 */
	virtual const class IAudioFormat* FindAudioFormat( FName Name ) = 0;

	/**
	 * Finds a PhysX format with the specified name.
	 *
	 * @param Name Name of the format to find.
	 * @return The PhysX format, or nullptr if not found.
	 */
	virtual const class IPhysXCooking* FindPhysXCooking( FName Name ) = 0;

	/**
	 * Finds a shader format with the specified name.
	 *
	 * @param Name Name of the format to find.
	 * @return The shader format, or nullptr if not found.
	 */
	virtual const class IShaderFormat* FindShaderFormat( FName Name ) = 0;

	/**
	 * Finds a texture format with the specified name.
	 *
	 * @param Name Name of the format to find.
	 * @return The texture format, or nullptr if not found.
	 */
	virtual const class ITextureFormat* FindTextureFormat( FName Name ) = 0;

	/**
	 * Finds a target device by identifier.
	 *
	 * @param DeviceId The device identifier.
	 * @return The target device, or nullptr if not found.
	 */
	virtual ITargetDevicePtr FindTargetDevice( const FTargetDeviceId& DeviceId ) = 0;

	/**
	 * Finds a target platform by name.
	 *
	 * @param Name The target platform's short or long name.
	 * @return The target platform, or nullptr if not found.
	 */
	virtual ITargetPlatform* FindTargetPlatform( FStringView Name ) = 0;

	/**
	 * Finds a target platform by name.
	 *
	 * @param Name The target platform's short or long name.
	 * @return The target platform, or nullptr if not found.
	 */
	virtual ITargetPlatform* FindTargetPlatform(FName Name) = 0;

	/**
	 * Finds a target platform by name.
	 *
	 * @param Name The target platform's short or long name.
	 * @return The target platform, or nullptr if not found.
	 */
	virtual ITargetPlatform* FindTargetPlatform(const TCHAR* Name) = 0;

	/**
	 * Finds a target platform by looking for one that supports a given value for a generic type of support
	 *
	 * @param Name SupportClass The type of support needed (like "ShaderFormat")
	 * @param RequiredSupportValue The value of the supported type that is needed
	 * @return The target platform, or nullptr if not found.
	 */
	virtual ITargetPlatform* FindTargetPlatformWithSupport(FName SupportType, FName RequiredSupportedValue) = 0;

	/**
	 * Finds the settings of a target platform that supports a given value for a generic type of support.
	 *
	 * Prefer this over FindTargetPlatformWithSupport when only the settings are needed. Support queries
	 * and per-platform config lookups require no SDK and no devices, so this avoids creating the
	 * TargetPlatformControls - and therefore the SDK validation and device discovery - of every ini
	 * platform that has to be examined to answer the question.
	 *
	 * Custom platforms declared in [CustomTargetPlatforms] are not covered by that: their modules
	 * create Settings and Controls together, so answering this can still build theirs. Like any other
	 * Controls creation, that requires the game thread.
	 *
	 * @param SupportType The type of support needed (like "ShaderFormat")
	 * @param RequiredSupportedValue The value of the supported type that is needed
	 * @return The target platform's settings, or nullptr if not found.
	 */
	virtual ITargetPlatformSettings* FindTargetPlatformSettingsWithSupport(FName SupportType, FName RequiredSupportedValue) = 0;

	/**
	 * Return the list of platforms which we need to support when cooking (only set when actually cooking)
	 *
	 * @return Collection of platforms.
	 */
	UE_DEPRECATED(5.1, "Use GetActiveTargetPlatforms instead of GetCookingTargetPlatforms")
	virtual const TArray<ITargetPlatform*>& GetCookingTargetPlatforms() = 0;

	/**
	 * Return the list of the ITargetPlatforms that we want to build data for.
	 *
	 * @return Collection of platforms.
	 */
	virtual const TArray<ITargetPlatform*>& GetActiveTargetPlatforms() = 0;

	/**
	 * Returns the list of all IAudioFormats that were located in DLLs.
	 *
	 * @return Collection of audio formats.
	 */
	virtual const TArray<const class IAudioFormat*>& GetAudioFormats() = 0;

	/**
	 * Returns the list of all IPhysXCooking that were located in DLLs.
	 *
	 * @return Collection of PhysX formats.
	 */
	virtual const TArray<const class IPhysXCooking*>& GetPhysXCooking() = 0;

	/**
	 * Returns the target platform that is currently running.
	 *
	 * Note: This method only returns a Target Platform when WITH_EDITOR.
	 *
	 * @return Running target platform.
	 */
	virtual ITargetPlatform* GetRunningTargetPlatform() = 0;

	/**
	 * Returns the list of all ITextureFormats that were located in DLLs.
	 *
	 * @return Collection of shader formats.
	 */
	virtual const TArray<const class IShaderFormat*>& GetShaderFormats() = 0;

	/**
	 * Returns the list of all ITargetPlatforms that were located in DLLs.
	 *
	 * @return Collection of platforms.
	 */
	virtual const TArray<ITargetPlatform*>& GetTargetPlatforms() = 0;
	virtual const TArray<ITargetPlatformControls*>& GetTargetPlatformControls() = 0;
	virtual const TArray<ITargetPlatformSettings*>& GetTargetPlatformSettings() = 0;

	/**
	 * Returns the list of all ITextureFormats that were located in DLLs.
	 *
	 * @return Collection of texture formats.
	 */
	UE_DEPRECATED(5.6, "Not thread safe, use FindTextureFormat")
	TArray<const class ITextureFormat*> GetTextureFormats() { return {}; }

	/**
	 * Determine if there were errors during the initialization of the platform manager.
	 *
	 * @param OutErrorMessages Optional pointer to an FString that will have the error messages appended to it.
	 * @return True if there were errors during the initialization of the platform manager, False otherwise.
	 */
	virtual bool HasInitErrors(FString* OutErrorMessages) const = 0;
	
	/**
	 * Invalidates the target platform module.
	 *
	 * Invalidate should be called if any TargetPlatform modules get loaded/unloaded/reloaded during 
	 * runtime to give the implementation the chance to rebuild all its internal states and caches.
	 */
	virtual void Invalidate() = 0;

	/**
	 * Checks whether we should only build formats that are actually required for use by the runtime.
	 *
	 * @return true if formats are restricted, false otherwise.
	 */
	virtual bool RestrictFormatsToRuntimeOnly() = 0;

	/**
	 * Gets the shader format version for the specified shader.
	 *
	 * @param Name Name of the shader format to get the version for.
	 * @return Version number.
	 */
	virtual uint32 ShaderFormatVersion(FName Name) = 0;

	/**
	 * Allows changes to environment for a given platform
	 */
	UE_DEPRECATED(5.8, "Deprecated, please use SetupEnvironmentVariables instead")
	virtual bool UpdatePlatformEnvironment(const FString& PlatformName, TArray<FString> &Keys, TArray<FString> &Values) final { return false;};

	/**
	 * Allows changes to the environment
	 */
	virtual void SetupEnvironmentVariables(TArray<FString>& EnvVarNames, const TArray<FString>& EnvVarValues) = 0;

	/** A callback that holders of ITargetPlatform* must subscribe to to be notified of when the ITargetPlatform* has been invalidated and should be requeried from e.g. FindTargetPlatform */
	virtual FOnTargetPlatformsInvalidated& GetOnTargetPlatformsInvalidatedDelegate() = 0;

	/**
	 * A callback fired for each ITargetPlatform as it is created.
	 *
	 * Platforms are created on demand, so anything that needs to push state into every target platform
	 * has to do it here rather than by iterating GetTargetPlatforms() once - that would both force
	 * every platform to be created and miss any created later.
	 *
	 * Note this fires when a platform's controls are created, not its settings. A platform whose SDK is
	 * missing, or whose controls module is absent, gets an ITargetPlatformSettings and no callback - so
	 * this is not a way to see every platform that has settings. It hands out the merged
	 * ITargetPlatform rather than ITargetPlatformControls deliberately: a [CustomTargetPlatforms]
	 * module registers merged platforms without registering controls, so the merged list is the only
	 * complete one.
	 *
	 * This only covers platforms created from now on. Pair it with GetCreatedTargetPlatforms to
	 * catch the ones that already exist.
	 *
	 * Only broadcast on the game thread, which is asserted at the broadcast site. That is a constraint
	 * imposed by the current subscribers rather than something inherent - a subscriber that needs to
	 * cope with on-demand creation from a worker thread should defer its own work.
	 */
	virtual FOnTargetPlatformCreated& GetOnTargetPlatformCreatedDelegate() = 0;

	/**
	 * The target platforms that have been created so far, without causing any more to be created.
	 *
	 * Unlike GetTargetPlatforms this is not the set of platforms that could exist - it is whatever has
	 * been demanded up to now, so it is only meaningful alongside
	 * GetOnTargetPlatformCreatedDelegate.
	 */
	virtual TArray<ITargetPlatform*> GetCreatedTargetPlatforms() = 0;
	/**
	 * After installing an SDK with Turnkey, this will refresh the TargetPlatform, find devices, etc
	 */
	virtual bool UpdateAfterSDKInstall(FName TargetPlatformName) = 0;


	/** Virtual destructor. */
	~ITargetPlatformManagerModule() = default;

private:
	/**
	 * Performs all module setup (SDK validation, platform discovery, format loading), called after the module is 
	 * loaded and before any other methods are used.
	 * Separating this from construction allows the async UBT process (kicked off via FDelayedAutoRegisterHelper)
	 * more time to finish before we block waiting for it.
	 */
	virtual void Initialize() = 0;
};
