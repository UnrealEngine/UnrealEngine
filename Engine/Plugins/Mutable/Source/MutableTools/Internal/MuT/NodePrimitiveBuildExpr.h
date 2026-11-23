// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "MuR/PrimitiveExpr.h"
#include "MuR/Ptr.h"
#include "MuT/NodePrimitive.h"

#define UE_API MUTABLETOOLS_API

namespace UE::Mutable::Private
{

	/** Combine primitives with a boolean operation */
	class NodePrimitiveBuildExpr : public NodePrimitive
	{
	public:

		FPrimitiveExpr::EOpType Operation = FPrimitiveExpr::EOpType::Union;

		TArray<Ptr<NodePrimitive>> Operants;

		// Node interface
		const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:

		/** Forbidden. Manage with the Ptr<> template. */
		virtual ~NodePrimitiveBuildExpr() override = default;

	private:

		static UE_API FNodeType StaticType;
	};

}

#undef UE_API
