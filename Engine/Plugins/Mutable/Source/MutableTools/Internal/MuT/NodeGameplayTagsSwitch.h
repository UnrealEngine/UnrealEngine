// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "MuR/Ptr.h"
#include "MuT/NodeGameplayTags.h"
#include "MuT/NodeScalar.h"

#define UE_API MUTABLETOOLS_API


namespace UE::Mutable::Private
{
	/** Selects a set of Gameplay Tags from a set of options based on an enum parameter. */
	class NodeGameplayTagsSwitch : public NodeGameplayTags
	{
	public:
		Ptr<NodeScalar> Parameter;

		TArray<Ptr<NodeGameplayTags>> Options;

		// Node interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:
		/** Forbidden. Manage with the Ptr<> template. */
		virtual ~NodeGameplayTagsSwitch() override = default;

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API
