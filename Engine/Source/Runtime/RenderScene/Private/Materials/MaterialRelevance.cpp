// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialRelevance.h"

#include "PrimitiveViewRelevance.h"

/** Copies the material's relevance flags to a primitive's view relevance flags. */
void FMaterialRelevance::SetPrimitiveViewRelevance(FPrimitiveViewRelevance& OutViewRelevance) const
{
	OutViewRelevance.Raw = Raw;
}
