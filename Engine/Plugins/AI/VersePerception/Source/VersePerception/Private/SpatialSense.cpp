// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Component.h"
#include "Engine/World.h"
#include "Perception.spatial_sense_detector.gen.ipp"
#include "Perception.spatial_sense_emitter.gen.ipp"
#include "SpatialSenseProxy.h"
#include "VersePerception.Perception.gen.h"

namespace
{
	/** Extract the backing base component from a sense interface instance. */
	template <typename ProxyType>
	verse::component* AsComponent(const TInterfaceInstance<ProxyType>& Instance)
	{
		return Cast<verse::component>(Instance.GetObject().Get());
	}

	/** Resolve the world broadphase subsystem that owns this component's registry, or nullptr. */
	USpatialSenseProxyRegistry* GetProxyRegistry(verse::component* Comp)
	{
		if (!Comp)
		{
			return nullptr;
		}
		if (UWorld* World = Comp->GetWorld())
		{
			return World->GetSubsystem<USpatialSenseProxyRegistry>();
		}
		return nullptr;
	}
}

namespace verse
{
namespace Perception
{
	bool RegisterSpatialEmitter(TInterfaceInstance<spatial_sense_emitter> Emitter)
	{
		component* Comp = AsComponent(Emitter);
		if (USpatialSenseProxyRegistry* Registry = GetProxyRegistry(Comp))
		{
			// Reported back so the wrapper mints no handle, which keeps one row to one live handle.
			return Registry->RegisterEmitter(Comp);
		}
		return false;
	}

	void UnregisterSpatialEmitter(TInterfaceInstance<spatial_sense_emitter> Emitter)
	{
		component* Comp = AsComponent(Emitter);
		if (USpatialSenseProxyRegistry* Registry = GetProxyRegistry(Comp))
		{
			Registry->UnregisterEmitter(Comp);
		}
	}

	bool RegisterSpatialDetector(TInterfaceInstance<spatial_sense_detector> Detector, castable_type EmitterType)
	{
		component* Comp = AsComponent(Detector);
		if (USpatialSenseProxyRegistry* Registry = GetProxyRegistry(Comp))
		{
			return Registry->RegisterDetector(Comp, EmitterType.AsUEClassNullableUnsafeDoNotUse());
		}
		return false;
	}

	void UnregisterSpatialDetector(TInterfaceInstance<spatial_sense_detector> Detector)
	{
		component* Comp = AsComponent(Detector);
		if (USpatialSenseProxyRegistry* Registry = GetProxyRegistry(Comp))
		{
			Registry->UnregisterDetector(Comp);
		}
	}

	TArray<TNonNullPtr<component>> QueryDetectorOverlaps(TInterfaceInstance<spatial_sense_emitter> Emitter)
	{
		// On-demand emission query, by the same test the passive sweep uses.
		TArray<TNonNullPtr<component>> Result;
		component* Comp = AsComponent(Emitter);
		if (USpatialSenseProxyRegistry* Registry = GetProxyRegistry(Comp))
		{
			Registry->QueryDetectorOverlaps(Comp, Result);
		}
		return Result;
	}

	void ForceRefreshAndSweep(TInterfaceInstance<spatial_sense_detector> Detector)
	{
		component* Comp = AsComponent(Detector);
		if (USpatialSenseProxyRegistry* Registry = GetProxyRegistry(Comp))
		{
			Registry->ForceRefreshAndSweep();
		}
	}

	int64 QueryDetectorOverlapCount(TInterfaceInstance<spatial_sense_emitter> Emitter)
	{
		// The same call QueryDetectorOverlaps makes, so a count test asserts on the real emission path.
		TArray<TNonNullPtr<component>> Result;
		component* Comp = AsComponent(Emitter);
		if (USpatialSenseProxyRegistry* Registry = GetProxyRegistry(Comp))
		{
			Registry->QueryDetectorOverlaps(Comp, Result);
		}
		return Result.Num();
	}

	int64 GetDetectorOverlapCount(TInterfaceInstance<spatial_sense_detector> Detector)
	{
		component* Comp = AsComponent(Detector);
		if (USpatialSenseProxyRegistry* Registry = GetProxyRegistry(Comp))
		{
			return Registry->GetDetectorOverlapCount(Comp);
		}
		return 0;
	}

	TArray<TNonNullPtr<component>> GetDetectorOverlaps(TInterfaceInstance<spatial_sense_detector> Detector)
	{
		TArray<TNonNullPtr<component>> Result;
		component* Comp = AsComponent(Detector);
		if (USpatialSenseProxyRegistry* Registry = GetProxyRegistry(Comp))
		{
			Registry->GetDetectorOverlaps(Comp, Result);
		}
		return Result;
	}

}
}
