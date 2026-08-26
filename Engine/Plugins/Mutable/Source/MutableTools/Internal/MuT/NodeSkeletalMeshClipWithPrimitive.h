// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NodeSkeletalMesh.h"
#include "MuR/Ptr.h"
#include "MuR/Types.h"
#include "MuT/Node.h"
#include "MuT/NodePrimitive.h"

#define UE_API MUTABLETOOLS_API

namespace UE::Mutable::Private
{
	class NodeSkeletalMeshClipWithPrimitive : public NodeSkeletalMesh
	{
	public:

		Ptr<NodeSkeletalMesh> Source;
		Ptr<NodePrimitive> ClipPrimitive;

		EFaceCullStrategy FaceCullStrategy = EFaceCullStrategy::AllVerticesCulled;

		// Node interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:

		/** Forbidden. Manage with the Ptr<> template. */
		inline ~NodeSkeletalMeshClipWithPrimitive() = default;

	private:

		static UE_API FNodeType StaticType;

	};
}

#undef UE_API
