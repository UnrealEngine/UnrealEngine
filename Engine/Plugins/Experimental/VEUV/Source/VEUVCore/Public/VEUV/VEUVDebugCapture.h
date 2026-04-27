// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "VEUV/VEUVTypes.h"

#define UE_API VEUVCORE_API

namespace VEUV
{
	struct FDebugCapture
	{
		FString SectionName;
		FDateTime Timestamp;
		FConfig Config;

		/** The full VEUV result. */
		FResult Result;

		/** Debug sample point in world space. */
		struct FDebugSample
		{
			FVector Position;
			FColor Color;
		};

		/** Sample points in world space (position already offset along normal). */
		TArray<FDebugSample> Samples;

		/** Voxel boxes in world space. */
		TArray<FVector> VoxelBoxCenters;
		TArray<FVector> VoxelBoxExtents;
	};

	class FDebugHistory
	{
	public:
		static UE_API FDebugHistory& Get();

		void Add(TSharedPtr<FDebugCapture> Capture)
		{
			{
				FScopeLock ScopeLock(&CriticalSection);
				Captures.Add(Capture);
				while (Captures.Num() > MaxHistory)
				{
					Captures.RemoveAt(0);
				}
			}
			OnCaptureAdded.Broadcast();
		}

		TArray<TSharedPtr<FDebugCapture>> GetCaptures() const
		{
			FScopeLock ScopeLock(&CriticalSection);
			return Captures;
		}

		void Clear()
		{
			FScopeLock ScopeLock(&CriticalSection);
			Captures.Reset();
		}

		int32 MaxHistory = 10;

		DECLARE_MULTICAST_DELEGATE(FOnCaptureAdded);
		FOnCaptureAdded OnCaptureAdded;

	private:
		FDebugHistory() = default;

		mutable FCriticalSection CriticalSection;
		TArray<TSharedPtr<FDebugCapture>> Captures;
	};
}

#undef UE_API
