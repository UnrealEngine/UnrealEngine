// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"

#include "TextureSourceBlock.generated.h"

#define UE_API RENDERASSETS_API

/** Placement and size of one block (UDIM tile) of texture source data. */
USTRUCT()
struct FTextureSourceBlock
{
	GENERATED_USTRUCT_BODY()

	UE_API FTextureSourceBlock();

	UPROPERTY(VisibleAnywhere, Category = TextureSource)
	int32 BlockX;

	UPROPERTY(VisibleAnywhere, Category = TextureSource)
	int32 BlockY;

	UPROPERTY(VisibleAnywhere, Category = TextureSource)
	int32 SizeX;

	UPROPERTY(VisibleAnywhere, Category = TextureSource)
	int32 SizeY;

	UPROPERTY(VisibleAnywhere, Category = TextureSource)
	int32 NumSlices;

	UPROPERTY(VisibleAnywhere, Category = TextureSource)
	int32 NumMips;
};

#undef UE_API
