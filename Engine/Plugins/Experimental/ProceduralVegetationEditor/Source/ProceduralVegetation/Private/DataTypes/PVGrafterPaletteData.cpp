// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataTypes/PVGrafterPaletteData.h"

PCG_DEFINE_TYPE_INFO(FPVDataTypeInfoGrafterPalette, UPVGrafterPaletteData);

void UPVGrafterPaletteData::Initialize(TArray<TObjectPtr<UPVData>>&& InGrowthDataElements)
{
	GrowthDataElements = MoveTemp(InGrowthDataElements);
}

void UPVGrafterPaletteData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	
	if (bFullDataCrc)
	{
		int32 Num = GrowthDataElements.Num();
		Ar << Num;
		
		for (const auto& Element : GrowthDataElements)
		{
			bool bIsValid = (Element != nullptr);
			Ar << bIsValid;
			
			if (bIsValid)
			{
				Element->AddToCrc(Ar, true);
			}
		}
	}
	else
	{
		AddUIDToCrc(Ar);
	}
}

UPVData* UPVGrafterPaletteData::CloneWithCollection(FPCGContext* Context, FManagedArrayCollection&& InCollection) const
{
	UPVData* NewData = Super::CloneWithCollection(Context, MoveTemp(InCollection));
	CastChecked<UPVGrafterPaletteData>(NewData)->GrowthDataElements = GrowthDataElements;

	return NewData;
}
