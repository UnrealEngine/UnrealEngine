// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NodeSkeletalMeshParameter.h"
#include "MuR/Ptr.h"
#include "MuT/Node.h"
#include "MuT/NodeMesh.h"
#include "MuT/NodeLayout.h"

#define UE_API MUTABLETOOLS_API

namespace UE::Mutable::Private
{
	class NodeMeshSkeletalMeshBreak : public NodeMesh
	{
	public:
		TManagedPtr<FMesh> ReferenceMesh;

		TArray<Ptr<NodeLayout>> Layouts;

		TArray<FName> RealTimeMorphNames;

		uint8 LODIndex = 0;

		uint8 SectionIndex = 0;

		uint8 ConversionFlags = 0;

		int8 BonePosePriority = 0;
		int8 SocketPriority = 0;

		bool bAutomaticLODs = false;

		Ptr<NodeSkeletalMeshParameter> SkeletalMeshParameter;
		
		// Node Interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:
		/** Forbidden. Manage with the Ptr<> template. */
		virtual ~NodeMeshSkeletalMeshBreak() override {}

	private:
		static UE_API FNodeType StaticType;
	};

}

#undef UE_API
