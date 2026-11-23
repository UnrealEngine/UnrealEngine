// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Ptr.h"
#include "MuT/NodeAnimClass.h"
#include "MuT/NodeScalar.h"

#define UE_API MUTABLETOOLS_API

namespace UE::Mutable::Private
{
	/** This node selects an output Anim Class from a set of input Anim Classes based on a parameter. */
	class NodeAnimClassSwitch : public NodeAnimClass
	{
	public:

		Ptr<NodeScalar> Parameter;

		TArray<Ptr<NodeAnimClass>> Options;

	public:

		// Node Interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:

		/** Forbidden. Manage with the Ptr<> template. */
		~NodeAnimClassSwitch() = default;

	private:

		static UE_API FNodeType StaticType;

	};
}

#undef UE_API
