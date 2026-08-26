// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Ptr.h"
#include "MuT/NodeBool.h"
#include "MuT/NodePrimitive.h"

#define UE_API MUTABLETOOLS_API

namespace UE::Mutable::Private
{

	class NodePrimitiveConditional : public NodePrimitive
	{
	public:

		Ptr<NodeBool> Condition;

		Ptr<NodePrimitive> True;
		Ptr<NodePrimitive> False;

		// Node interface
		const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:

		/** Forbidden. Manage with the Ptr<> template. */
		virtual ~NodePrimitiveConditional() override = default;

	private:

		static UE_API FNodeType StaticType;
	};

}

#undef UE_API
