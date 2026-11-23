// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Ptr.h"
#include "MuT/NodeAnimClass.h"
#include "MuT/NodeSkeletalMesh.h"


#define UE_API MUTABLETOOLS_API

namespace UE::Mutable::Private
{
	/** Provided a mesh get the Post Process Anim Blueprint of that given mesh */
	class NodeAnimClassSkeletalMeshBreak : public NodeAnimClass
	{
	public:

		/** The mesh where to get the Post Process Anim Blueprint from */
		Ptr<NodeSkeletalMesh> SkeletalMesh;

		// Node Interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:
		// Forbidden. Manage with the Ptr<> template.
		virtual ~NodeAnimClassSkeletalMeshBreak() override {}

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API
