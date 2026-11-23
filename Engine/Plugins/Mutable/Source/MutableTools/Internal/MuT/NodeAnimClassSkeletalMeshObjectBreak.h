// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Ptr.h"
#include "MuT/NodeAnimClass.h"
#include "MuT/NodeSkeletalMeshObject.h"


#define UE_API MUTABLETOOLS_API

namespace UE::Mutable::Private
{
	/** Provided a skeletal mesh object get the Post Process Anim Blueprint of that given mesh */
	class NodeAnimClassSkeletalMeshObjectBreak : public NodeAnimClass
	{
	public:

		/** The skeletal mesh object where to get the Post Process Anim Blueprint from */
		Ptr<NodeSkeletalMeshObject> SkeletalMeshObject;

		// Node Interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:
		// Forbidden. Manage with the Ptr<> template.
		virtual ~NodeAnimClassSkeletalMeshObjectBreak() override {}

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API
