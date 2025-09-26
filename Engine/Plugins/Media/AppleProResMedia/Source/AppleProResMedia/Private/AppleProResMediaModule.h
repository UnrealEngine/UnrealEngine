// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules\ModuleInterface.h"

#if PLATFORM_MAC
#include <libkern/OSByteOrder.h>
#define _byteswap_ulong(x) OSSwapInt32(x)
#endif

DECLARE_LOG_CATEGORY_EXTERN(LogAppleProResMedia, Log, All);

/**
 * AppleProResMedia module interface
 */
class IAppleProResMediaModule : public IModuleInterface
{
public:
	/**
	 * ProResToolbox is delay loaded but needs to be explicitly loaded.
	 * @return true if the library was loaded, false otherwise.
	 */
	virtual bool LoadProResToolbox() = 0;
};
