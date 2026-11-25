// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/GameplayTagSet.h"
#include "MuT/NodeGameplayTags.h"

#define UE_API MUTABLETOOLS_API


namespace UE::Mutable::Private
{
	class NodeGameplayTagsConstant : public NodeGameplayTags
	{
	public:
		FGameplayTagSet Value;

		// Node interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:
		/** Forbidden. Manage with the Ptr<> template. */
		virtual ~NodeGameplayTagsConstant() override = default;

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API
