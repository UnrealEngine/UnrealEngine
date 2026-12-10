// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	#define USE_DELEGATE_TRYGETBOUNDFUNCTIONNAME 1
#else
	#define USE_DELEGATE_TRYGETBOUNDFUNCTIONNAME 0
#endif

#ifndef UE_MODULE_SAFE_DELEGATES
	#define UE_MODULE_SAFE_DELEGATES 0
#endif

// Bindings then live in unloadable libraries and are replaced in place by FDeadDelegateInstance at unload, so calls through the instance hierarchy must never be devirtualized.
#if UE_MODULE_SAFE_DELEGATES
	#define UE_DELEGATE_LTO_VISIBILITY UE_LTO_VISIBILITY_PUBLIC
#else
	#define UE_DELEGATE_LTO_VISIBILITY
#endif

// Binding classes are tracked by the library whose code created them, so their vtables and CreateCopy must never be shared between libraries.
#if UE_MODULE_SAFE_DELEGATES
	#define UE_DELEGATE_INSTANCE_VISIBILITY UE_VISIBILITY_HIDDEN
#else
	#define UE_DELEGATE_INSTANCE_VISIBILITY
#endif

