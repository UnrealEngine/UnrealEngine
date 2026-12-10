// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "WaterGeneration.h"
#include "Containers/Array.h"

/** Owned by one scene. Mutated on the render thread after scene construction. */
class FWaterRenderStageRegistry
{
public:
	/** Process-wide tokens are never reused when a stage type is registered again. */
	static FWaterStageRegistrationHandle GenerateHandle();

	/** One registered stage, its removal handle and its position in execution order. */
	struct FStage
	{
		/** Identifies this registration so an old handle cannot remove a replacement. */
		FWaterStageRegistrationHandle Handle;

		/** Concrete stage type; only one instance of each type may be registered. */
		FWaterStageTypeId TypeId;

		/** Lower values execute first; equal values preserve registration order. */
		int32 Order = 0;

		/** Stage instance owned by this registration. */
		TUniquePtr<IWaterRenderStage> Implementation;
	};

	/** Returns a request handle even if registration is rejected. */
	FWaterStageRegistrationHandle Register(TUniquePtr<IWaterRenderStage> Implementation);

	/** Installs a registration whose handle was issued before queuing render-thread work. */
	void RegisterWithHandle(FWaterStageRegistrationHandle Handle, TUniquePtr<IWaterRenderStage> Implementation);

	/** Remove the matching registration; stale or invalid handles have no effect. */
	void Unregister(FWaterStageRegistrationHandle Handle);

	/** Stages in execution order. The returned view is valid until registration changes. */
	TConstArrayView<FStage> GetAllRegisteredStages() const;

	/** Find the registered instance of a stage type, or return null if absent. */
	IWaterRenderStage* Find(FWaterStageTypeId TypeId) const;

	/** Typed lookup for a concrete stage implementation. Returns null if absent. */
	template <typename StageType>
	StageType* Find() const { return static_cast<StageType*>(Find(GetWaterStageTypeId<StageType>())); }

private:
	/** Owned registrations, kept sorted by execution order. */
	TArray<FStage> Stages;
};
