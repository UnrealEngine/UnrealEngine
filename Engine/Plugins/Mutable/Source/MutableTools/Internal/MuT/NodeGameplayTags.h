// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuT/Node.h"

#define UE_API MUTABLETOOLS_API


namespace UE::Mutable::Private
{
	/** Base of the nodes that generate a set of Gameplay Tags. */
	class NodeGameplayTags : public Node
	{
	public:
		// Node interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:
		virtual ~NodeGameplayTags() override = default;

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API
