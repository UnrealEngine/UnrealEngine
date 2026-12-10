// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintTargetBackend.h"

#include "Containers/Map.h"
#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

namespace UE::MeshPaintingCore
{
	namespace Private
	{
		static TAutoConsoleVariable<int32> CVarUseRegisteredBackends(
			TEXT("MeshPaint.Core.UseRegisteredBackends"),
			0,
			TEXT("Which backend paint strokes use.\n")
			TEXT("0: the CPU backends, except for interactive tools that need a registered backend for their preview.\n")
			TEXT("1: a backend registered by another module (such as the GPU texture backend) when there is one, the CPU backend otherwise."));

		struct FRegisteredBackend
		{
			FMeshPaintBackendFactory Factory;
			TFunction<bool()> IsAvailable;
		};

		static TMap<EMeshPaintStrokeTarget, FRegisteredBackend>& GetBackendFactories()
		{
			static TMap<EMeshPaintStrokeTarget, FRegisteredBackend> Factories;
			return Factories;
		}
	}

	void RegisterBackendFactory(const EMeshPaintStrokeTarget InTarget, FMeshPaintBackendFactory InFactory, TFunction<bool()> InIsAvailable)
	{
		check(IsInGameThread());
		Private::GetBackendFactories().Add(InTarget, { MoveTemp(InFactory), MoveTemp(InIsAvailable) });
	}

	bool IsRegisteredBackendAvailable(const EMeshPaintStrokeTarget InTarget)
	{
		check(IsInGameThread());
		Private::FRegisteredBackend const* Registered = Private::GetBackendFactories().Find(InTarget);
		return Registered != nullptr && Registered->IsAvailable && Registered->IsAvailable();
	}

	void UnregisterBackendFactory(const EMeshPaintStrokeTarget InTarget)
	{
		check(IsInGameThread());
		Private::GetBackendFactories().Remove(InTarget);
	}

	TUniquePtr<IMeshPaintTargetBackend> CreateBackend(const EMeshPaintStrokeTarget InTarget, FMeshPaintBackendParams const& InParams)
	{
		check(IsInGameThread());

		// A caller with a session wants what the registered backends add, such as a preview.
		if (InParams.Session != nullptr || Private::CVarUseRegisteredBackends.GetValueOnGameThread() != 0)
		{
			if (Private::FRegisteredBackend const* Registered = Private::GetBackendFactories().Find(InTarget))
			{
				if (TUniquePtr<IMeshPaintTargetBackend> Backend = Registered->Factory(InTarget, InParams))
				{
					return Backend;
				}
			}
		}

		return CreateCpuBackend(InTarget, InParams);
	}
}
