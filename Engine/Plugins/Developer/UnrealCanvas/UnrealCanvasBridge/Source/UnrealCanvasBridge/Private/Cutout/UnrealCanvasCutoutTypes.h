// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UnrealCanvasCutoutTypes.generated.h"

class UTexture2D;

/**
 * One image variant. Cutouts hold an array of these so a single placed actor
 * can swap between multiple poses / materials / styles without re-spawning.
 */
USTRUCT(BlueprintType)
struct FCutoutVariant
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cutout")
	TObjectPtr<UTexture2D> Texture = nullptr;

	/** Free-form display label — pose name, style tag, etc. Surfaces in the
	 *  Details panel header and in the MCP tools' ListCutouts response. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cutout")
	FString Label;
};
