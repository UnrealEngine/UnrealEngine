// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Ptr.h"
#include "MuR/RefCounted.h"
#include "MuT/Node.h"
#include "MuT/NodeAnimClass.h"

#define UE_API MUTABLETOOLS_API

namespace UE::Mutable::Private
{
	/** This node selects an output Anim Class from a set of input Anim Classes based on active tags. */
	class NodeAnimClassVariation : public NodeAnimClass
	{
	public:

		Ptr<NodeAnimClass> DefaultAnimClass;

		struct FVariation
		{
			Ptr<NodeAnimClass> AnimClass;
			FString Tag;
		};

		TArray<FVariation> Variations;


		// Node Interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:

		/** Forbidden. Manage with the Ptr<> template. */
		~NodeAnimClassVariation() = default;

	private:

		static UE_API FNodeType StaticType;

	};
}

#undef UE_API
