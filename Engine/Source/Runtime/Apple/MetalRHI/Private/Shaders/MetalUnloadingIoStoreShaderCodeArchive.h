// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalUnloadingIoStoreShaderCodeArchive.h: Idle time release of the per-shader Metal objects of a shader library.
=============================================================================*/

#pragma once

#include "MetalRHIPrivate.h"
#include "HAL/CriticalSection.h"
#include "Misc/CoreDelegatesInternal.h"
#include "Shaders/MetalIoStoreShaderCodeArchive.h"
#include "Shaders/MetalShaderUnloadHooks.h"
#include <atomic>

class FMetalDevice;
struct FMetalReloadsInFlight;

/**
 * Shader code archive that releases the MTLLibrary & MTLFunctions of the shaders it created once they have gone
 * unused for a while and rebuilds them from the archive the next time a pipeline needs them. Metal 3 only.
 */
class FMetalUnloadingIoStoreShaderCodeArchive : public FMetalIoStoreShaderCodeArchive
{
public:
	/** The only gate for creating this archive: nothing of the unloader runs until it returns true. */
	static bool ShouldUse();

	/**
	 * Creates the unloader and registers its render thread tick & exit hook. Must run before the render thread is
	 * started: OnEndFrameRT is a plain multicast delegate and cannot be added to while it is broadcast.
	 */
	static void Initialize();

	FMetalUnloadingIoStoreShaderCodeArchive(EShaderPlatform InPlatform, const FString& InLibraryName, FIoDispatcher& InIoDispatcher);
	~FMetalUnloadingIoStoreShaderCodeArchive();

	virtual TRefCountPtr<FRHIShader> CreateShader(int32 Index, bool bRequired = true) override;
	virtual void OnCloseShaderCode() override;
	virtual void Teardown() override;

	/** Rebuilds the MTLLibrary of one of this archive's shaders from its shader code. Null if it has no code to rebuild it from. */
	MTLLibraryPtr RebuildShaderLibrary(FMetalDevice& Device, int32 ShaderIndex);

	/** Pins the chunk of a shader's group, so that an unloaded shader can be read back. False if it isn't installed. */
	bool TryPinShaderGroup(int32 ShaderIndex);

	/** Closed or detached archives register no new shader and have none of their shaders unloaded anymore. */
	void MarkClosed();
	bool IsClosed() const;

	/** Reload book-keeping, so that close & teardown can wait for the reloads that are already using this archive. */
	TSharedRef<FMetalReloadsInFlight> GetReloadsInFlight() const;

private:
	/** True when the unloader can be used on this device - rebuilding a shader goes through the Metal 3 compiler path. */
	static bool IsSupported();

	/** Rebuilds the libraries an unload pass released, leaving the shaders the way a plain archive leaves them. */
	void RebuildUnloadedShaderLibraries();

	/** Unregisters this archive's shaders and waits until no reload can reach this archive anymore. Detaches once. */
	void DetachFromUnloader();

	/** Set by the close, and by the detach for the archives that are only torn down. Only ever goes false -> true. */
	std::atomic<bool> bUnloaderClosed{false};

	/**
	 * Set once the detach is done, so that the later ones don't walk the registry again. A plain bool although the
	 * close can run on a worker thread (~FNamedShaderLibrary) and the destructor on the RHI thread (the deferred
	 * deletion of the FRHIResource): the three are strictly ordered through the owning FShaderLibraryInstance.
	 */
	bool bDetached = false;

	/** Guards PinnedGroups. A leaf: acquiring or releasing a pin takes the on-demand store's own lock. */
	FCriticalSection PinnedGroupsLock;

	/** One pin per shader group an unload pass released a shader of: the group stays in the install cache until this archive detaches. */
	TMap<int32, FIoChunkPinsHandle> PinnedGroups;

	/** Shared with every reload in flight, so that it outlives an archive a detach destroys as its wait returns. */
	TSharedRef<FMetalReloadsInFlight> ReloadsInFlight;
};
