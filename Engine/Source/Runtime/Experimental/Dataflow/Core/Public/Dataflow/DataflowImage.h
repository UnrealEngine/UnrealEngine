// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ImageCore.h"

#include "DataflowImage.generated.h"

/** 
* Represents image for dataflow
* type is constrained to Float32 with 1 or 4 channels
*/
USTRUCT()
struct FDataflowImage
{
	GENERATED_USTRUCT_BODY()

	int32 GetWidth() const;
	int32 GetHeight() const;

	/** get the readonly underlying image object */
	const FImage& GetImage() const;

	/** Create a single channel float format image */
	DATAFLOWCORE_API void CreateR32F(int32 Width, int32 Height);

	/** Create a four channels float format image */
	DATAFLOWCORE_API void CreateRGBA32F(int32 Width, int32 Height);

	/**
	* Copy RGBA32F pixels to the image
	* Number of pixels must match and format must be RGBA32F
	* return false if the copy could not be done
	*/
	DATAFLOWCORE_API bool CopyRGBAPixels(TArrayView64<FVector4f> Pixels);

	/** 
	* Convert the current image to a 4 channel float pixel format 
	* previous data is kept 
	*/
	DATAFLOWCORE_API void ConvertToRGBA32F();

	bool Serialize(FArchive& Ar);

private:
	FImage Image;
};

template<> struct TStructOpsTypeTraits<FDataflowImage> : public TStructOpsTypeTraitsBase2<FDataflowImage>
{
	enum
	{
		WithSerializer = true,
	};
};