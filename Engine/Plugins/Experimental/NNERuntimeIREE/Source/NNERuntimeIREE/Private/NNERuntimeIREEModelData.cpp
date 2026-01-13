// Copyright Epic Games, Inc. All Rights Reserved.

#include "NNERuntimeIREEModelData.h"

#include "Containers/Array.h"
#include "NNE.h"

void UNNERuntimeIREEModelDataCPU::Serialize(FArchive& Ar)
{
	Ar << GUID;
	Ar << Version;
	Ar << FileId;
	ModuleMetaData.Serialize(Ar);
	FNNERuntimeIREECompilerResultCPU::StaticStruct()->SerializeBin(Ar, &CompilerResult);
}

bool UNNERuntimeIREEModelDataCPU::IsSameGuidAndVersion(TConstArrayView64<uint8> Data, FGuid Guid, int32 Version)
{
	int32 GuidSize = sizeof(UNNERuntimeIREEModelDataCPU::GUID);
	int32 VersionSize = sizeof(UNNERuntimeIREEModelDataCPU::Version);
	if (Data.Num() <= GuidSize + VersionSize)
	{
		return false;
	}

	bool bResult = FGenericPlatformMemory::Memcmp(&(Data[0]), &Guid, GuidSize) == 0;
	bResult &= FGenericPlatformMemory::Memcmp(&(Data[GuidSize]), &Version, VersionSize) == 0;

	return bResult;
}

void UNNERuntimeIREEModelDataRDG::Serialize(FArchive& Ar)
{
	FNNERuntimeIREEModelDataHeaderRDG::StaticStruct()->SerializeBin(Ar, &Header);
	ModuleMetaData.Serialize(Ar);
	FIREECompilerRDGResult::StaticStruct()->SerializeBin(Ar, &CompilerResult);
}

FNNERuntimeIREEModelDataHeaderRDG UNNERuntimeIREEModelDataRDG::ReadHeader(FArchive& Ar)
{
	FNNERuntimeIREEModelDataHeaderRDG Header{};
	FNNERuntimeIREEModelDataHeaderRDG::StaticStruct()->SerializeBin(Ar, &Header);
	return Header;
}

bool UNNERuntimeIREEModelDataRDG::IsSameGuidAndVersion(FArchive& Ar, FGuid Guid, int32 Version)
{
	FNNERuntimeIREEModelDataHeaderRDG Header = ReadHeader(Ar);
	return Guid == Header.GUID && Version == Header.Version && !Ar.IsError();
}