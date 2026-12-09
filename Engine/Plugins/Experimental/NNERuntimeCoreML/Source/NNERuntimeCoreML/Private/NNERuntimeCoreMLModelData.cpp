// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NNERuntimeCoreMLModelData.h"

#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace UE::NNERuntimeCoreML::Private
{
	static bool SerializeModelDescription(FArchive& Ar, FModelDescription& Description)
	{
		Ar << Description.DefaultFunctionName;
		int32 NumFunctions = Description.Functions.Num();
		Ar << NumFunctions;
		// There should always be at least one function
		if (Ar.IsError() || NumFunctions < 1)
		{
			return false;
		}
		Description.Functions.SetNum(NumFunctions);
		for (FFunctionDescription& Function : Description.Functions)
		{
			Ar << Function.Name;
			Ar << Function.InputNames;
			Ar << Function.OutputNames;
		}
		return true;
	}

	bool FModelData::Load(TConstArrayView64<uint8> InData)
	{
		uint32 Magic;
		uint32 Version;

		FMemoryReaderView Reader(InData, /*bIsPersistent*/true);
		Reader << Magic;
		Reader << Version;
		if (Reader.IsError() || Magic != FormatMagic || Version < OldestCompatibleVersion || Version > LatestVersion)
		{
			return false;
		}
		if (!SerializeModelDescription(Reader, ModelDescription))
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
		uint32 Version = LatestVersion;

		FMemoryWriter64 Writer(OutData, /*bIsPersistent*/true);
		Writer << Magic;
		Writer << Version;
		if (!SerializeModelDescription(Writer, ModelDescription))
		{
			return false;
		}
		Writer << ModelType;
		Writer << FileId;
		Writer.Serialize((void*)FileDataView.GetData(), FileDataView.Num());
		
		return !Writer.IsError();
	}
}
