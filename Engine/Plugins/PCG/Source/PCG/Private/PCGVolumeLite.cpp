// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGVolumeLite.h"

#include "PCGComponentLite.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGVolumeLite)

APCGVolumeLite::APCGVolumeLite(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass<UPCGComponentLite>("PCG Component"))
{
}

