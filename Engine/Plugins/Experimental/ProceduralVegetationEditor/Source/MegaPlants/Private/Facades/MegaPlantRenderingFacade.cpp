// Copyright Epic Games, Inc. All Rights Reserved.

#include "Facades/MegaPlantRenderingFacade.h"

namespace MegaPlants::Facades
{
	FMegaPlantRenderingFacade::FMegaPlantRenderingFacade(FManagedArrayCollection& InSelf)
		: FRenderingFacade(InSelf)
		,ConstMegaPlantCollection(InSelf)
		,MegaPlantCollection(&InSelf)
		,FoliageFacade(InSelf)
	{}

	FMegaPlantRenderingFacade::FMegaPlantRenderingFacade(const FManagedArrayCollection& InSelf)
		: FRenderingFacade(InSelf)
		,ConstMegaPlantCollection(InSelf)
		,MegaPlantCollection(nullptr)
		,FoliageFacade(InSelf)
	{}

	void FMegaPlantRenderingFacade::DefineSchema()
	{
		FRenderingFacade::DefineSchema();
	}

	const FFoliageFacade& FMegaPlantRenderingFacade::GetFoliageFacade() const
	{
		return FoliageFacade;
	}

	void FMegaPlantRenderingFacade::CopyFrom(const FManagedArrayCollection& Other)
	{
		Other.CopyTo(MegaPlantCollection);
	}
}

