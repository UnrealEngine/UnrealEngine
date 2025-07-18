// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGCommon.h"
#include "PCGComponent.h"

#include "UObject/ObjectKey.h"

class IPCGGenSourceBase;
class UPCGComponent;

namespace PCGRuntimeGenChangeDetection
{
	/** The key used for the state cache. */
	struct FDetectionInputs : TTuple<TObjectKey<UPCGComponent>, const IPCGGenSourceBase*, /*RadiusMultiplier*/float, /*UseGenSourceDirection*/bool>
	{
		FDetectionInputs(const UPCGComponent* InOriginalComponent, const IPCGGenSourceBase* InGenSource, float InRadiusMultiplier, bool bInUseGenSourceDirection)
			: TTuple<TObjectKey<UPCGComponent>, const IPCGGenSourceBase*, float, bool>(InOriginalComponent, InGenSource, InRadiusMultiplier, bInUseGenSourceDirection)
		{}

		const UPCGComponent* GetOriginalComponent() const { return Get<0>().ResolveObjectPtr(); }
		const IPCGGenSourceBase* GetGenSource() const { return Get<1>(); }
		float GetGenerationRadiusMultiplier() const { return Get<2>(); }
		bool UseGenSourceDirection() const { return Get<3>(); }
	};

	/** Used to detect when world state (generation sources, cvars etc) have changed enough to warrant rescanning generation cells. */
	struct FDetector
	{
		/** The value in the state cache. Stores transient values so they can later used to detect change. */
		struct FCachedState
		{
			void UpdateFromInputs(const FDetectionInputs& InInputs);

			bool ShouldScanCells(const FDetectionInputs& InInputs) const;

			TOptional<FVector> QuantizedGenSourcePosition;
			TOptional<FVector> QuantizedGenSourceDirection;
			float GenerationRadiusMultiplier = 1.0f;
		};

		/** Compare current state against cached state to determine if a rescan of cells is required. */
		bool IsCellScanRequired(const FDetectionInputs& InInputs);

		/** Called after all cells have been scanned to update the cached state. */
		void OnCellsScanned(const FDetectionInputs& InInputs);

		/** Flush any recorded state, resulting in a rescan of the component on next tick. */
		void FlushCachedState(const UPCGComponent* InOriginalComponent);

	private:
		TMap<FDetectionInputs, FCachedState> StateCache;
	};
}
