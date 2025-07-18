// Copyright Epic Games, Inc. All Rights Reserved.

#include "RuntimeGen/PCGRuntimeGenChangeDetection.h"

#include "PCGComponent.h"
#include "RuntimeGen/GenSources/PCGGenSourceBase.h"

namespace PCGRuntimeGenChangeDetection
{
	static FVector QuantizeVector(const FVector& InVector, float InQuanta)
	{
		return FVector(
			FMath::FloorToFloat(InVector.X / InQuanta) * InQuanta,
			FMath::FloorToFloat(InVector.Y / InQuanta) * InQuanta,
			FMath::FloorToFloat(InVector.Z / InQuanta) * InQuanta
		);
	}

	const static float DirectionQuantaSize = 0.025f;

	void FDetector::FCachedState::UpdateFromInputs(const FDetectionInputs& InInputs)
	{
		QuantizedGenSourcePosition = InInputs.GetGenSource()->GetPosition();

		if (QuantizedGenSourcePosition)
		{
			// todo_pcg: possibly proportional to grid size, but need to ensure we generate parents when a child generates.
			const float QuantaSize = 50.0f;

			QuantizedGenSourcePosition = PCGRuntimeGenChangeDetection::QuantizeVector(*QuantizedGenSourcePosition, QuantaSize);
		}

		if (InInputs.UseGenSourceDirection())
		{
			QuantizedGenSourceDirection = InInputs.GetGenSource()->GetDirection();

			if (QuantizedGenSourceDirection)
			{
				// Quantize direction vector. Could be expanded to heading angle or such in the future.
				QuantizedGenSourceDirection = PCGRuntimeGenChangeDetection::QuantizeVector(*QuantizedGenSourceDirection, DirectionQuantaSize);
			}
		}
		else
		{
			QuantizedGenSourceDirection.Reset();
		}

		GenerationRadiusMultiplier = InInputs.GetGenerationRadiusMultiplier();
	}

	bool FDetector::FCachedState::ShouldScanCells(const FDetectionInputs& InInputs) const
	{
		if (TOptional<FVector> NewPosition = InInputs.GetGenSource()->GetPosition())
		{
			if (!QuantizedGenSourcePosition)
			{
				// Position has just become available.
				return true;
			}

			// Rescan if position has changed significantly.
			// todo_pcg: Possibly proportional to (smallest?) grid size, but need to ensure we generate parents when a child generates.
			const float QuantaSize = 50.0f;

			if (PCGRuntimeGenChangeDetection::QuantizeVector(*NewPosition, QuantaSize) != *QuantizedGenSourcePosition)
			{
				return true;
			}
		}

		if (InInputs.UseGenSourceDirection())
		{
			if (TOptional<FVector> NewDirection = InInputs.GetGenSource()->GetDirection())
			{
				if (!QuantizedGenSourceDirection)
				{
					// Direction has just become available.
					return true;
				}

				// Rescan if direction has changed significantly.
				// todo_pcg: Possibly only take heading angle if 2D grid.
				if (PCGRuntimeGenChangeDetection::QuantizeVector(*NewDirection, DirectionQuantaSize) != *QuantizedGenSourceDirection)
				{
					return true;
				}
			}
			else if (QuantizedGenSourceDirection)
			{
				// Gen source direction has stopped coming through. Safest to trigger rescan - for e.g. this might disable frustum culling.
				return true;
			}
		}

		return false;
	}

	bool FDetector::IsCellScanRequired(const FDetectionInputs& InInputs)
	{
		// If no cached state was present it will be added here and ShouldScanCells will return true in this case.
		return StateCache.FindOrAdd(InInputs).ShouldScanCells(InInputs);
	}

	void FDetector::OnCellsScanned(const FDetectionInputs& InInputs)
	{
		// Add or update the cached state.
		StateCache.FindOrAdd(InInputs).UpdateFromInputs(InInputs);
	}

	void FDetector::FlushCachedState(const UPCGComponent* InOriginalComponent)
	{
		TArray<FDetectionInputs, TInlineAllocator<32>> KeysToRemove;

		for (const TPair<FDetectionInputs, FCachedState>& Entry : StateCache)
		{
			const UPCGComponent* Component = Entry.Key.GetOriginalComponent();
			if (!Component || Component == InOriginalComponent)
			{
				KeysToRemove.Add(Entry.Key);
			}
		}

		for (const FDetectionInputs& Key : KeysToRemove)
		{
			StateCache.Remove(Key);
		}
	}
}
