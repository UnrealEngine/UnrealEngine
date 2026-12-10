// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/OutputDevice.h"

#define UE_API MASSCORE_API

namespace UE::Mass::ErrorReporting
{
UE_API FOutputDevice& GetOutputDevice();

/**
 * Helper struct that can be used to set up a threadsafe global output device
 * so nested calls can use UE::Mass::ErrorReporting::GetOutputDevice() to report
 * error messages.
 */
struct FScopedOutputDevice
{
	UE_API explicit FScopedOutputDevice(FOutputDevice& OutputDevice);
	UE_API ~FScopedOutputDevice();

	// Non-copyable / non-movable: this is a save-on-construct, restore-on-destruct guard over a thread-local
	// global output device. Copying it would restore that global twice (once per destructor), corrupting the
	// nested scope stack and potentially restoring a pointer to an already-destroyed FOutputDevice.
	FScopedOutputDevice(const FScopedOutputDevice&) = delete;
	FScopedOutputDevice& operator=(const FScopedOutputDevice&) = delete;
	FScopedOutputDevice(FScopedOutputDevice&&) = delete;
	FScopedOutputDevice& operator=(FScopedOutputDevice&&) = delete;

private:
	FOutputDevice* ActiveOutputDevice = nullptr;
};

} // namespace UE::Mass::ErrorReporting

#undef UE_API
