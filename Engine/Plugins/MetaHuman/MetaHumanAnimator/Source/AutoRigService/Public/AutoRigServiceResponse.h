// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DNACommon.h"
#include "Containers/BitArray.h"
#include "CoreMinimal.h"

/**
 * Helper struct used to parse bytes obtained from AR service.
 *
 * The first 4 bytes of the input is expected to be the package
 * version and the next 4 bytes represents package flags
 * (e.g. is the data compressed). Actual data then follows.
 * 
 * The data received from service can be compressed. In that
 * case, it will have 4 bytes preceding the compressed data 
 * that represents the size of the uncompressed data.
 *
 * The data structure is expected to look like this:
 * 
 * | Data            |  Size in bytes |      Type |
 * |-----------------+----------------+-----------|
 * | DNA size        |              4 |     int32 |
 * | DNA bytes       | varies (<2^32) |     bytes |
 * | Delta DNA size  |              4 |     int32 |
 * | Delta DNA bytes | varies (<2^32) |     bytes |
 * | Matrix 4x4      |             64 | float[16] |
 * | Pivot           |             12 |  float[3] |
 * | Scale           |              4 |     float |
 * 
 */
struct AUTORIGSERVICE_API FAutoRigServiceResponse
{
	/** Parses byte array as AR service response. */
	FAutoRigServiceResponse(const TArray<uint8>& InResponseData);

	/** Returns true if all bytes of the input data were properly read, otherwise false. */
	bool IsValid() const
	{
		return bIsValid;
	}

	bool IsVersionSupported() const
	{
		return Version == FAutoRigServiceResponse::CurrentVersion;
	}

	/** Expected AR service response version. */
	static const int32 CurrentVersion;

	/** Current version of the response. */
	int32 Version = 0;

	/** DNA that can be applied to skeletal mesh. */
	TSharedPtr<class IDNAReader> Dna;

	/** DNA containing geometry diff and joint behavior. */
	TSharedPtr<class IDNAReader> DeltaDna;

	/** Affine transformation matrix obtained through DNA estimation. */
	FMatrix44f TransformationMatrix;

	/** Pivot point obtained through DNA estimation. */
	FVector Pivot = FVector::ZeroVector;

	/** Scale obtained through DNA estimation. */
	float Scale = 1.0f;

private:
	/** True if the data was properly read, false otherwise. */
	bool bIsValid = false;

	/** Additional information about the data. */
	int32 PackageFlags = 0;

	/**
	 * Package flag bitmasks.
	 */
	enum EPackageFlags
	{
		/** Data is compressed */
		Compression = 0
	};

	FORCEINLINE bool IsPackageFlagSet(EPackageFlags InMask) const
	{
		return (PackageFlags & (1u << InMask)) != 0;
	}

	bool ReadVersion(TArrayView<const uint8> InBytes, int32& InOutOffset);
	bool ReadPackageFlags(TArrayView<const uint8> InBytes, int32& InOutOffset);
	bool UncompressData(TArrayView<const uint8> InCompressedData, TArray<uint8>& OutUncompressedData);
	bool ReadResponseData(TArrayView<const uint8> InBytes);
	bool ReadDna(TArrayView<const uint8> InBytes, int32& InOutOffset, TSharedPtr<class IDNAReader>& OutDna, EDNADataLayer InDataLayer) const;
	bool ReadMatrixPivotAndScale(TArrayView<const uint8> InBytes, int32& InOutOffset);
};