// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "MuR/Ptr.h"
#include "MuT/NodeGameplayTags.h"

#define UE_API MUTABLETOOLS_API


namespace UE::Mutable::Private
{
	/** Appends any number of sets of Gameplay Tags, without duplicates. Null inputs are ignored. */
	class NodeGameplayTagsAppend : public NodeGameplayTags
	{
	public:
		TArray<Ptr<NodeGameplayTags>> Inputs;

		// Node interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:
		/** Forbidden. Manage with the Ptr<> template. */
		virtual ~NodeGameplayTagsAppend() override = default;

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API
