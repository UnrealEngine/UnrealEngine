// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/External/TextureAdapter.h"

#include "MuR/Image.h"


namespace UE::Mutable
{
	FTextureAdapter::FTextureAdapter()
	{
		Image = MakeShared<Private::FImage>();		
	}


	FTextureAdapter::FTextureAdapter(const FTextureAdapter& Other)
	{
		Image = MakeShared<Private::FImage>();
		Image->Copy(Other.Image.Get());
	}


	FTextureAdapter& FTextureAdapter::operator=(const FTextureAdapter& Other)
	{
		Image->Copy(Other.Image.Get());
		return *this;
	}
}
