// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/Defines.h"
#include "HAL/Platform.h"
#include "Misc/Exec.h"

class FOutputDevice;
class UWorld;

/**
 * Exec handler that registers itself and is being routed via StaticExec.
 * Note: Not intended for use with UObjects!
 */
class AUTORTFM_OVERRIDE_MAY_DISABLE FSelfRegisteringExec : public FExec
{
public:
	/** Constructor, registering this instance. */
	CORE_API FSelfRegisteringExec();
	/** Destructor, unregistering this instance. */
	CORE_API virtual ~FSelfRegisteringExec();

	/** Routes a command to the self-registered execs. */
	static CORE_API bool StaticExec( UWorld* Inworld, const TCHAR* Cmd, FOutputDevice& Ar );
};
