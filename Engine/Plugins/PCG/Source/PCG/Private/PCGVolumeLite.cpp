// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGVolumeLite.h"

#include "PCGComponentLite.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGVolumeLite)

APCGVolumeLite::APCGVolumeLite(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass<UPCGComponentLite>("PCG Component"))
{
}

