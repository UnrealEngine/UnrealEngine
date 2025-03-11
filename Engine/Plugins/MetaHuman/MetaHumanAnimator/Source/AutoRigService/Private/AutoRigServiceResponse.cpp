// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRigServiceResponse.h"

#include "DNAUtils.h"
#include "Misc/Compression.h"

const int32 FAutoRigServiceResponse::CurrentVersion = 0;

FAutoRigServiceResponse::FAutoRigServiceResponse(const TArray<uint8>& InResponseData)
{
	bIsValid = false;
	int32 Offset = 0;

	if (ReadVersion(InResponseData, Offset))
	{
		if (ReadPackageFlags(InResponseData, Offset))
		{
			if (!IsVersionSupported())
			{
				return;
			}

			// The actual response data
			TArrayView<const uint8> DataBytes{ InResponseData.GetData() + Offset, InResponseData.Num() - Offset };

			if (IsPackageFlagSet(EPackageFlags::Compression))
			{
				TArray<uint8> UncompressedData;

				if (UncompressData(DataBytes, UncompressedData))
				{
					bIsValid = ReadResponseData(UncompressedData);
				}
			}
			else
			{
				bIsValid = ReadResponseData(DataBytes);
			}
		}
	}
}

bool FAutoRigServiceResponse::ReadVersion(TArrayView<const uint8> InBytes, int32& InOutOffset)
{
	constexpr int32 VersionSize = 4;

	if (InBytes.IsValidIndex(InOutOffset + VersionSize - 1))
	{
		FMemory::Memcpy(&Version, InBytes.GetData() + InOutOffset, VersionSize);
		InOutOffset += VersionSize;

		return true;
	}

	return false;
}

bool FAutoRigServiceResponse::ReadPackageFlags(TArrayView<const uint8> InBytes, int32& InOutOffset)
{
	constexpr int32 PackageFlagsSize = 4;

	if (InBytes.IsValidIndex(InOutOffset + PackageFlagsSize - 1))
	{
		FMemory::Memcpy(&PackageFlags, InBytes.GetData() + InOutOffset, PackageFlagsSize);
		InOutOffset += PackageFlagsSize;

		return true;
	}

	return false;
}

bool FAutoRigServiceResponse::UncompressData(TArrayView<const uint8> InCompressedData, TArray<uint8>& OutUncompressedData)
{
	// 4 bytes of uncompressed data length
	constexpr int32 DataLenSize = 4;

	if (InCompressedData.IsValidIndex(DataLenSize - 1))
	{
		// Length of the uncompressed data
		int32 UncompressedSize;
		FMemory::Memcpy(&UncompressedSize, InCompressedData.GetData(), DataLenSize);

		if (UncompressedSize > 0)
		{
			OutUncompressedData.Empty(UncompressedSize);
			OutUncompressedData.AddUninitialized(UncompressedSize);

			return FCompression::UncompressMemory(
				NAME_Zlib,
				OutUncompressedData.GetData(),
				UncompressedSize,
				InCompressedData.GetData() + DataLenSize,
				InCompressedData.Num() - DataLenSize);
		}
	}

	return false;
}

bool FAutoRigServiceResponse::ReadResponseData(TArrayView<const uint8> InBytes)
{
	int32 Offset = 0;

	if (ReadDna(InBytes, Offset, Dna, EDNADataLayer::All))
	{
		if (ReadDna(InBytes, Offset, DeltaDna, EDNADataLayer::All))
		{
			if (ReadMatrixPivotAndScale(InBytes, Offset))
			{
				return Offset == InBytes.Num();
			}
		}
	}

	return false;
}

bool FAutoRigServiceResponse::ReadDna(TArrayView<const uint8> InBytes, int32& InOutOffset, TSharedPtr<IDNAReader>& OutDna, EDNADataLayer InDataLayer) const
{
	// 4 bytes of dna length
	constexpr int32 DnaLenSize = 4;

	if (!InBytes.IsValidIndex(InOutOffset + DnaLenSize - 1))
	{
		return false;
	}

	// Indicates how many bytes of DNA are expected
	int32 DnaLen;
	FMemory::Memcpy(&DnaLen, InBytes.GetData() + InOutOffset, DnaLenSize);
	InOutOffset += DnaLenSize;

	// Check if DNA is expected
	if (DnaLen == 0)
	{
		OutDna = nullptr;

		return true;
	}

	// Check if DNA length is valid
	if (DnaLen < 0 || !InBytes.IsValidIndex(InOutOffset + DnaLen - 1))
	{
		return false;
	}

	// Load DNA from bytes
	TArray<uint8> DnaBytes;
	DnaBytes.AddUninitialized(DnaLen);
	FMemory::Memcpy(DnaBytes.GetData(), InBytes.GetData() + InOutOffset, DnaLen);
	InOutOffset += DnaLen;
	OutDna = ReadDNAFromBuffer(&DnaBytes, InDataLayer);

	return OutDna != nullptr;
}

bool FAutoRigServiceResponse::ReadMatrixPivotAndScale(TArrayView<const uint8> InBytes, int32& InOutOffset)
{
	// 20 float values for matrix, pivot and scale
	constexpr int32 ElemNum = 16 + 3 + 1;

	// 80 bytes of data
	constexpr int32 DataSizeSize = ElemNum * 4;

	if (!InBytes.IsValidIndex(InOutOffset + DataSizeSize - 1))
	{
		return false;
	}

	TArrayView<const float> FloatData(reinterpret_cast<const float*>(InBytes.GetData() + InOutOffset), ElemNum);
	InOutOffset += DataSizeSize;

	FMemory::Memcpy(TransformationMatrix.M, FloatData.GetData(), sizeof(FMatrix44f));
	Pivot = FVector(FloatData[16], FloatData[17], FloatData[18]);
	Scale = FloatData[19];

	return true;
}
