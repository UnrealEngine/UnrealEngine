// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

#if USING_INSTRUMENTATION

#include "Instrumentation/Defines.h"

// Address sanitizer backend built on the shared sanitizer infrastructure (see SanitizerCommon.h).
// Consumes the same compiler instrumentation callbacks as the race detector but performs shadow-based
// addressability checks: heap buffer overflow, use-after-free and double/invalid free.
// Heap only: stacks, globals and foreign allocations read as addressable.
// Reports include the callstacks that allocated and freed the affected block (breadcrumbs).
//
// Selected by the -asan launch switch. Options: -asanquarantinemb=N (default 256), -asannonfatal
// and -asannobreadcrumbs.
// Runtime: asan.Activate 0|1, asan.DumpStats, asan.SelfTest.
namespace UE::Sanitizer::AddressSanitizer
{
	// Setup everything required for the address sanitizer, called by UE::Sanitizer::Initialize under -asan.
	INSTRUMENTATION_ENTRYPOINT_ATTRIBUTES CORE_API bool Initialize();
	// Cleanup everything about the address sanitizer that was setup in Initialize.
	INSTRUMENTATION_ENTRYPOINT_ATTRIBUTES CORE_API bool Shutdown();
	// Returns whether address sanitizer checks are currently active.
	INSTRUMENTATION_ENTRYPOINT_ATTRIBUTES CORE_API bool IsActive();
	// Toggle the addressability checks on or off (refcounted).
	// Poisoning is always maintained and only the checks toggle, so enabling mid-session is immediate.
	INSTRUMENTATION_ENTRYPOINT_ATTRIBUTES CORE_API void ToggleAddressSanitizer(bool bEnable);
	// Logs shadow memory usage, quarantine occupancy, breadcrumb depot size and the reported error count.
	INSTRUMENTATION_ENTRYPOINT_ATTRIBUTES CORE_API void DumpStats();
} // UE::Sanitizer::AddressSanitizer

#endif // USING_INSTRUMENTATION
