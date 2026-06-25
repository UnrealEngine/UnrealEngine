// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/OutputDevice.h"

namespace UE::Mass::ErrorReporting
{
MASSCORE_API FOutputDevice& GetOutputDevice();

/**
 * Helper struct that can be used to set up a threadsafe global output device
 * so nested calls can use UE::Mass::ErrorReporting::GetOutputDevice() to report
 * error messages.
 */
struct FScopedOutputDevice
{
	MASSCORE_API explicit FScopedOutputDevice(FOutputDevice& OutputDevice);
	MASSCORE_API ~FScopedOutputDevice();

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
