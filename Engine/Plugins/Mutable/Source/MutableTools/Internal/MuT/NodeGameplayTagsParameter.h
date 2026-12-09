// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
