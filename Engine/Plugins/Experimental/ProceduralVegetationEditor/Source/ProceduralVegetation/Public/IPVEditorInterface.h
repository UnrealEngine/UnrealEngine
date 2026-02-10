// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PVImportStaticMeshParams.h"
#include "PVImportTexture2DParams.h"

struct FManagedArrayCollection;
struct FPVImportStaticMeshParams;
class UStaticMesh;
class UMaterialInterface;

#if WITH_EDITOR
namespace PV
{
	class PROCEDURALVEGETATION_API IPVEditorInterface
	{
	public:
		virtual ~IPVEditorInterface() = default;

		virtual bool ImportGrowthDataFromStaticMesh(const FPVImportStaticMeshParams& InParams, FManagedArrayCollection& OutCollection) = 0;
		virtual bool ImportGrowthDataFromTexture2D(const FPVImportTexture2DParams& InParams, const UMaterialInterface* TextureVisualizationMaterial, FPVImportTexture2DOutput& Output) = 0;
		virtual TSharedRef<FManagedArrayCollection> CreateMockTreeGrowthDataCollection(bool bSplitPoints) const = 0;
	};

	extern PROCEDURALVEGETATION_API IPVEditorInterface* GPVEditorInterface;
};
#endif