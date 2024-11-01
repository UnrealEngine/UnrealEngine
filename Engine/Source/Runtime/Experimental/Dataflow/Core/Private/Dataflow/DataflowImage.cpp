// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowImage.h"

int32 FDataflowImage::GetWidth() const
{
	return Image.GetWidth();
}

int32 FDataflowImage::GetHeight() const
{
	return Image.GetHeight();
}

const FImage& FDataflowImage::GetImage() const
{
	return Image;
}

void FDataflowImage::CreateR32F(int32 Width, int32 Height)
{
	Image.Init(Width, Height, ERawImageFormat::R32F, EGammaSpace::Linear);
}

void FDataflowImage::CreateRGBA32F(int32 Width, int32 Height)
{
	Image.Init(Width, Height, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
}

bool FDataflowImage::CopyRGBAPixels(TArrayView64<FVector4f> Pixels)
{
	if (Image.Format != ERawImageFormat::Type::RGBA32F)
	{
		return false;
	}
	if ((GetWidth() * GetHeight()) != Pixels.Num())
	{
		return false;
	}
	const FImageView SrcImage(Pixels.GetData(), GetWidth(), GetHeight(), /*NumSlices*/1, ERawImageFormat::Type::RGBA32F, EGammaSpace::Linear);
	FImageCore::CopyImage(SrcImage, Image);
	return true;
}

void FDataflowImage::ConvertToRGBA32F()
{
	Image.ChangeFormat(ERawImageFormat::RGBA32F, EGammaSpace::Linear);
}

bool FDataflowImage::Serialize(FArchive& Ar)
{
	FImageInfo Info(Image);
	uint8 FormatAsInt = static_cast<uint8>(Info.Format);
	uint8 GammaSpaceAsInt = static_cast<uint8>(Info.GammaSpace);

	Ar << Info.SizeX;
	Ar << Info.SizeY;
	Ar << Info.NumSlices;
	Ar << FormatAsInt;
	Ar << GammaSpaceAsInt;

	if (Ar.IsLoading())
	{
		Info.Format = static_cast<ERawImageFormat::Type>(FormatAsInt);
		Info.GammaSpace = static_cast<EGammaSpace>(GammaSpaceAsInt);
		Image.Init(Info);
	}

	Ar << Image.RawData;

	return true;
}