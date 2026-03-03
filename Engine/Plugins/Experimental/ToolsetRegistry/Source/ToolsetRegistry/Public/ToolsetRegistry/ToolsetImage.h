// Copyright Epic Games, Inc. All Rights Reserved. 

#pragma once

#include "CoreMinimal.h"

#include "ToolsetImage.generated.h"

/// The standard image format that toolsets should return.
USTRUCT(BlueprintType)
struct TOOLSETREGISTRY_API FToolsetImage
{
	GENERATED_BODY()
public:
	/// The format the image is encoded in.
	UPROPERTY(BlueprintReadOnly, Category = "Image")
	FString MimeType;

	/// The image data encoded as a base64 string.
	UPROPERTY(BlueprintReadOnly, Category = "Image")
	FString Data;
	
	/// Populates the ToolsetImage based on a raw color image.
	bool SetFromBitmap(const TArray<FColor>& Bitmap, FIntPoint Dimensions);

	/// Populates the ToolsetImage from a file saved on disk.
	bool SetFromFile(const FString& Path);
};
