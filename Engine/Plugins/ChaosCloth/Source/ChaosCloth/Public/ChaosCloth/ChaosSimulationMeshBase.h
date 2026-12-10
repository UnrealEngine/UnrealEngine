// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Chaos/Core.h"
#include "Chaos/PBDSoftsEvolutionFwd.h"
#include "Containers/ContainersFwd.h"
#include "EngineDefines.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"

#define UE_API CHAOSCLOTH_API

struct FManagedArrayCollection;

namespace Chaos
{
	// Simulation mesh inputs shared by all simulation types: per LOD source collections and weight maps, and the per frame skinning pose
	class FSimulationMeshBase
	{
	public:
		UE_API explicit FSimulationMeshBase(const FString& InDebugName);

		UE_API virtual ~FSimulationMeshBase();

		FSimulationMeshBase(const FSimulationMeshBase&) = delete;
		FSimulationMeshBase(FSimulationMeshBase&&) = delete;
		FSimulationMeshBase& operator=(const FSimulationMeshBase&) = delete;
		FSimulationMeshBase& operator=(FSimulationMeshBase&&) = delete;

#if !UE_BUILD_SHIPPING
		const FString& GetDebugName() const { return DebugName; }
#else
		const FString& GetDebugName() const { return FText::GetEmpty().ToString(); }
#endif
		FName GetReferenceBoneName() const
		{
#if UE_ENABLE_DEBUG_DRAWING
			return ReferenceBoneName;
#else
			return NAME_None;
#endif
		}
		FName GetRotationReferenceBoneName() const
		{
#if UE_ENABLE_DEBUG_DRAWING
			return RotationReferenceBoneName;
#else
			return NAME_None;
#endif
		}

		/* Return the number of LODs on this mesh. */
		virtual int32 GetNumLODs() const = 0;

		/* Return the mesh LOD Index. The returned value can then be used to switch LODs on the simulation object. */
		virtual int32 GetLODIndex() const = 0;

		/* Return the mesh LOD Index for a given owner LOD index. */
		virtual int32 GetLODIndexFromOwnerLODIndex(int32 OwnerLODIndex) const
		{
			// This default implementation assumes OwnerLODIndex == mesh LOD Index.
			// Override this method if you have some other mapping.
			return IsValidLODIndex(OwnerLODIndex) ? OwnerLODIndex : INDEX_NONE;
		}

		/* Return the owner component LOD Index from the specified mesh LOD index, or 0 if the owner LOD cannot be determined. The mapping between the mesh LOD and the owner component LOD is not necessarily one to one. */
		virtual int32 GetOwnerLODIndex(int32 LODIndex) const = 0;

		/* Return whether the specified LOD index is valid. */
		virtual bool IsValidLODIndex(int32 LODIndex) const = 0;

		/* Return all weight maps associated with this mesh returned in the same order as GetWeightMaps. */
		virtual TArray<FName> GetWeightMapNames(int32 LODIndex) const = 0;

		/* Return a map of all weight map names associated with this mesh to the index in the array returned by GetWeightMaps. */
		virtual TMap<FString, int32> GetWeightMapIndices(int32 LODIndex) const = 0;

		/* Return the specified LOD's weight map. */
		virtual TArray<TConstArrayView<FRealSingle>> GetWeightMaps(int32 LODIndex) const = 0;

		/* Return the bone to treat as the root of the simulation space. */
		virtual int32 GetReferenceBoneIndex() const = 0;

		/* Return the optional bone providing the orientation of Reference Bone Space, or INDEX_NONE to use the reference bone. */
		virtual int32 GetRotationReferenceBoneIndex() const { return INDEX_NONE; }

		/* Return the transform of the bone treated as the root of the simulation space. */
		virtual FTransform GetReferenceBoneTransform() const = 0;

		/* Return the transform of the bone providing the orientation of Reference Bone Space (velocity scale, wind, local damping), the reference bone by default. */
		virtual FTransform GetRotationReferenceBoneTransform() const { return GetReferenceBoneTransform(); }

		/* Return the bone transforms as required when updating the collider pose. */
		virtual const TArray<FTransform>& GetBoneTransforms() const = 0;

		/* Return the transform of the bone treated as the root of the simulation space. */
		virtual const FTransform& GetComponentToWorldTransform() const = 0;

		/* Return the skinning matrices. */
		virtual const TArray<FMatrix44f>& GetRefToLocalMatrices() const = 0;

		/* Return the bone map used to remap the used bones index into the correct skinning matrix index. */
		virtual TConstArrayView<int32> GetBoneMap() const = 0;

		/** Return this mesh uniform scale as the maximum of the three axis scale value. */
		UE_API virtual Softs::FSolverReal GetScale() const;

		/** Return the associated ManagedArrayCollection for this LOD, if it exists. */
		virtual TSharedPtr<const FManagedArrayCollection> GetManagedArrayCollection(int32 LODIndex) const
		{
			return TSharedPtr<const FManagedArrayCollection>();
		}

	private:
#if !UE_BUILD_SHIPPING
		/** Debug name of the source component. */
		FString DebugName;
#endif

	protected:
#if UE_ENABLE_DEBUG_DRAWING
		FName ReferenceBoneName = NAME_None;
		FName RotationReferenceBoneName = NAME_None;
#endif
	};
} // namespace Chaos

#undef UE_API
