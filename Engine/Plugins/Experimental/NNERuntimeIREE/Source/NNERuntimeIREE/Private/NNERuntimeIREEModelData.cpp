// Copyright Epic Games, Inc. All Rights Reserved.

#include "NNERuntimeIREEModelData.h"

#include "Containers/Array.h"
#include "NNE.h"

namespace UE::NNERuntimeIREE
{
	namespace CPU::Private
	{
		void FModelData::Serialize(FArchive& Ar)
		{
			Ar << GUID;
			Ar << Version;
			Ar << FileId;
			ModuleMetaData.Serialize(Ar);
			FNNERuntimeIREECompilerResultCPU::StaticStruct()->SerializeBin(Ar, &CompilerResult);
		}

		bool FModelData::IsSameGuidAndVersion(TConstArrayView64<uint8> Data, FGuid Guid, int32 Version)
		{
			int32 GuidSize = sizeof(FModelData::GUID);
			int32 VersionSize = sizeof(FModelData::Version);
			if (Data.Num() <= GuidSize + VersionSize)
			{
				return false;
			}

			bool bResult = FGenericPlatformMemory::Memcmp(&(Data[0]), &Guid, GuidSize) == 0;
			bResult &= FGenericPlatformMemory::Memcmp(&(Data[GuidSize]), &Version, VersionSize) == 0;

			return bResult;
		}
	} // CPU::Private

	namespace RDG::Private
	{
		void FModelData::Serialize(FArchive& Ar)
		{
			FNNERuntimeIREEModelDataHeaderRDG::StaticStruct()->SerializeBin(Ar, &Header);
			ModuleMetaData.Serialize(Ar);
			FIREECompilerRDGResult::StaticStruct()->SerializeBin(Ar, &CompilerResult);
		}

		FNNERuntimeIREEModelDataHeaderRDG FModelData::ReadHeader(FArchive& Ar)
		{
			FNNERuntimeIREEModelDataHeaderRDG Header{};
			FNNERuntimeIREEModelDataHeaderRDG::StaticStruct()->SerializeBin(Ar, &Header);
			return Header;
		}

		bool FModelData::IsSameGuidAndVersion(FArchive& Ar, FGuid Guid, int32 Version)
		{
			FNNERuntimeIREEModelDataHeaderRDG Header = ReadHeader(Ar);
			return Guid == Header.GUID && Version == Header.Version && !Ar.IsError();
		}
	} // RDG::Private
} //UE::NNERuntimeIREE
