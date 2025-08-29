// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "GeometryCollection/Facades/CollectionRenderingFacade.h"
#include "MegaPlantFoliageFacade.h"

namespace MegaPlants::Facades
{
	/**
	 * FMegaPlantRenderingFacade is used to build a collection that contains the render data required to render Mega Plants
	 * Add functions to access and modify render data for mega plants
	 */
	class MEGAPLANTS_API FMegaPlantRenderingFacade : public GeometryCollection::Facades::FRenderingFacade
	{
	public:
		FMegaPlantRenderingFacade(FManagedArrayCollection& InSelf);
		FMegaPlantRenderingFacade(const FManagedArrayCollection& InSelf);

		void DefineSchema();

		const FFoliageFacade& GetFoliageFacade() const;

		void CopyFrom(const FManagedArrayCollection& Other);

	protected:
		const FManagedArrayCollection& ConstMegaPlantCollection;
		FManagedArrayCollection* MegaPlantCollection = nullptr;

		FFoliageFacade FoliageFacade;
	};
}
