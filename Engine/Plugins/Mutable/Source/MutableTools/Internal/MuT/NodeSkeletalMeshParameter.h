// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "HAL/Platform.h"
#include "MuR/Ptr.h"
#include "MuT/NodeRange.h"
#include "MuT/NodeSkeletalMesh.h"

#define UE_API MUTABLETOOLS_API


namespace UE::Mutable::Private
{
	class NodeSkeletalMeshParameter : public NodeSkeletalMesh
	{
	public:
		FString Name;

		FString UID;

		TArray<Ptr<NodeRange>> Ranges;
		
		// Node Interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

		virtual ~NodeSkeletalMeshParameter() override {}

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API
