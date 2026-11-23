// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuT/NodeSkeletalMesh.h"

#include "MuR/Ptr.h"
#include "MuT/Node.h"

#define UE_API MUTABLETOOLS_API


namespace UE::Mutable::Private
{
	/** Node that bakes a SkinWeightProfile into the skin weights of a skeletal mesh and discards the profile. */
	class NodeSkeletalMeshBakeSkinWeightProfile : public NodeSkeletalMesh
	{
	public:
		/** Name of the SkinWeightProfile to bake. */
		FName ProfileName = NAME_None;

		Ptr<NodeSkeletalMesh> Source;

		// Node interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:
		/** Forbidden. Manage with the Ptr<> template. */
		virtual ~NodeSkeletalMeshBakeSkinWeightProfile() override = default;

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API
