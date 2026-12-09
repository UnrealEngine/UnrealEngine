// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataTypes/PVGrowthData.h"
#include "PCGContext.h"
#include "Data/PCGPointData.h"
#include "Serialization/ArchiveCrc32.h"

PCG_DEFINE_TYPE_INFO(FPVDataTypeInfoGrowth, UPVGrowthData);

void UPVGrowthData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);

	if (bFullDataCrc)
	{
		// Fold the concrete class name so a Growth datum hashes distinctly from a bare UPVData.
		FString ClassName = StaticClass()->GetPathName();
		Ar << ClassName;
	}
	else
	{
		AddUIDToCrc(Ar);
	}
}