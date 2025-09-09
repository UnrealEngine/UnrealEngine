// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Helpers/PVUtilities.h"

#if PV_SHOW_DEBUG_VISUALIZATION

#include "PVDebugVisualizationBase.h"
#include "GeometryCollection/ManagedArray.h"

struct FManagedArrayCollection;

class FMegaPlantPointDebugVisualization final : public FPVDebugVisualizationBase
{
public:
	FMegaPlantPointDebugVisualization(){};
protected:
	virtual TArray<FVector3f> GetPivotPositions(const FManagedArrayCollection& InCollection) override;
	virtual void GetPivot(const FManagedArrayCollection& InCollection, const int InIndex, FVector3f& OutPos, float& OutScale) override;
};

class FMegaPlantFoliageDebugVisualization final : public FPVDebugVisualizationBase
{
public:
	FMegaPlantFoliageDebugVisualization(){};
protected:
	virtual TArray<FVector3f> GetPivotPositions(const FManagedArrayCollection& InCollection) override;
	virtual void GetPivot(const FManagedArrayCollection& InCollection, const int InIndex, FVector3f& OutPos, float& OutScale) override;
};

class FMegaPlantBranchDebugVisualization final : public FPVDebugVisualizationBase
{
public:
	FMegaPlantBranchDebugVisualization(){};
protected:
	virtual TArray<FVector3f> GetPivotPositions(const FManagedArrayCollection& InCollection) override;
	virtual void GetPivot(const FManagedArrayCollection& InCollection, const int InIndex, FVector3f& OutPos, float& OutScale) override;
};

#endif