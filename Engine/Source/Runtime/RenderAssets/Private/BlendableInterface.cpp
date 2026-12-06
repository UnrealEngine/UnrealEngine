// Copyright Epic Games, Inc. All Rights Reserved.

#include "Engine/BlendableInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BlendableInterface)

/** Dummy class needed to support Cast<IBlendableInterface>(Object) */
UBlendableInterface::UBlendableInterface(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}
