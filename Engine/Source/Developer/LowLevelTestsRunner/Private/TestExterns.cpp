// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "CoreTypes.h"
#include "Modules/ModuleManager.h"

#if IS_MONOLITHIC
// Allow UBT to name my application
#if !defined(UE_PROJECT_NAME)
TCHAR GInternalProjectName[64] = TEXT("LowLevelTests");
#else
TCHAR GInternalProjectName[64] = TEXT( UE_STRINGIZE(UE_PROJECT_NAME) );
#endif 
IMPLEMENT_FOREIGN_ENGINE_DIR()

// Typical defined by TargetRules but LowLevelTestRunner is not setup correctly
// Should revist this in the future
#ifndef IMPLEMENT_ENCRYPTION_KEY_REGISTRATION
	#define IMPLEMENT_ENCRYPTION_KEY_REGISTRATION()
#endif
#ifndef IMPLEMENT_SIGNING_KEY_REGISTRATION
	#define IMPLEMENT_SIGNING_KEY_REGISTRATION()
#endif

#if defined(UE_TARGET_NAME)
IMPLEMENT_TARGET_NAME_REGISTRATION()
#endif

// Debug visualizers and new operator overloads
PER_MODULE_BOILERPLATE

// Define GIsGameAgnosticExe only when CoreGlobals.cpp doesn't define it.
// CoreGlobals.cpp does NOT define it for:
// 1. Monolithic game/server builds
// 2. Monolithic editor builds
#if UE_GAME || UE_SERVER || UE_EDITOR
bool GIsGameAgnosticExe = false;
#endif

#endif
