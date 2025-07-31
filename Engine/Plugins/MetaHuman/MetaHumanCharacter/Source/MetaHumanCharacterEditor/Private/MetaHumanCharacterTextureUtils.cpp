// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterTextureUtils.h"

#include "Engine/Texture2D.h"
#include "ImageCoreUtils.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterTextureUtils"

namespace UE::MetaHuman::CharacterTextureUtils
{

bool TryCombineHiddenFaceMaps(TNotNull<UTexture2D*> DestinationMap, TConstArrayView<TNotNull<UTexture2D*>> SourceMaps, FText& OutFailureReason)
{
	if (SourceMaps.Num() == 0)
	{
		OutFailureReason = LOCTEXT("NoSourceMaps", "No source maps provided");
		return false;
	}

	int64 MaxWidth = 0;
	int64 MaxHeight = 0;
	for (TNotNull<const UTexture2D*> SourceMap : SourceMaps)
	{
		if (!SourceMap->Source.IsValid())
		{
			OutFailureReason = FText::Format(LOCTEXT("NoSourceData", "Source map {0} has no source data and can't be used"), FText::FromString(SourceMap->GetPathName()));
			return false;
		}

		MaxWidth = FMath::Max(MaxWidth, SourceMap->Source.GetSizeX());
		MaxHeight = FMath::Max(MaxHeight, SourceMap->Source.GetSizeY());

		if (SourceMap->Source.GetSizeX() <= 0 || SourceMap->Source.GetSizeY() <= 0)
		{
			OutFailureReason = FText::Format(LOCTEXT("InvalidDimensions", "Source map {0} has invalid dimensions"), FText::FromString(SourceMap->GetPathName()));
			return false;
		}
	}

	DestinationMap->PreEditChange(nullptr);
	ON_SCOPE_EXIT
	{
		DestinationMap->PostEditChange();
	};

	// The checks above guarantee this
	check(MaxWidth > 0 && MaxHeight > 0);

	// Initialize a simple grayscale texture with 1 mip 
	DestinationMap->Source.Init(		
		MaxWidth,
		MaxHeight,
		1,
		1,
		TSF_G8);

	// G8 should have 1 byte per pixel
	check(DestinationMap->Source.GetBytesPerPixel() == 1);

	FTextureSource::FMipLock WriteLock(FTextureSource::ELockState::ReadWrite, &DestinationMap->Source, 0);
	uint8* DestinationPixels = static_cast<uint8*>(WriteLock.GetMutableData());

	// Stores information about the source map needed in the loop below, and handles locking it for reading.
	struct FSourceHiddenFaceMapData
	{
		FSourceHiddenFaceMapData(TNotNull<UTexture2D*> SourceMap)
			: ResX(SourceMap->Source.GetSizeX())
			, ResY(SourceMap->Source.GetSizeY())
			, ResXAsDouble(static_cast<double>(ResX))
			, ResYAsDouble(static_cast<double>(ResY))
			, ReadLock(FTextureSource::ELockState::ReadOnly, &SourceMap->Source, 0)
		{
			bValid = true;

			const FTextureSource& InitialSource = SourceMap->Source;
			FormatDataSize = InitialSource.GetBytesPerPixel();
			check(FormatDataSize > 0);
								
			ETextureSourceFormat SourceFormat = InitialSource.GetFormat();
			if (SourceFormat <= TSF_Invalid || SourceFormat >= TSF_MAX)
			{
				InvalidReason = FText::Format(LOCTEXT("InvalidFormat", "Source map {0} has an invalid format"), FText::FromString(SourceMap->GetPathName()));
				bValid = false;
				return;
			}

			RawFormat = FImageCoreUtils::ConvertToRawImageFormat(SourceFormat);
			bSRGB = SourceMap->SRGB;
		}

		bool IsPixelZero(int64 PosX, int64 PosY) const
		{
			check(PosX >= 0 && PosX < ResX);
			check(PosY >= 0 && PosY < ResY);

			const int64 RefPos = PosX + (PosY * ResX);
			const void* PixelPtr = (uint8*)ReadLock.GetRawData() + RefPos * FormatDataSize;
								
			const FLinearColor Color = ERawImageFormat::GetOnePixelLinear(PixelPtr, RawFormat, bSRGB);

			return
				FMath::IsNearlyZero(Color.R, HiddenFaceMapPixelValueThreshold) &&
				FMath::IsNearlyZero(Color.G, HiddenFaceMapPixelValueThreshold) &&
				FMath::IsNearlyZero(Color.B, HiddenFaceMapPixelValueThreshold);
		}

		const int64 ResX;
		const int64 ResY;
		// Store as a double as well, to avoid converting from int64 in inner loop
		const double ResXAsDouble;
		const double ResYAsDouble;

		bool bValid = false;
		FText InvalidReason;

	private:
		FTextureSource::FMipLock ReadLock;

		int32 FormatDataSize = 0;
		ERawImageFormat::Type RawFormat = ERawImageFormat::Invalid;
		bool bSRGB = false;
	};

	TArray<FSourceHiddenFaceMapData> SourceMapData;

	for (TNotNull<UTexture2D*> SourceMap : SourceMaps)
	{
		FSourceHiddenFaceMapData& NewData = SourceMapData.Emplace_GetRef(SourceMap);
		if (!NewData.bValid)
		{
			OutFailureReason = NewData.InvalidReason;
			return false;
		}
	}

	// For every pixel in the destination map, read from the source maps to determine the result
	const double DestResX = (double)MaxWidth;
	const double DestResY = (double)MaxHeight;
	for (int64 DestPosY = 0; DestPosY < MaxHeight; DestPosY++)
	{
		const double V = ((double)DestPosY + 0.5) / DestResY;

		for (int64 DestPosX = 0; DestPosX < MaxWidth; DestPosX++)
		{
			bool bShouldStripPixel = false;
			for (const FSourceHiddenFaceMapData& SourceMap : SourceMapData)
			{
				const double U = ((double)DestPosX + 0.5) / DestResX;

				const int64 SourcePosX = FMath::FloorToInt64(U * SourceMap.ResXAsDouble);
				const int64 SourcePosY = FMath::FloorToInt64(V * SourceMap.ResYAsDouble);
				check(SourcePosX >= 0 && SourcePosX < SourceMap.ResX);
				check(SourcePosY >= 0 && SourcePosY < SourceMap.ResY);

				// If any of the source maps wants to hide this pixel, it will be hidden
				if (SourceMap.IsPixelZero(SourcePosX, SourcePosY))
				{
					bShouldStripPixel = true;
					break;
				}
			}

			// No need to multiply by format data size here, as it's guaranteed to be 1
			const int64 DestArrayPos = DestPosX + (DestPosY * DestResX);
			DestinationPixels[DestArrayPos] = bShouldStripPixel ? 0 : MAX_uint8;
		}
	}

	return true;
}

} // namespace UE::MetaHuman::CharacterTextureUtils

#undef LOCTEXT_NAMESPACE
