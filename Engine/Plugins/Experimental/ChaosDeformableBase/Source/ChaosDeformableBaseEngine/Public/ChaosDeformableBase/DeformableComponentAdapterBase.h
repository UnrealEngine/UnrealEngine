// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"
#include "Components/SkinnedMeshComponent.h"

class UChaosDeformableAssetBase;
class UObject;
struct FManagedArrayCollection;
struct FReferenceSkeleton;
enum class EClothingTeleportMode : uint8;

namespace UE::Chaos::Deformable
{
	class FCollisionSources;

	/** One simulation group's composition: its render group id and the asset models recomposing it, in bind order. */
	template<typename AssetType>
	struct TSimulationGroupDescriptor
	{
		int32 SimulationGroupId = INDEX_NONE;
		TArray<TPair<const AssetType*, int32>> AssetModels;
	};

	/**
	 * Common host adapter for the deformable asset family simulation proxies.
	 * Implemented by the dedicated components and the skeletal mesh clothing bridges; typed asset and simulation model access is added by the per-family derived interfaces.
	 */
	class IDeformableComponentAdapterBase
	{
	public:
		/**
		 * Return the SkinnedMeshComponent owning this adapter.
		 * It can be this object pointer or a different owner component if this interface isn't directly implemented on a component.
		 */
		virtual const USkinnedMeshComponent& GetOwnerComponent() const = 0;

		/** Return the collision sources to use in the simulation proxy. */
		virtual FCollisionSources& GetCollisionSources() const = 0;

		/**
		 * Return the simulation group id assigned to the asset model (also the render section's CorrespondClothAssetIndex and the simulation data map key), or INDEX_NONE when the model shouldn't be simulated.
		 * Several asset models may map to one group id when a group recomposes its data from more than one model.
		 */
		virtual int32 GetSimulationGroupId(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const = 0;

		/**
		 * Return the next SimulationGroupId when multiple group IDs are sharing the same simulated model,
		 * or INDEX_NONE when SimulationGroupId is the last linked element.
		 * Use GetSimulationGroupId() to get the initial ID, and call GetNextLinkedSimulationGroupId() with the previous ID
		 * to retrieve the subsequent linked IDs.
		 * This function allows for a single simulated model to update multiple simulation data slots.
		 */
		virtual int32 GetNextLinkedSimulationGroupId(int32 PrevSimulationGroupId) const { return INDEX_NONE; }

		/** Return the reference skeleton as passed to the component renderer. */
		virtual const FReferenceSkeleton* GetReferenceSkeleton() const = 0;

		/** Return the current teleport mode. */
		virtual EClothingTeleportMode GetTeleportMode() const = 0;

		/** Return whether the simulation is enabled. */
		virtual bool IsSimulationEnabled() const = 0;

		/** Return whether the simulation is currently suspended. */
		virtual bool IsSimulationSuspended() const = 0;

		/** Return whether the simulation mesh rest lengths need to be reset. */
		virtual bool NeedsResetRestLengths() const = 0;

		/** Return the name of the morph target used to reset the rest lengths. */
		virtual const FString& GetRestLengthsMorphTargetName() const = 0;

		/** Return the scale applied to all simulated geometries (meshes and collisions) in order to simulate in a different scale space. */
		virtual float GetGeometryScale() const = 0;

		/** Return the runtime property collections used for modifications of the specified asset simulation model. */
		virtual const TArray<TSharedPtr<const FManagedArrayCollection>>& GetPropertyCollections(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const = 0;

		/** Return the runtime solver property collections. */
		virtual const TArray<TSharedPtr<const FManagedArrayCollection>>& GetSolverPropertyCollections() const = 0;

		/** Clear all property collections dirty flags. This is handled by the simulation proxy once the collections have been copied. */
		virtual void ClearPropertyCollectionsDirtyFlags(int32 LodIndex) const {}

		/** Return true when any of the simulated assets LOD models have valid simulation data, or false otherwise. */
		virtual bool HasAnySimulationMeshData(int32 LodIndex) const = 0;

		/** Return the current animation curve values used to drive simulation parameters, as curve name/value pairs. */
		virtual TArray<TPair<FName, float>> GetAnimationCurveValues() const
		{
			return {};
		}

		/** Return the object used as the owner key of the per-frame input buffers. */
		virtual const UObject* GetOwnerObject() const
		{
			return &GetOwnerComponent();
		}

	protected:
		virtual ~IDeformableComponentAdapterBase() = default;

		/** Append the default simulation groups: one group per simulated model, plus one group per linked id sharing that model. */
		template<typename AssetType>
		void GatherModelSimulationGroups(TConstArrayView<const AssetType*> Assets, TArray<TSimulationGroupDescriptor<AssetType>>& OutSimulationGroups) const
		{
			for (const AssetType* const Asset : Assets)
			{
				const int32 NumModels = Asset ? Asset->GetNumSimulationModels() : 0;
				for (int32 ModelIndex = 0; ModelIndex < NumModels; ++ModelIndex)
				{
					for (int32 SimulationGroupId = GetSimulationGroupId(Asset, ModelIndex);
						SimulationGroupId != INDEX_NONE;
						SimulationGroupId = GetNextLinkedSimulationGroupId(SimulationGroupId))
					{
						TSimulationGroupDescriptor<AssetType>& Descriptor = OutSimulationGroups.AddDefaulted_GetRef();
						Descriptor.SimulationGroupId = SimulationGroupId;
						Descriptor.AssetModels.Emplace(Asset, ModelIndex);
					}
				}
			}
		}
	};
}
