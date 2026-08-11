// Copyright Epic Games, Inc. All Rights Reserved.

#include "NNERuntimeCoreMLModelData.h"

#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace UE::NNERuntimeCoreML::Private
{
	bool FModelData::Load(TConstArrayView64<uint8> InData)
	{
		uint32 Magic;
		uint32 Version;

		FMemoryReaderView Reader(InData, /*bIsPersistent*/true);
		Reader << Magic;
		Reader << Version;
		if (Reader.IsError() || Magic != FormatMagic || Version != FormatVersion)
		{
			return false;
		}

		Reader << ModelType;
		Reader << FileId;

		const int64 Offset = Reader.Tell();
		if (Reader.IsError() || Offset > InData.Num())
		{
			return false;
		}

		FileDataView = InData.Slice(Offset, InData.Num() - Offset);
		
		return true;
	}

	bool FModelData::Store(TArray64<uint8>& OutData)
	{
		uint32 Magic = FormatMagic;
		uint32 Version = FormatVersion;

		FMemoryWriter64 Writer(OutData, /*bIsPersistent*/true);
		Writer << Magic;
		Writer << Version;
		Writer << ModelType;
		Writer << FileId;
		Writer.Serialize((void*)FileDataView.GetData(), FileDataView.Num());
		
		return !Writer.IsError();
	}
}