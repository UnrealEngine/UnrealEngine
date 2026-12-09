// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RazerChromaAnimationAsset.h"

#include "Compression/OodleDataCompression.h"
#include "Compression/OodleDataCompressionUtil.h"
#include "Misc/DataValidation.h"
#include "Misc/Paths.h"
#include "RazerChromaDeviceLogging.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RazerChromaAnimationAsset)

#define LOCTEXT_NAMESPACE "RazerChromaAnimationAsset"

#if WITH_EDITOR
bool URazerChromaAnimationAsset::ImportFromFile(const FString& InFileName, const uint8*& Buffer, const uint8* BufferEnd)
{
	// Strip the file name to just get the file name and extension from it
	AnimationName = FPaths::GetCleanFilename(InFileName);

	RawData.Reset();
	
	// Copy the data of the binary Razer Chroma anim file to a byte buffer on our UAsset.
	// We can use this byte buffer to play some files instead of reading in the .chroma
	// animation file itself at runtime, which is much safer. 
	const uint64 Size = static_cast<uint64>(BufferEnd - Buffer);
	RawData.AddUninitialized(static_cast<int32>(Size));
	FMemory::Memcpy(RawData.GetData(), Buffer, Size);
	
	return true;
}

EDataValidationResult URazerChromaAnimationAsset::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Res = Super::IsDataValid(Context);

	if (AnimationName.IsEmpty())
	{
		Context.AddError(LOCTEXT("EmptyAnimationNameError", "A valid animation name is required!"));
		Res = CombineDataValidationResults(Res, EDataValidationResult::Invalid);
	}

	if (RawData.IsEmpty() && CompressedData.IsEmpty())
	{
		Context.AddError(LOCTEXT("EmptyByteBufferError", "There is no valid animation data!"));
		Res = CombineDataValidationResults(Res, EDataValidationResult::Invalid);
	}

	return Res;
}

void URazerChromaAnimationAsset::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(URazerChromaAnimationAsset, bCompressAnimData))
	{
		ApplyCompressionSetting();
	}
}

void URazerChromaAnimationAsset::ApplyCompressionSetting()
{
	if (bCompressAnimData && !RawData.IsEmpty())
	{
		// CompressTArray asserts rather than failing when its 8 byte header plus Oodle's worst-case buffer exceeds int32
		constexpr int64 CompressedArrayHeaderSize = sizeof(int32) * 2;
		if (FOodleDataCompression::CompressedBufferSizeNeeded(RawData.Num()) > MAX_int32 - CompressedArrayHeaderSize)
		{
			UE_LOGF(LogRazerChroma, Error, "[%s] The animation data of %ls is too large to compress", __func__, *GetPathName());
			return;
		}

		// Decompression only happens the first time each animation is opened, so favor ratio over encode speed
		FOodleDataCompression::ECompressor Compressor;
		FOodleDataCompression::ECompressionLevel CompressionLevel;
		FOodleDataCompression::GetCompressorAndLevelForCommonUsage(FOodleDataCompression::ECompressionCommonUsage::SlowestOfflineDistributionEncode, Compressor, CompressionLevel);

		if (FOodleCompressedArray::CompressTArray(CompressedData, RawData, Compressor, CompressionLevel))
		{
			// CompressTArray leaves the array sized for Oodle's worst case
			CompressedData.Shrink();

			// Empty rather than Reset so GetAnimByteBuffer returns null for compressed assets
			RawData.Empty();
		}
		else
		{
			UE_LOGF(LogRazerChroma, Error, "[%s] Failed to compress the animation data of %ls", __func__, *GetPathName());
			CompressedData.Empty();
		}
	}
	else if (!bCompressAnimData && !CompressedData.IsEmpty())
	{
		if (DecompressAnimData(RawData))
		{
			CompressedData.Empty();
		}
		else
		{
			UE_LOGF(LogRazerChroma, Error, "[%s] Failed to decompress the animation data of %ls", __func__, *GetPathName());
			RawData.Empty();
		}
	}
}
#endif	// WITH_EDITOR

const FString& URazerChromaAnimationAsset::GetAnimationName() const
{
	return AnimationName;
}

const uint8* URazerChromaAnimationAsset::GetAnimByteBuffer() const
{
	return RawData.GetData();
}

bool URazerChromaAnimationAsset::IsAnimDataCompressed() const
{
	return !CompressedData.IsEmpty();
}

bool URazerChromaAnimationAsset::DecompressAnimData(TArray<uint8>& OutAnimData) const
{
	// DecompressToTArray hands the header's decompressed size straight to SetNum, which fails hard on a negative size
	int32 CompressedSize = 0;
	int32 DecompressedSize = 0;
	if (!IsAnimDataCompressed()
		|| FOodleCompressedArray::PeekSizes(CompressedData, CompressedSize, DecompressedSize) == 0
		|| DecompressedSize <= 0
		|| !FOodleCompressedArray::DecompressToTArray(OutAnimData, CompressedData))
	{
		OutAnimData.Empty();
		return false;
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
