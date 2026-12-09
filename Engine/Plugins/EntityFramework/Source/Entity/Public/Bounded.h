// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Entity.h"
#include "SpatialMath/Vector3.h"
#include "SceneGraph.bounded.gen.h"
#include "Bounded.generated.h"

#define UE_API ENTITY_API

USTRUCT(BlueprintType, Verse = (Name = "bounded_box", persona_constructible))
struct FBoundedBox
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Bounded Box")
	FVVector3 BoxMin;
	
	UPROPERTY(VisibleAnywhere, Category = "Bounded Box")
	FVVector3 BoxMax;
	
	UPROPERTY(VisibleAnywhere, Category = "Bounded Box")
	bool bValid = false;

	static UE_API FBoundedBox FromFBox(const FBox& InBox);

	static UE_API FBox ToFBox(const FBoundedBox& InBoundedBox);
};

namespace UE::SceneGraphAPI
{
	ENTITY_API FBox GetSelfGlobalBounds(TNonNullPtr<const verse::entity> InEntity);
	ENTITY_API FBox GetSelfLocalBounds(TNonNullPtr<const verse::entity> InEntity);
	ENTITY_API FBox GetGlobalBounds(TNonNullPtr<const verse::entity> InEntity);
	ENTITY_API FBox GetLocalBounds(TNonNullPtr<const verse::entity> InEntity);
}

#undef UE_API
