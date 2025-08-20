// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Templates/SharedPointer.h"

class UChaosClothAssetBase;
class USkinnedMeshComponent;
struct FManagedArrayCollection;
struct FReferenceSkeleton;
enum class EClothingTeleportMode : uint8;

namespace UE::Chaos::ClothAsset
{
	class FCollisionSources;

	class IClothComponentAdapter
	{
	public:
		virtual const USkinnedMeshComponent& GetOwnerComponent() const = 0;
		virtual FCollisionSources& GetCollisionSources() const = 0;
		virtual TArray<const UChaosClothAssetBase*> GetAssets() const = 0;
		/** Returns the index of the model assigned to the render section, or INDEX_NONE when the model shouldn't be simulated. */
		virtual int32 GetSimulationGroupId(const UChaosClothAssetBase* Asset, int32 ModelId) const = 0;
		virtual const FReferenceSkeleton* GetReferenceSkeleton() const = 0;
		virtual EClothingTeleportMode GetClothTeleportMode() const = 0;
		virtual bool IsSimulationEnabled() const = 0;
		virtual bool IsSimulationSuspended() const = 0;
		virtual bool NeedsResetRestLengths() const = 0;
		virtual const FString& GetRestLengthsMorphTargetName() const = 0;
		virtual float GetClothGeometryScale() const = 0;
		virtual const TArray<TSharedPtr<const FManagedArrayCollection>>& GetPropertyCollections(const UChaosClothAssetBase* Asset, int32 ModelIndex) const = 0;
		virtual const TArray<TSharedPtr<const FManagedArrayCollection>>& GetSolverPropertyCollections() const = 0;
	protected:
		virtual ~IClothComponentAdapter() = default;
	};
}
