// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/PrimitiveExpr.h"
#include "MuT/NodePrimitive.h"
#include "MuT/NodeRange.h"

#define UE_API MUTABLETOOLS_API

namespace UE::Mutable::Private
{

	class NodePrimitiveParameter : public NodePrimitive
	{
	public:

		FPrimitiveExpr DefaultValue;

		FString Name;
		FString Uid;

		TArray<Ptr<NodeRange>> Ranges;

		// Node interface
		const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:

		/** Forbidden. Manage with the Ptr<> template. */
		virtual ~NodePrimitiveParameter() override = default;

	private:

		static UE_API FNodeType StaticType;
	};

}

#undef UE_API
