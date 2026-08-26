// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RefCounted.h"

#include "PassthroughObject.h"
#include "Operations.h"

class UPhysicsAsset;
class USkeletalMesh;
class USkeletalMeshLODSettings;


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
			New->DefaultUVChannelDensity = DefaultUVChannelDensity;

			// Shallow copy, LODs and Materials are not necesarily owned by the FSkeletalMesh.
			New->LODs = LODs;	
			New->MaterialSlotMaterials = MaterialSlotMaterials;

			New->MaterialSlotNames = MaterialSlotNames;
			New->MaterialSlotIds = MaterialSlotIds;
			
			New->FirstLODAvailable = FirstLODAvailable;
			New->FirstLODResident = FirstLODResident;
		
			New->MinLODs = MinLODs;
			New->MinQualityLevelLODs = MinQualityLevelLODs;
		
			New->ScreenSize = ScreenSize;
			New->LODHysteresis = LODHysteresis;
			New->bSupportUniformlyDistributedSampling = bSupportUniformlyDistributedSampling;
			New->bAllowCPUAccess = bAllowCPUAccess;

			New->LODSettings = LODSettings;

			New->Name = Name;
			
			return New;
		}

    	TPassthroughObjectPtr<USkeletalMesh> PassthroughObject;

		TManagedPtr<const FAnimClass> PostProcessAnimClass;

		TPassthroughObjectPtr<UPhysicsAsset> PhysicsAsset;

		TPassthroughObjectPtr<UPhysicsAsset> ShadowPhysicsAsset;

		bool bEnablePerPolyCollision = false;

		float DefaultUVChannelDensity = 0.f;

		TArray<TManagedPtr<const FLOD>> LODs;
		
		TArray<TVariant<FOperation::ADDRESS, TManagedPtr<const FMaterial>>> MaterialSlotMaterials;
		TArray<FName> MaterialSlotNames;
		TArray<uint32> MaterialSlotIds;
		
		uint8 FirstLODAvailable = MAX_uint8; // TODO SKMPIN SKO Only
		uint8 FirstLODResident = MAX_uint8; // TODO SKMPIN SKO Only
		
		FPerPlatformInt MinLODs;
		FPerQualityLevelInt MinQualityLevelLODs;
		
		TArray<float> ScreenSize;
		TArray<float> LODHysteresis;
		TArray<bool> bSupportUniformlyDistributedSampling;
		TArray<bool> bAllowCPUAccess;

		/** LOD settings asset authored on the Skeletal Mesh Object Make node. Optional. */
		TPassthroughObjectPtr<USkeletalMeshLODSettings> LODSettings;

		FName Name; // TODO SKMPIN SKO Only
	};
}

