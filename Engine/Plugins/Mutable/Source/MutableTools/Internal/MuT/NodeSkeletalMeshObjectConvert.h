// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NodeSkeletalMeshObject.h"

#include "MuR/PassthroughObject.h"
#include "MuR/Ptr.h"
#include "MuT/NodeAnimClass.h"
#include "MuT/NodeSkeletalMesh.h"
#include "UObject/PerPlatformProperties.h"
#include "PerQualityLevelProperties.h"

#define UE_API MUTABLETOOLS_API


namespace UE::Mutable::Private
{
	class NodeSkeletalMeshObjectConvert : public NodeSkeletalMeshObject
	{
	public:
		Ptr<NodeSkeletalMesh> SkeletalMesh;

		Ptr<NodeAnimClass> PostProcessAnimClass;

		PASSTHROUGH_ID PhysicsAssetId = PASSTHROUGH_ID_INVALID;
		PASSTHROUGH_ID ShadowPhysicsAssetId = PASSTHROUGH_ID_INVALID;

		bool bEnablePerPolyCollision = false;
		float DefaultUVChannelDensity = 0.f;

		/** Per LOD settings. Both are NumLODs entries long. */
		TArray<bool> bAllowCPUAccess;
		TArray<bool> bSupportUniformlyDistributedSampling;

		FName Name;
		int32 NumLODs = 0;
		int32 FirstLODAvailable = 0;
		int32 FirstLODResident = 0;
		
		FPerPlatformInt MinLODs;
		FPerQualityLevelInt MinQualityLevelLODs;

		PASSTHROUGH_ID LODSettingsId = PASSTHROUGH_ID_INVALID;
		PASSTHROUGH_ID SkeletonId = PASSTHROUGH_ID_INVALID;

		// Node interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }
	
	protected:
		virtual ~NodeSkeletalMeshObjectConvert() override {}

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API

