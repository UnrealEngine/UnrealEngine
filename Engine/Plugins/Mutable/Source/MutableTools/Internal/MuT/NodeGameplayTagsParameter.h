// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "MuR/GameplayTagSet.h"
#include "MuT/NodeGameplayTags.h"

#define UE_API MUTABLETOOLS_API


namespace UE::Mutable::Private
{
	class NodeGameplayTagsParameter : public NodeGameplayTags
	{
	public:
		FGameplayTagSet DefaultValue;
		FString Name;
		FString UID;

		// Node interface
		virtual const FNodeType* GetType() const override { return &StaticType; }
		static const FNodeType* GetStaticType() { return &StaticType; }

	protected:
		/** Forbidden. Manage with the Ptr<> template. */
		virtual ~NodeGameplayTagsParameter() override = default;

	private:
		static UE_API FNodeType StaticType;
	};
}


#undef UE_API
