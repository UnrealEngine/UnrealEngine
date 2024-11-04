// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuT/NodeMeshPrivate.h"

#include "MuT/NodeMeshConstant.h"


namespace mu
{
	class NodeLayout;

	class NodeMeshConstant::Private : public NodeMesh::Private
	{
	public:

		static FNodeType s_type;

		TSharedPtr<FMesh> Value;

		TArray<Ptr<NodeLayout>> Layouts;

		struct FMorph
		{
			FString Name;
			TSharedPtr<FMesh> MorphedMesh;
		};

		TArray<FMorph> Morphs;

	};

}
