// Copyright Epic Games, Inc. All Rights Reserved.

#include "Data/PCGBasePointData.h"

UPCGBasePointData::UPCGBasePointData(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	check(Metadata);
	Metadata->SetupLayer(PCGMetadataLayerID::Elements, /*bIsDefault=*/true);
}