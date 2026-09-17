// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RefCounted.h"

#include "PassthroughObject.h"
#include "Operations.h"
#include "MuR/SystemTypes.h"
#include "MuR/TVariant.h"

#include "MuR/MutableMeshUVChannelInfo.h"

#include "Math/BoxSphereBounds.h"

class UPhysicsAsset;
class USkeletalMesh;
class USkeletalMeshLODSettings;
class USkeleton;


namespace UE::Mutable::Private
{
	class FAnimClass;
	class FLOD;
	class FMaterial;

	class FSkeletalMesh : public FResource
	{
	public:
		// FResource interface
		virtual int32 GetDataSize() const override { return 0; };
		
		TManagedPtr<FSkeletalMesh> Clone() const
		{
			TManagedPtr<FSkeletalMesh> New = MakeManaged<FSkeletalMesh>();

			New->PassthroughObject = PassthroughObject;
			New->PostProcessAnimClass = PostProcessAnimClass;
			New->PhysicsAsset = PhysicsAsset;
			New->ShadowPhysicsAsset = ShadowPhysicsAsset;
			New->bEnablePerPolyCollision = bEnablePerPolyCollision;

			// Shallow copy, LODs and Materials are not necessarily owned by the FSkeletalMesh.
			New->LODs = LODs;	
			New->MaterialSlotMaterials = MaterialSlotMaterials;

			New->MaterialSlotNames = MaterialSlotNames;
			New->MaterialSlotIds = MaterialSlotIds;
			New->MaterialSlotUVChannelDensities = MaterialSlotUVChannelDensities;

			New->FirstLODAvailable = FirstLODAvailable;
			New->FirstLODResident = FirstLODResident;

			New->Bounds = Bounds;

			New->MinLODs = MinLODs;
			New->MinQualityLevelLODs = MinQualityLevelLODs;
		
			New->bAllowCPUAccess = bAllowCPUAccess;
			New->bSupportUniformlyDistributedSampling = bSupportUniformlyDistributedSampling;

			New->LODSettings = LODSettings;
			New->Skeleton = Skeleton;

			New->Name = Name;
			
			New->SkeletalMeshAddress = SkeletalMeshAddress;

			New->OverlayMaterial = OverlayMaterial;
			New->OverlayMaterialMaxDrawDistance = OverlayMaterialMaxDrawDistance;

			return New;
		}

		TManagedPtr<const FAnimClass> PostProcessAnimClass;
		
    	TPassthroughObjectPtr<USkeletalMesh> PassthroughObject;
		
		TPassthroughObjectPtr<UPhysicsAsset> PhysicsAsset;

		TPassthroughObjectPtr<UPhysicsAsset> ShadowPhysicsAsset;

		TPassthroughObjectPtr<USkeletalMeshLODSettings> LODSettings;
		
		TPassthroughObjectPtr<USkeleton> Skeleton;
		
		TPassthroughObjectPtr<UMaterialInterface> OverlayMaterial;
		float OverlayMaterialMaxDrawDistance = 0.0f;

		bool bEnablePerPolyCollision = false;

		TArray<TManagedPtr<const FLOD>> LODs;
		
		TArray<TVariant<FCacheAddress, TManagedPtr<const FMaterial>>> MaterialSlotMaterials;
		TArray<FName> MaterialSlotNames;
		TArray<uint32> MaterialSlotIds;

		TArray<FMutableMeshUVChannelInfo> MaterialSlotUVChannelDensities;

		uint8 FirstLODAvailable = MAX_uint8; // TODO SKMPIN SKO Only
		uint8 FirstLODResident = MAX_uint8; // TODO SKMPIN SKO Only

		/** Bounds measured on the highest detail resident LOD at conversion time. Left zeroed when no resident LOD
		  * carried vertex data. */
		FBoxSphereBounds Bounds = FBoxSphereBounds(ForceInitToZero);

		FPerPlatformInt MinLODs;
		FPerQualityLevelInt MinQualityLevelLODs;
		
		/** Per LOD settings authored on the Skeletal Mesh Object Make node. Both are NumLODs entries long. */
		TArray<bool> bAllowCPUAccess;
		TArray<bool> bSupportUniformlyDistributedSampling;

		FName Name; // TODO SKMPIN SKO Only

		FOperation::ADDRESS SkeletalMeshAddress = 0; // TODO: Temp SKMPIN SKO Only.
	};
}

