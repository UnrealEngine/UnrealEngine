// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Guid.h"
#include "Containers/Map.h"
#include "ILauncherDeviceGroup.h"
#include "ILauncherProfileLaunchRole.h"
#include "ILauncherProfileAutomatedTest.h"
#include "ILauncherProfileBuildCookRun.h"

DECLARE_LOG_CATEGORY_EXTERN(LogLauncherProfile, Log, All);

class Error;
class FJsonObject;
class ILauncherProfile;
class ILauncherSimpleProfile;


/** Type definition for shared pointers to instances of ILauncherProfile. */
typedef TSharedPtr<class ILauncherSimpleProfile> ILauncherSimpleProfilePtr;

/** Type definition for shared references to instances of ILauncherProfile. */
typedef TSharedRef<class ILauncherSimpleProfile> ILauncherSimpleProfileRef;

/**
* Interface for simple launcher profile.
*/
class ILauncherSimpleProfile
{
public:

	/**
	 * Gets the device name this profile is for.
	 *
	 * @return Device Name.
	 */
	virtual const FString& GetDeviceName() const = 0;

	/**
	 * Gets the device variant to use when deploying and launching.
	 *
	 * @return Device Variant name.
	 * @see SetDeviceVariant
	 */
	virtual FName GetDeviceVariant() const = 0;

	/**
	 * Gets the name of the build configuration.
	 *
	 * @return Build configuration name.
	 * @see SetBuildConfigurationName
	 */
	virtual EBuildConfiguration GetBuildConfiguration() const = 0;

	/**
	 * Gets the selected cook mode.
	 *
	 * @return Cook mode.
	 */
	virtual ELauncherProfileCookModes::Type GetCookMode() const = 0;

	/**
	* Loads the simple profile from the specified file.
	*
	* @return true if the profile was loaded, false otherwise.
	*/
	virtual bool Load(const FJsonObject& Object) = 0;

	/**
	* Saves the simple profile to the specified file.
	*
	* @return true if the profile was saved, false otherwise.
	*/
	virtual void Save(TJsonWriter<>& Writer) = 0;

	/**
	 * Updates the device name.
	 *
	 * @param InDeviceName The new device name.
	 */
	virtual void SetDeviceName(const FString& InDeviceName) = 0;

	/**
	 * Sets the device variant.
	 *
	 * @param InVariant The variant to set.
	 * @see GetDeviceVariant
	 */
	virtual void SetDeviceVariant(FName InVariant) = 0;

	/**
	 * Sets the build configuration.
	 *
	 * @param InConfiguration The build configuration name to set.
	 * @see GetBuildConfigurationName
	 */
	virtual void SetBuildConfiguration(EBuildConfiguration InConfiguration) = 0;

	/**
	 * Sets the cook mode.
	 *
	 * @param InMode The cook mode.
	 * @see GetCookMode
	 */
	virtual void SetCookMode(ELauncherProfileCookModes::Type InMode) = 0;

	/** Sets all profile settings to their defaults. */
	virtual void SetDefaults() = 0;

public:

	/**
	* Virtual destructor.
	*/
	virtual ~ILauncherSimpleProfile() = default;
};


/** Type definition for shared pointers to instances of ILauncherProfile. */
typedef TSharedPtr<class ILauncherProfile> ILauncherProfilePtr;

/** Type definition for shared references to instances of ILauncherProfile. */
typedef TSharedRef<class ILauncherProfile> ILauncherProfileRef;


/**
 * Delegate type for changing the device group to deploy to.
 *
 * The first parameter is the selected device group (or NULL if the selection was cleared).
 */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnLauncherProfileDeployedDeviceGroupChanged, const ILauncherDeviceGroupPtr&)

/** Delegate type for a change in project */
DECLARE_MULTICAST_DELEGATE(FOnProfileProjectChanged);


/** Delegate type for a UAT command */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnLauncherProfileUATCommandChanged, const ILauncherProfileUATCommandRef&)



/** Delegate type for detecting if cook is finished
 *	Used when cooking from the editor.  Specific cook task will wait for the cook to be finished by the editor
 */
DECLARE_DELEGATE_RetVal(bool, FIsCookFinishedDelegate);

/**
 * Delegate type used to callback if the cook has been canceled
 * only used for cook by the book in editor
 */
DECLARE_DELEGATE(FCookCanceledDelegate);

/**
 * Interface for launcher profile.
 */
class ILauncherProfile
{
public:

	/**
	 * Gets the unique identifier of the profile.
	 *
	 * @return The profile identifier.
	 */
	virtual FGuid GetId( ) const = 0;

	/**
	* Gets the file name for serialization.
	*
	* @return The file name.
	*/
	virtual FString GetFileName( ) const = 0;

	/**
	* Gets the full file path for serialization.
	*
	* @return The file path.
	*/
	virtual FString GetFilePath() const = 0;

	/**
	 * Gets the human readable name of the profile.
	 *
	 * @return The profile name.
	 */
	virtual FString GetName( ) const = 0;

	/**
	 * Gets the human readable description of the profile.
	 *
	 * @return The profile description.
	 */
	virtual FString GetDescription() const = 0;

	/**
	 * Checks whether the last validation yielded any error.
	 *
   	 * @param UATCommand Optional UAT command associated with this error
	 * @return true if the any error is present, false otherwise.
	 */
	virtual bool HasValidationError(ILauncherProfileUATCommandPtr UATCommand = nullptr) const = 0;

	/**
	 * Checks whether the last validation yielded the specified error.
	 *
	 * @param Error The validation error to check for.
   	 * @param UATCommand Optional UAT command associated with this error
	 * @return true if the error is present, false otherwise.
	 */
	virtual bool HasValidationError( ELauncherProfileValidationErrors::Type Error, ILauncherProfileUATCommandPtr UATCommand = nullptr ) const = 0;




	/**
	 * Add a custom error. This will prevent launching
	 * 
	 * @param UniqueId Unique identifier for this error
	 * @param Text Localized string describing this error
 	 * @param UATCommand Optional UAT command associated with this error
	 */
	virtual void AddCustomError( const FString& UniqueId, const FText& Text, ILauncherProfileUATCommandPtr UATCommand = nullptr ) = 0;


	/**
	 * Checks whether this profile has the given custom error
	 *
	 * @param UniqueId Unique identifier for this error
	 */
	virtual bool HasCustomError( const FString& UniqueId, ILauncherProfileUATCommandPtr UATCommand = nullptr ) const = 0;

	/**
	 * Gets the localized string representation of the given error
	 * 
	 * @param UniqueId
	 * @returns Localized string describing this error, or empty text if we don't have it
	 */
	virtual FText GetCustomErrorText( const FString& UniqueId, ILauncherProfileUATCommandPtr UATCommand = nullptr ) const = 0;

	/**
	 * Gets all custom errors in this profile
	 * 
	 * @returns UniqueIds for all custom errors in this profile
	 */
	virtual TArray<FString> GetAllCustomErrors(ILauncherProfileUATCommandPtr UATCommand = nullptr) const = 0;
	


	/**
	 * Add a custom warning. This does not prevent launching.
	 * 
	 * @param UniqueId Unique identifier for this warning
	 * @param Text Localized string describing this warning
 	 * @param UATCommand Optional UAT command associated with this warning
	 */
	virtual void AddCustomWarning( const FString& UniqueId, const FText& Text, ILauncherProfileUATCommandPtr UATCommand = nullptr ) = 0;

	/**
	 * Checks whether this profile has the given custom warning
	 *
	 * @param UniqueId Unique identifier for this warning
	 */
	virtual bool HasCustomWarning( const FString& UniqueId, ILauncherProfileUATCommandPtr UATCommand = nullptr ) const = 0;

	/**
	 * Gets the localized string representation of the given warning
	 * 
	 * @param UniqueId
	 * @returns Localized string describing this warning, or empty text if we don't have it
	 */
	virtual FText GetCustomWarningText( const FString& UniqueId, ILauncherProfileUATCommandPtr UATCommand = nullptr ) const = 0;

	/**
	 * Gets all custom warnings in this profile
	 * 
	 * @returns UniqueIds for all custom warnings in this profile
	 */
	virtual TArray<FString> GetAllCustomWarnings(ILauncherProfileUATCommandPtr UATCommand = nullptr) const = 0;


	/**
	 * Refreshes the custom warnings and errors. Resets the lists and triggers the OnValidation callback.
	 */
	virtual void RefreshCustomWarningsAndErrors(ILauncherProfileUATCommandPtr UATCommand = nullptr) = 0;



	/**
	 * Gets the invalid platform, this is only valid when there is a platform centric validation error.
	 *
	 * @return string specifying the invalid platform.
	 */
	virtual FString GetInvalidPlatform(ILauncherProfileUATCommandPtr UATCommand = nullptr) const = 0;

	/**
	 * Checks whether this profile is valid to use when running a game instance.
	 *
	 * @return Whether the profile is valid or not.
	 */
	virtual bool IsValidForLaunch( ) = 0;

	/**
	* Loads the profile from a JSON file
	*/
	virtual bool Load(const FJsonObject& Object) = 0;

	/**
	 * Saves the profile into a JSON file
	 */
	virtual void Save(TJsonWriter<>& Writer) = 0;

	/** Sets all profile settings to their defaults. */
	virtual void SetDefaults( ) = 0;

	/** 
	 * Ensures this profile has an Id, if it doesn't already have one
	 */
	virtual void AssignId( bool bOverrideExisting = false) = 0;

	/**
	 * Updates the name of the profile.
	 *
	 * @param NewName The new name of the profile.
	 */
	virtual void SetName( const FString& NewName ) = 0;

	/**
	 * Updates the description of the profile.
	 *
	 * @param NewDescription The new description of the profile.
	 */
	virtual void SetDescription(const FString& NewDescription) = 0;

	/**
	* Changes the save location to an internal project path.
	*	
	*/
	virtual void SetNotForLicensees() = 0;

	/**
	 * Returns the cook delegate which can be used to query if the cook is finished.
	 *
	 * Used by cook by the book in the editor.
	 */
	virtual FIsCookFinishedDelegate& OnIsCookFinished() = 0;

	/**
	 * Returns the cook delegate which should be called if the cook is canceled
	 *  Used by cook by the book in the editor
	 */
	virtual FCookCanceledDelegate& OnCookCanceled() = 0;

public:



	/**
	 * Checks whether the profile specifies a project.
	 * Not specifying a project means that it can be used for any project.
	 *
	 * @return true if the profile specifies a project.
	 */
	virtual bool HasProjectSpecified() const = 0;

	/**
	 * Gets the name of the Unreal project to use.
	 */
	virtual FString GetProjectName( ) const = 0;

	/**
	 * Gets the base project path for the project (e.g. Samples/Showcases/MyShowcase)
	 */
	virtual FString GetProjectBasePath() const = 0;

	/**
	 * Gets the full path to the Unreal project to use.
	 *
	 * @return The path.
	 * @see SetProjectPath
	 */
	virtual FString GetProjectPath( ) const = 0;

	/**
	 * Checks whether UAT should be built.
	 *
	 * @return true if building UAT, false otherwise.
	 * @see SetBuildGame
	 */
	virtual bool IsBuildingUAT() const = 0;

	/**
	 * Checks whether the profile's selected project supports Engine maps.
	 *
	 * @return true if Engine maps are supported, false otherwise.
	 */
	virtual bool SupportsEngineMaps( ) const = 0;

	/**
	 * Sets the path to the editor executable to use in UAT.
	 *
	 * @param EditorExe Path to the editor executable.
	 */
	virtual void SetEditorExe( const FString& EditorExe ) = 0;

	/**
	 * Gets the path to the editor executable.
	 *
	 * @return Path to the editor executable.
	 */
	virtual FString GetEditorExe( ) const = 0;

public:

	/**
	 * Sets whether to build UAT.
	 *
	 * @param Build Whether UAT should be built.
	 * @see IsBuilding
	 */
	virtual void SetBuildUAT( bool Build ) = 0;

	/** Notifies the profile that the fallback build target changed. */
	virtual void FallbackBuildTargetUpdated() = 0;




	/**
	 * Sets whether this profile specifies the a project.
	 *
	 * @param Specified Whether a project is specified.
	 */
	virtual void SetProjectSpecified(bool Specified) = 0;

	/** Notifies the profile that the fallback project path changed. */
	virtual void FallbackProjectUpdated() = 0;

	/**
	 * Sets the path to the Unreal project to use.
	 *
	 * @param Path The full path to the project.
	 * @see GetProjectPath
	 */
	virtual void SetProjectPath( const FString& Path ) = 0;


	/**
	 * Accesses delegate used when the project changes.
	 *
	 * @return The delegate.
	 */
	virtual FOnProfileProjectChanged& OnProjectChanged() = 0;

	/**
	 * Access delegate used when validation changes to gather custom warnings and errors
	 * 
	 * @return The delegate.
	 */
	virtual FOnProfileCustomValidation& OnCustomValidation() = 0;

	/**
	 * Access delegate used when validation changes to gather custom warnings and errors for custom UAT commands
	 * 
	 * @return The delegate.
	 */
	virtual FOnProfileCustomUATCommandValidation& OnCustomUATCommandValidation() = 0;

	/**
	 * Get the Zen snapshot build number used for import.
	 *
	 * @return Zen snapshot build number
	 */
	virtual int32 GetZenSnapshot() = 0;

	/**
	 * Sets whether or not the flash image/software on the device should attempt to be updated before running
	 */
	virtual void SetShouldUpdateDeviceFlash(bool bInShouldUpdateFlash) = 0;

	/**
	 * Whether or not the flash image/software on the device should attempt to be updated before running
	 */
	virtual bool ShouldUpdateDeviceFlash() const = 0;





	
	/**
	 * Returns a list of all UAT commands in the profile
	 */
	virtual const TArray<ILauncherProfileUATCommandRef>& GetUATCommands() const = 0;

	/**
	 * Returns an existing UAT command by internal name
	 */
	virtual ILauncherProfileUATCommandPtr GetUATCommand( const TCHAR* InternalName ) const = 0;

	/**
	 * Returns an UAT command by internal name, creating it if it doesn't already exist
	 * Passing a null internal name will generate a new unique name
	 */
	virtual ILauncherProfileUATCommandRef FindOrAddUATCommand( const TCHAR* InternalName, const TCHAR* UserTypeName = nullptr ) = 0;

	/**
	 * Removes an UAT command by internal name
	 */
	virtual void RemoveUATCommand( const TCHAR* InternalName ) = 0;


	/**
	 * Callback for when a UAT command is added
	 */
	virtual FOnLauncherProfileUATCommandChanged& OnUATCommandAdded() = 0;

	/**
	 * Callback for when a UAT command is removed, prior to deletion
	 */
	virtual FOnLauncherProfileUATCommandChanged& OnUATCommandRemoved() = 0;







	/**
	 * Returns a list of all build cook run commands in the profile
	 */
	virtual const TArray<ILauncherProfileBuildCookRunRef> GetBuildCookRunCommands() const = 0;

	/**
	 * Return an existing UAT build cook run command by internal name
	 */
	virtual ILauncherProfileBuildCookRunPtr GetBuildCookRunCommand( const TCHAR* InternalName ) const = 0;

	/** 
	 * Returns a UAT build cook run command by internal name, creating it if it doesn't already exist
	 * Passing a null internal name will generate a new unique name
	 */
	virtual ILauncherProfileBuildCookRunRef FindOrAddBuildCookRunCommand( const TCHAR* InternalName, const TCHAR* UserTypeName = nullptr ) = 0;




	/**
	 * Returns a list of all automated tests in the profile
	 */
	virtual const TArray<ILauncherProfileAutomatedTestRef> GetAutomatedTests() const = 0;

	/**
	 * Returns an existing automated test by internal name
	 */
	virtual ILauncherProfileAutomatedTestPtr GetAutomatedTest( const TCHAR* InternalName ) const = 0;

	/**
	 * Returns an automated test by internal name, creating it if it doesn't already exist
	 * Passing a null internal name will generate a new unique name
	 */
	virtual ILauncherProfileAutomatedTestRef FindOrAddAutomatedTest( const TCHAR* InternalName, const TCHAR* UserTypeName = nullptr ) = 0;

	/**
	 * Removes an automated test by internal name
	 */
	virtual void RemoveAutomatedTest( const TCHAR* InternalName ) = 0;


	/**
	 * Sets the build to use for ALL automated tests, equivalent to the -build parameter on RunUnreal etc. See also SetIsUsingAutomatedTestBuild.
	 */
	virtual void SetAutomatedTestBuildPath( const FString& AutomatedTestBuildPath ) = 0;

	/**
	 * Returns the current automated test build path
	 */
	virtual const FString& GetAutomatedTestBuildPath() const = 0;

	/**
	 * Set whether to use the specified automated test build or the current launch build. Default is to use the current build.
	 */
	virtual void SetIsUsingAutomatedTestBuild( bool bWantAutomatedTestBuild ) = 0;

	/**
	 * Returns whether we are using the specified automated test build or not.
	 */
	virtual bool IsUsingAutomatedTestBuild() const = 0;






public:
	/**
	 * Key-Value pairs for extsibility. Not user-facing.
	 */
	virtual TMap<FString,FString>& GetCustomStringProperties() = 0;

	/**
	 * Key-Value pairs for extsibility. Not user-facing.
	 */
	virtual TMap<FString, bool>& GetCustomBoolProperties() = 0;

public:

	/** Get access to the first build cook run command, if any */
	virtual ILauncherProfileBuildCookRunPtr GetFirstBuildCookRun() const = 0;

	/** Virtual destructor. */
	virtual ~ILauncherProfile( ) = default;
};

