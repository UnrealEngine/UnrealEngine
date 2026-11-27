// Copyright Epic Games, Inc. All Rights Reserved.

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
			TEXT("0: always the CPU backends.\n")
			TEXT("1: a backend registered by another module (such as the GPU texture backend) when there is one, the CPU backend otherwise."));

		static TMap<EMeshPaintStrokeTarget, FMeshPaintBackendFactory>& GetBackendFactories()
		{
			static TMap<EMeshPaintStrokeTarget, FMeshPaintBackendFactory> Factories;
			return Factories;
		}
	}

	void RegisterBackendFactory(const EMeshPaintStrokeTarget InTarget, FMeshPaintBackendFactory InFactory)
	{
		check(IsInGameThread());
		Private::GetBackendFactories().Add(InTarget, MoveTemp(InFactory));
	}

	void UnregisterBackendFactory(const EMeshPaintStrokeTarget InTarget)
	{
		check(IsInGameThread());
		Private::GetBackendFactories().Remove(InTarget);
	}

	TUniquePtr<IMeshPaintTargetBackend> CreateBackend(const EMeshPaintStrokeTarget InTarget, const int32 InLODIndex)
	{
		check(IsInGameThread());

		if (Private::CVarUseRegisteredBackends.GetValueOnGameThread() != 0)
		{
			if (FMeshPaintBackendFactory const* Factory = Private::GetBackendFactories().Find(InTarget))
			{
				if (TUniquePtr<IMeshPaintTargetBackend> Backend = (*Factory)(InLODIndex))
				{
					return Backend;
				}
			}
		}

		return CreateCpuBackend(InTarget, InLODIndex);
	}
}
