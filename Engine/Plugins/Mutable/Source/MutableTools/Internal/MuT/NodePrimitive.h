// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuT/Node.h"

#define UE_API MUTABLETOOLS_API

namespace UE::Mutable::Private
{
	/** Base class of any node that outputs an primitive. */
	class NodePrimitive : public Node
	{
	public:

		// Node interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:

		/** Forbidden. Manage with the Ptr<> template. */
		virtual ~NodePrimitive() override = default;

	private:

		static UE_API FNodeType StaticType;

	};

}

#undef UE_API
