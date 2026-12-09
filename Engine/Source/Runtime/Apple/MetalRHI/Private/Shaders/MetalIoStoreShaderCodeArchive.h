// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ShaderCodeArchive.h"
#include "Async/EventCount.h"
#include "Containers/Queue.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include <atomic>

struct FMetalShaderObjects;

/**
 * Metal-specific extension of FIoStoreShaderCodeArchive.
 * Tracks the Metal objects (MTLFunction/MTLLibrary) of created shaders and releases them on close and Teardown,
 * independently of when FRHIShader objects are destroyed.
 */
class FMetalIoStoreShaderCodeArchive : public FIoStoreShaderCodeArchive
{
public:
	FMetalIoStoreShaderCodeArchive(EShaderPlatform InPlatform, const FString& InLibraryName, FIoDispatcher& InIoDispatcher);

	virtual void Teardown() override;
	virtual void OnCloseShaderCode() override;
	virtual TRefCountPtr<FRHIShader> CreateShader(int32 Index, bool bRequired = true) override;

protected:
	virtual void OnShaderGroupDataOwnerCreated() override;
	virtual void OnShaderGroupDataOwnerReleased() override;

private:
	/** Calls Visitor for each FMetalShaderObjects of a shader of any type. */
	static void ForEachShaderObjects(FRHIShader* Shader, TFunctionRef<void(const TSharedRef<FMetalShaderObjects>&)> Visitor);

	/** Releases all Metal objects and waits for pending dispatch_data_t destructors. */
	void ReleaseMetalObjectsAndWait();

	/** Waits for all outstanding dispatch_data_t destructors for this archive to complete. */
	void WaitForPendingDispatchDataDestructors();

	/** Counts dispatch_data_t objects with a custom destructor that are still alive for this archive. */
	std::atomic<int32> PendingDispatchDataDestructorCount{0};

	/** Notified each time a dispatch_data_t destructor completes for this archive. */
	UE::FEventCount DispatchDataDestructorEvent;

	/** Weak tracking allows unused shaders to die before archive close. Multiple producers; drained at close or Teardown. */
	TQueue<TWeakPtr<FMetalShaderObjects>, EQueueMode::Mpsc> CreatedShaderObjects;
};
