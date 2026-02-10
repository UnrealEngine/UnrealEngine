// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPVEditorInterface.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#if WITH_EDITOR
namespace PV
{
	class FPVEditorInterfaceImpl : public IPVEditorInterface
	{
	public:
		bool ImportGrowthDataFromStaticMesh(const FPVImportStaticMeshParams& InParams, FManagedArrayCollection& OutCollection) override;
		bool ImportGrowthDataFromTexture2D(const FPVImportTexture2DParams& InParams, const UMaterialInterface* TextureVisualizationMaterial, FPVImportTexture2DOutput& Output) override;
		TSharedRef<FManagedArrayCollection> CreateMockTreeGrowthDataCollection(bool bSplitPoints) const override;
	};
};
#endif
