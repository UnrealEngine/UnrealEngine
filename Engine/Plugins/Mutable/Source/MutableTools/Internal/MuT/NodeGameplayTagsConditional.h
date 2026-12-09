// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MuR/Ptr.h"
#include "MuT/NodeBool.h"
#include "MuT/NodeGameplayTags.h"

#define UE_API MUTABLETOOLS_API


namespace UE::Mutable::Private
{
	/** Selects a set of Gameplay Tags between two options based on a boolean condition. */
	class NodeGameplayTagsConditional : public NodeGameplayTags
	{
	public:
		Ptr<NodeBool> Condition;

		Ptr<NodeGameplayTags> True;

		Ptr<NodeGameplayTags> False;

		// Node interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:
		/** Forbidden. Manage with the Ptr<> template. */
		virtual ~NodeGameplayTagsConditional() override = default;

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API
