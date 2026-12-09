// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Templates/SharedPointer.h"

#include "ChaosClothAsset/ClothAssetBase.h"
#include "ChaosDeformableBase/DeformableComponentAdapterBase.h"

class UChaosClothAssetBase;
struct FChaosClothSimulationModel;
enum class EClothingTeleportMode : uint8;

namespace UE::Chaos::ClothAsset
{
	using FCollisionSources = UE::Chaos::Deformable::FCollisionSources;

	class IClothComponentAdapter : public UE::Chaos::Deformable::IDeformableComponentAdapterBase
	{
	public:
		/** Return the list of cloth/outfit assets in use by this adapter. */
		virtual TArray<const UChaosClothAssetBase*> GetAssets() const = 0;

		UE_DEPRECATED(6.0, "Override GetTeleportMode() instead.")
		virtual EClothingTeleportMode GetClothTeleportMode() const { return EClothingTeleportMode::None; }

		UE_DEPRECATED(6.0, "Override GetGeometryScale() instead.")
		virtual float GetClothGeometryScale() const { return 1.f; }

		virtual EClothingTeleportMode GetTeleportMode() const override
		{
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			return GetClothTeleportMode();
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
		}

		virtual float GetGeometryScale() const override
		{
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			return GetClothGeometryScale();
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
		}

		/** Return the cloth simulation model at ModelIndex for Asset. */
		CHAOSCLOTHASSETENGINE_API virtual TSharedPtr<const FChaosClothSimulationModel> GetActiveClothSimulationModel(const UChaosClothAssetBase* Asset, int32 ModelIndex) const;

		/** One simulation group's composition: its render group id and the asset models recomposing it, in bind order. */
		using FSimulationGroupDescriptor = UE::Chaos::Deformable::TSimulationGroupDescriptor<UChaosClothAssetBase>;

		/**
		 * Append a descriptor for every simulation group to write simulation data for.
		 * Each group keys a render section and a slot of the simulation data map, and lists its asset and model pairs in recomposition order.
		 */
		CHAOSCLOTHASSETENGINE_API virtual void GatherSimulationGroups(TArray<FSimulationGroupDescriptor>& OutSimulationGroups) const;

	protected:
		virtual ~IClothComponentAdapter() = default;
	};
}
