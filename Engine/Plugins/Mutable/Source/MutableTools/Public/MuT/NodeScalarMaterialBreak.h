// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuT/Node.h"
#include "MuT/NodeScalar.h"
#include "MuR/Ptr.h"
#include "MuT/NodeMaterial.h"

#define UE_API MUTABLETOOLS_API

namespace mu
{
	/** NodeScalarMaterialBreak class. */
	class NodeScalarMaterialBreak : public NodeScalar
	{
	public:

		Ptr<NodeMaterial> MaterialSource;
		FName ParameterName;

	public:

		// Node Interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:

		/** Forbidden. Manage with the Ptr<> template. */
		~NodeScalarMaterialBreak() {}

	private:

		static UE_API FNodeType StaticType;
	};
}

#undef UE_API
