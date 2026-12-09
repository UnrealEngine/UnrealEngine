// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tools/MetaHumanTargetPreviewLoader.h"

#include "HAL/IConsoleManager.h"

namespace UE::MetaHuman::Tests
{
	// Resident fixtures complete on Tick without changing production loading code or relying on installed mesh assets.
	struct FResidentPreviewLoads
	{
		IConsoleVariable* Delay = IConsoleManager::Get().FindConsoleVariable(TEXT("s.StreamableDelegateDelayFrames"));
		int32 Previous = Delay ? Delay->GetInt() : 0;

		FResidentPreviewLoads()
		{
			if (Delay)
			{
				Delay->Set(0, ECVF_SetByCode);
			}
		}

		~FResidentPreviewLoads()
		{
			if (Delay)
			{
				Delay->Set(Previous, ECVF_SetByCode);
			}
		}
	};

	inline UMetaHumanTargetPreviewLoader::FResultPtr MakePreviewGeometry()
	{
		TargetPreview::FBuildInput Input;
		TargetPreview::FDnaMeshSnapshot& Mesh = Input.DnaMeshes.AddDefaulted_GetRef();
		Mesh.Positions = { FVector(0, 0, 0), FVector(1, 0, 0), FVector(0, 1, 0) };
		Mesh.Faces = { { 0, 1, 2 } };
		FThreadSafeBool Cancelled(false);
		return MakeShared<TargetPreview::FBuildResult, ESPMode::ThreadSafe>(TargetPreview::Build(MoveTemp(Input), Cancelled));
	}

	inline void CacheGeometry(UMetaHumanTargetPreviewCache& Cache, UObject* Asset, UMetaHumanTargetPreviewLoader::FResultPtr Result)
	{
		const uint64 Revision = Cache.Track(Asset);
		Cache.Store(Asset, MoveTemp(Result), Revision);
	}

	// Cache hits and resident assets need only a handful of state transitions; a bounded loop makes unexpected pending work fail.
	template<typename T>
	void FinishPreview(T& Preview)
	{
		for (int32 Step = 0; Step < 8 && Preview.IsBusy(); ++Step)
		{
			Preview.Tick();
		}
	}
}
