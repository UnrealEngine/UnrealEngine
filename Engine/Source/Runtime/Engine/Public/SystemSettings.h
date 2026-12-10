// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	SystemSettings.cpp: Unreal engine HW compat scalability system.
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "ShowFlags.h"

/** 
 * Struct that holds the actual data for the system settings. 
 *
 * Uses the insane derivation for backwards compatibility purposes only. Would be cleaner to use composition.
 */
struct FSystemSettingsData 
{
	/** ctor */
	FSystemSettingsData();

	/** loads settings from the given section in the given ini */
	ENGINE_API void LoadFromIni(const TCHAR* IniSection, const FString& IniFilename = GEngineIni, bool bAllowMissingValues = true, bool* FoundValues=NULL);
};

UE_DEPRECATED(5.1, "Use UE::ConfigUtilities::OnSetCVarFromIniEntry")
ENGINE_API void OnSetCVarFromIniEntry(const TCHAR *IniFile, const TCHAR *Key, const TCHAR* Value, uint32 SetBy, bool bAllowCheating = false);


/**
 * Class that actually holds the current system settings
 */
class FSystemSettings : public FSystemSettingsData, public FExec, private FNoncopyable
{
public:
	/** Constructor, initializing all member variables. */
	FSystemSettings();

	/**
	 * Initializes system settings and included texture LOD settings.
	 *
	 * @param bSetupForEditor	Whether to initialize settings for Editor
	 */
	ENGINE_API void Initialize( bool bSetupForEditor );

	/** Applies setting overrides based on command line options. */
	void ApplyOverrides();
	
	//~ Begin Exec Interface
#if UE_ALLOW_EXEC_COMMANDS
	virtual bool Exec( UWorld* InWorld, const TCHAR* Cmd, FOutputDevice& Ar ) override;
#endif
	//~ End Exec Interface

private:
	/** Since System Settings is called into before GIsEditor is set, we must cache this value. */
	bool bIsEditor;

	/**
	 * Loads settings from the ini. (purposely override the inherited name so people can't accidentally call it.)
	 */
	void LoadFromIni();

	/**
	 * Console variable sink - called when cvars have changed
	 */
	void CVarSink();
};

/**
 * Global system settings accessor
 */
extern ENGINE_API FSystemSettings GSystemSettings;
