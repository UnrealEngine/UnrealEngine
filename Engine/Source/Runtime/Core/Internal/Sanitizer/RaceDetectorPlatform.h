// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

#if USING_INSTRUMENTATION

#include "CoreTypes.h"
#include "Instrumentation/Defines.h"
#include "Sanitizer/WindowsCommon.h"

namespace UE::Sanitizer::RaceDetector {
	namespace Platform {
		using namespace UE::Sanitizer::WindowsCommon;

		// Pre-static-init boot: hooks the thread-creation detours and prepares the context TLS.
		INSTRUMENTATION_FUNCTION_ATTRIBUTES int   BootInitialize();
		// Performs any platform specific initialization.
		INSTRUMENTATION_FUNCTION_ATTRIBUTES bool  InitializePlatform();
		// Performs any platform specific cleanup.
		INSTRUMENTATION_FUNCTION_ATTRIBUTES bool  CleanupPlatform();

		// Linear allocator for sync objects — reserves virtual address space, commits in chunks,
		// decommits the entire region in a single syscall on shadow reset.
		INSTRUMENTATION_FUNCTION_ATTRIBUTES void  InitSyncObjectAllocator(SIZE_T ReservedSize, SIZE_T CommitGranularity);
		INSTRUMENTATION_FUNCTION_ATTRIBUTES void  ShutdownSyncObjectAllocator();
		INSTRUMENTATION_FUNCTION_ATTRIBUTES void* SyncObjectAllocatorAlloc(SIZE_T Size);
		INSTRUMENTATION_FUNCTION_ATTRIBUTES void  SyncObjectAllocatorReset();
		INSTRUMENTATION_FUNCTION_ATTRIBUTES void  SyncObjectAllocatorAddRef();
		INSTRUMENTATION_FUNCTION_ATTRIBUTES void  SyncObjectAllocatorRelease();
		INSTRUMENTATION_FUNCTION_ATTRIBUTES int32 SyncObjectAllocatorGetRefCount();
		INSTRUMENTATION_FUNCTION_ATTRIBUTES SIZE_T SyncObjectAllocatorGetCommittedSize();
	}
}

#endif // USING_INSTRUMENTATION
