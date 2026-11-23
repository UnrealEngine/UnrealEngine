// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Ptr.h"
#include "MuT/NodeProjector.h"
#include "MuT/NodeScalar.h"

#define UE_API MUTABLETOOLS_API

namespace UE::Mutable::Private
{

	/** This node selects an output Projector from a set of input Projectors based on a parameter. */
	class NodeProjectorSwitch : public NodeProjector
	{
	public:

		Ptr<NodeScalar> Parameter;

		TArray<Ptr<NodeProjector>> Options;

	public:

		// Node Interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:

		/** Forbidden. Manage with the Ptr<> template. */
		~NodeProjectorSwitch() = default;

	private:

		static UE_API FNodeType StaticType;

	};

}

#undef UE_API
