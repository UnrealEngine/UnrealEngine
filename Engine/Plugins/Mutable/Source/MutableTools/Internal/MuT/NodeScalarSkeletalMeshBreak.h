// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Ptr.h"
#include "MuT/NodeScalar.h"
#include "MuT/NodeSkeletalMesh.h"


#define UE_API MUTABLETOOLS_API

namespace UE::Mutable::Private
{
	/** Provided a mesh get the overlay material max draw distance of that given mesh */
	class NodeScalarSkeletalMeshBreak : public NodeScalar
	{
	public:

		/** The mesh where to get the max draw distance from */
		Ptr<NodeSkeletalMesh> SkeletalMesh;
		
		// Node Interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:
		// Forbidden. Manage with the Ptr<> template.
		virtual ~NodeScalarSkeletalMeshBreak() override {}

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API
