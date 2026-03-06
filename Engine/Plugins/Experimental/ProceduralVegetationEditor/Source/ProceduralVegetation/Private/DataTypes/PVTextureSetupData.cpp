// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataTypes/PVTextureSetupData.h"
#include "Serialization/ArchiveCrc32.h"

bool FPVTextureSetupInfo::IsOverflowing() const
{
	for (auto Generation : GenerationUVs)
	{
		if (Generation.GetOverflowValue() > 0)
		{
			return true;
		}
	}

	return false;
}

PCG_DEFINE_TYPE_INFO(FPVDataTypeInfoTextureSetup, UPVTextureSetupData);

void UPVTextureSetupData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
		
	if (bFullDataCrc)
	{
		FString ClassName = StaticClass()->GetPathName();
		Ar << ClassName;
		Ar << TextureSetupInfo;
	}
	else
	{
		AddUIDToCrc(Ar);
	}
}