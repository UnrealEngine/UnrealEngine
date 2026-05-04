// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NodeSkeletalMeshObject.h"

#include "MuR/Ptr.h"
#include "MuT/NodeSkeletalMesh.h"

#define UE_API MUTABLETOOLS_API


namespace UE::Mutable::Private
{
	class NodeSkeletalMeshObjectConvert : public NodeSkeletalMeshObject
	{
	public:
		Ptr<NodeSkeletalMesh> SkeletalMesh;
		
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

