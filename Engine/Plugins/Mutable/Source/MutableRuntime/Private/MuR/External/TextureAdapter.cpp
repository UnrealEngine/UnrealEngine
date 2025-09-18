// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/External/TextureAdapter.h"

#include "MuR/Image.h"


namespace UE::Mutable
{
	using namespace Private;
	

	FTextureAdapter::FTextureAdapter()
	{
		Image = MakeShared<FImage>();		
	}


	FTextureAdapter::FTextureAdapter(const FTextureAdapter& Other)
	{
		Image->Copy(Other.Image.Get());
	}


	FTextureAdapter& FTextureAdapter::operator=(const FTextureAdapter& Other)
	{
		Image->Copy(Other.Image.Get());
		return *this;
	}
}
