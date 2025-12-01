// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PVImportStaticMeshParams.h"

struct FManagedArrayCollection;
struct FPVImportStaticMeshParams;
class UStaticMesh;

#if WITH_EDITOR
namespace PV
{
	class PROCEDURALVEGETATION_API IPVEditorInterface
	{
	public:
		virtual ~IPVEditorInterface() = default;

		virtual bool ImportGrowthDataFromStaticMesh(const FPVImportStaticMeshParams& InParams, FManagedArrayCollection& OutCollection) = 0;
	};

	extern PROCEDURALVEGETATION_API IPVEditorInterface* GPVEditorInterface;
};
#endif