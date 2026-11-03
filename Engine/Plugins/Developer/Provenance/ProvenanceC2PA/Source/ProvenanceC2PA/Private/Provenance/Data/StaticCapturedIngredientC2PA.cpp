// Copyright Epic Games, Inc. All Rights Reserved.

#include "Provenance/Data/StaticCapturedIngredientC2PA.h"

namespace UE::ProvenanceC2PA
{
FStaticCapturedIngredientC2PA::FStaticCapturedIngredientC2PA(FSharedBuffer InExportData)
	: ExportData(MoveTemp(InExportData))
{
}

bool FStaticCapturedIngredientC2PA::IsStale() const
{
	return false;
}

TArray<uint8> FStaticCapturedIngredientC2PA::GetExportData() const
{
	return TArray<uint8>(static_cast<const uint8*>(ExportData.GetData()), ExportData.GetSize());
}
}
