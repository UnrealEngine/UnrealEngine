// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RefCounted.h"

#include "PassthroughObject.h"
#include "Operations.h"

class USkeletalMesh;


namespace UE::Mutable::Private
{
	class FLOD;
	class FMaterial;
	
	class FSkeletalMesh : public FResource
	{
	public:
		// FResource interface
		virtual int32 GetDataSize() const override { return 0; }
		
    	TPassthroughObjectPtr<USkeletalMesh> PassthroughObject;
		
		TArray<TManagedPtr<const FLOD>> LODs;
		
		TArray<TVariant<FOperation::ADDRESS, TManagedPtr<const FMaterial>>> MaterialSlotMaterials;
		TArray<FName> MaterialSlotNames;
		TArray<uint32> MaterialSlotIds;
		TArray<uint32> MaterialSlotExternalIds;
		
		uint8 FirstLODAvailable = MAX_uint8;
		uint8 NumStreamedLODs = MAX_uint8;
	};
}

