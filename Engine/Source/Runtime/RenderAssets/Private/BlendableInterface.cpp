// Copyright Epic Games, Inc. All Rights Reserved.

#include "Engine/BlendableInterface.h"

#include "Materials/MaterialInstanceDynamic.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BlendableInterface)

/** Dummy class needed to support Cast<IBlendableInterface>(Object) */
UBlendableInterface::UBlendableInterface(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

FPostProcessMaterialNode::FPostProcessMaterialNode(UMaterialInstanceDynamic* InMID, EBlendableLocation InLocation, int32 InPriority, bool InbIsBlendable)
	: Material(InMID), MID(InMID), Location(InLocation), Priority(InPriority), bIsBlendable(InbIsBlendable)
{
	check(IsValid());
}
