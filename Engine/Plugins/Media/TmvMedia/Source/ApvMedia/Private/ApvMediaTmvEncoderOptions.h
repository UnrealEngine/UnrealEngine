// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ApvMediaTmvEncoderFactory.h"
#include "Encoder/TmvMediaEncoderOptions.h"
#include "Misc/FrameRate.h"

#include "ApvMediaTmvEncoderOptions.generated.h"

/**
 * List of color/chroma image buffer formats used by OpenApv.
 */
UENUM()
enum class EApvMediaChromaFormat : uint8
{
	/** 1 component (monochrome) */
	YCbCr400 = 0,
	/** 3 components YUV 422 */
	YCbCr422 = 2,
	/** 3 components YUV 444 */
	YCbCr444 = 3,
	/** 4 components YUV 444 + alpha */
	YCbCrA4444 = 4,
	/** 3 components YUV 422 with UV in the same memory plane. */
	YCbCr422_P2 = 5	
};

/** Optimization level control presets */
UENUM()
enum class EApvMediaPreset : uint8
{
	Fastest = 0,
	Fast = 1,
	Medium = 2,
	Slow = 3,
	Placebo = 4
};

/**
 * Each profile specifies a subset of algorithmic features and limits that must be supported
 * by all decoders conforming to that profile. */
UENUM()
enum class EApvMediaProfile : uint8
{
	YCbCr400_10 UMETA(DisplayName = "400-10: YCbCr400 (monochrome) 10 bits"),
	YCbCr422_10 UMETA(DisplayName = "422-10: YCbCr422 10 bits (default)"),
	YCbCr422_12 UMETA(DisplayName = "422-12: YCbCr422 12 bits"),
	YCbCr444_10 UMETA(DisplayName = "444-10: YCbCr444 10 bits"),
	YCbCr444_12 UMETA(DisplayName = "444-12: YCbCr444 12 bits"),
	YCbCr4444_10 UMETA(DisplayName = "4444-10: YCbCrA4444 10 bits"),
	YCbCr4444_12 UMETA(DisplayName = "4444-12: YCbCrA4444 12 bits"),
};

/**
 * Supported bit depths.
 */
UENUM()
enum class EApvMediaBitDepth : uint8
{
	/** 10 bits per component */
	BitDepth_10 = 10,
	/** 12 bits per component */
	BitDepth_12 = 12,
};

/** 
 * Color transfer functions defined in OpenApv.
 * Reference: Rec H.273 https://www.itu.int/rec/T-REC-H.273 
 */
UENUM()
enum class EApvMediaColorTransfer : uint8
{
	Reserved0 = 0 UMETA(Hidden), 
	Bt709 = 1,
	Unspecified = 2,
	Reserved3 = 3 UMETA(Hidden),
	Bt470M = 4,
	Bt470BG = 5,
	Smpte170m = 6,
	Smpte240m = 7,
	Linear = 8,
	Log100 = 9,
	Log316 = 10,
	Iec61966_2_4 = 11,
	Bt1361e = 12,
	Iec61966_2_1 = 13,
	Bt2020_10 = 14,
	Bt2020_12 = 15,
	Smpte2084 = 16,
	Smpte428 = 17,
	Arib_std_b67 = 18,
};

/**
 * Color primaries defined in OpenApv.
 * Reference: Rec H.273 https://www.itu.int/rec/T-REC-H.273  
 */
UENUM()
enum class EApvMediaColorSpace : uint8
{
	Reserved0 = 0 UMETA(Hidden),
	Bt709 = 1,
	Unspecified = 2,
	Reserved3 = 3 UMETA(Hidden),
	Bt470m = 4,
	Bt470bg = 5,
	Smpte170m = 6,
	Smpte240m = 7,
	Film = 8,
	Bt2020 = 9,
	Smpte428 = 10,
	Smpte431 = 11,
	Smpte432 = 12,
};

/** 
 * YUV color matrices defined in OpenApv.
 * Reference: Rec H.273 https://www.itu.int/rec/T-REC-H.273 
 */
UENUM()
enum class EApvMediaColorMatrix : uint8
{
	Gbr = 0,
	Bt709 = 1,
	Unspecified = 2,
	Reserved3 = 3 UMETA(Hidden),
	Fcc = 4,
	Bt470bg = 5,
	Smpte170m = 6,
	Smpte240m = 7,
	Ycgco = 8,
	Bt2020nc = 9,
	Bt2020c = 10,
	Smpte2085 = 11,
	Chroma_derived_nc = 12,
	Chroma_derived_c = 13,
	Ictcp = 14,
};

/** 
 * YUV color matrix ranges defined in OpenApv.
 * Specifies the scaling and offset applied in association with the YUV matrix coefficients.
 * Reference: Rec H.273 https://www.itu.int/rec/T-REC-H.273 
 */
UENUM()
enum class EApvMediaColorMatrixRange : uint8
{
	/** Standard for television, broadcast and video content. Typically defines black at 16 and white at 235 (standard dependent). */
	Limited = 0,
	/** Standard for PC graphics and image processing. Defines black at 0 and white at 255. */
	Full = 1
};

namespace UE::ApvMedia
{
	/** Get the color/chroma format from the given apv profile. */
	inline EApvMediaChromaFormat GetChromaFormat(const EApvMediaProfile InProfile)
	{
		switch (InProfile)
		{
		case EApvMediaProfile::YCbCr400_10:
			return EApvMediaChromaFormat::YCbCr400;
		case EApvMediaProfile::YCbCr422_10:
			return EApvMediaChromaFormat::YCbCr422;
		case EApvMediaProfile::YCbCr422_12:
			return EApvMediaChromaFormat::YCbCr422;
		case EApvMediaProfile::YCbCr444_10:
			return EApvMediaChromaFormat::YCbCr444;
		case EApvMediaProfile::YCbCr444_12:
			return EApvMediaChromaFormat::YCbCr444;
		case EApvMediaProfile::YCbCr4444_10:
			return EApvMediaChromaFormat::YCbCrA4444;
		case EApvMediaProfile::YCbCr4444_12:
			return EApvMediaChromaFormat::YCbCrA4444;
		default:
			return EApvMediaChromaFormat::YCbCr422;
		}
	}

	/** Get the bit depth from the given apv profile. */
	inline int8 GetBitDepth(const EApvMediaProfile InProfile)
	{
		switch (InProfile)
		{
		case EApvMediaProfile::YCbCr400_10:
			return 10;
		case EApvMediaProfile::YCbCr422_10:
			return 10;
		case EApvMediaProfile::YCbCr422_12:
			return 12;
		case EApvMediaProfile::YCbCr444_10:
			return 10;
		case EApvMediaProfile::YCbCr444_12:
			return 12;
		case EApvMediaProfile::YCbCr4444_10:
			return 10;
		case EApvMediaProfile::YCbCr4444_12:
			return 12;
		default:
			return 10;
		}
	}

	/** Get the number of components from the given apv chroma format. */
	inline int32 GetNumComponents(const EApvMediaChromaFormat InFormat)
	{
		switch (InFormat)
		{
		case EApvMediaChromaFormat::YCbCr400:
			return 1;
		case EApvMediaChromaFormat::YCbCr422:
		case EApvMediaChromaFormat::YCbCr422_P2:
		case EApvMediaChromaFormat::YCbCr444:
			return 3;
		case EApvMediaChromaFormat::YCbCrA4444:
			return 4;
		default:
			return 3;
		}
	}

	/** Get the number of memory planes for the given color/chroma format. */
	inline int32 GetNumPlanes(const EApvMediaChromaFormat InFormat)
	{
		switch (InFormat)
		{
		case EApvMediaChromaFormat::YCbCr400:
			return 1;
		case EApvMediaChromaFormat::YCbCr422_P2:
			return 2; // 2 planes (Y and UV)
		case EApvMediaChromaFormat::YCbCr422:
		case EApvMediaChromaFormat::YCbCr444:
			return 3;
		case EApvMediaChromaFormat::YCbCrA4444:
			return 4;
		default:
			return 3;
		}
	}

	/** Get the number of components packed in the given plane for the given format. */
	inline int32 GetPlaneNumComponents(const int32 InPlaneIndex, const EApvMediaChromaFormat InFormat)
	{
		if (InFormat == EApvMediaChromaFormat::YCbCr422_P2)
		{
			return InPlaneIndex == 0 ? 1 : 2;
		}
		return 1;
	}

	/** Returns the width factor for the chroma samples of the given format. */
	inline int32 GetSubWidthC(const EApvMediaChromaFormat InFormat)
	{
		// Chroma 420 is not supported.
		if (InFormat == EApvMediaChromaFormat::YCbCr422_P2 || InFormat == EApvMediaChromaFormat::YCbCr422)
		{
			return 2;
		}
		return 1;
	}

	/** Returns the height factor for the chroma samples of the given format. */
	inline int32 GetSubHeightC(const EApvMediaChromaFormat InFormat)
	{
		// Only 420 has a sub sampling for chroma.
		// But, it doesn't seem supported by the encoder though.
		// todo: double check.
		return 1;
	}
}

/**
 * OpenApv Tmv Encoder options.
 */
USTRUCT(DisplayName = "OpenApv Tmv Encoder Options")
struct FApvMediaTmvEncoderOptions : public FTmvMediaEncoderOptions
{
	GENERATED_BODY()

	FApvMediaTmvEncoderOptions()
	{
		// Select commonly used color settings by default.
		bEnableColorManagement = true;
		DestinationColorSpace = ETextureColorSpace::TCS_sRGB;
		DestinationEncoding = ETmvMediaEncoderEncoding::sRGB;
		YuvMatrix = ETmvMediaEncoderColorMatrix::Rec709;
		YuvMatrixRange = ETmvMediaEncoderColorMatrixRange::Limited;
	}
	
	virtual ~FApvMediaTmvEncoderOptions() override = default;

	//~ Begin FTmvMediaEncoderOptions
	virtual FName GetEncoderName() const override { return FApvMediaTmvEncoderFactory::EncoderName;}
	virtual FString GetFileSequenceExtension() const override { return TEXT("apv1"); }
	virtual uint32 GetCodecFourCC() const override;
	//~ End FTmvMediaEncoderOptions

	/** Get currently configured color/chromat format. */
	EApvMediaChromaFormat GetChromaFormat() const
	{
		return  UE::ApvMedia::GetChromaFormat(Profile);
	}

	/** Get currently configured bit depth */
	int8 GetBitDepth() const
	{
		return  UE::ApvMedia::GetBitDepth(Profile);
	}
	
	/** Dimensions of a tile in pixels. */
	UPROPERTY(EditAnywhere, Category = "Settings", meta = (ClampMin = "0.0"))
	FIntPoint TileSize = FIntPoint(256, 256);
	
	/**
	 * Specify the color/chroma profile, includes bitdepth.
	 * Input video will be converted to the given profile.
	 */
	UPROPERTY(EditAnywhere, Category = "Settings")
	EApvMediaProfile Profile = EApvMediaProfile::YCbCr422_10;

	/**
	 * Coded data rate band Setting.
	 * If the bitrate is not specified otherwise, this determines the max coded data rate (higher band leads to higher bit rate).
	 */
	UPROPERTY(EditAnywhere, Category = "Settings", meta = (ClampMin = "0", ClampMax = "3", UIMin = "0", UIMax = "3"))
	int Band = 2;

	// todo: bitrate/quality specification: low, standard, high, ultra. (Family parameter)

	/**
	 * Specify the encoding optimization level. 
	 */
	UPROPERTY(EditAnywhere, Category = "Settings")
	EApvMediaPreset Preset = EApvMediaPreset::Medium;
	
	/**
	 * Number of worker thread to encode tiles (0 = automatically use the available number of cores).
	 */
	UPROPERTY(EditAnywhere, Category = "Advanced", meta = (ClampMin = "0.0"))
	int32 NumThreads = 0;
};
