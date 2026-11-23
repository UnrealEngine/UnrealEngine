// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Ptr.h"
#include "MuT/NodeScalar.h"
#include "MuT/NodeSkeletalMeshObject.h"


#define UE_API MUTABLETOOLS_API

namespace UE::Mutable::Private
{
	/** Provided a skeletal mesh object get the overlay material max draw distance of that given mesh */
	class NodeScalarSkeletalMeshObjectBreak : public NodeScalar
	{
	public:

		/** The skeletal mesh object where to get the max draw distance from */
		Ptr<NodeSkeletalMeshObject> SkeletalMeshObject;
		
		// Node Interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:
		// Forbidden. Manage with the Ptr<> template.
		virtual ~NodeScalarSkeletalMeshObjectBreak() override {}

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API
