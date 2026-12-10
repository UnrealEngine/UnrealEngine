// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TechSoftIncludes.h"
#include "CADKernelEngineDefinitions.h"

#include "Engine/AssetUserData.h"

#include "ParametricSurfaceData.generated.h"

namespace UE::CADKernel
{
	class FModel;
}

namespace UE::Geometry
{
	class FDynamicMesh3;
}

class UStaticMesh;
struct FMeshDescription;

typedef void A3DRiRepresentationItem;
typedef void A3DAsmModelFile;

UCLASS(MinimalAPI, meta = (DisplayName = "CADKernel Parametric Surface Data"))
class UParametricSurfaceData : public UAssetUserData
{
	GENERATED_BODY()

public:

	virtual bool IsValid() { return CADKernelRawData.Num() > 0 || TechSoftRawData.Num() > 0; }

	void SetModelParameters(const FCADKernelModelParameters& InModelParameters) { ModelParameters = InModelParameters; }
	const FCADKernelModelParameters& GetModelParameters() const { return ModelParameters; }
	FCADKernelModelParameters& GetModelParameters() { return ModelParameters; }

	void SetMeshParameters(const FCADKernelMeshParameters& InMeshParameters) { MeshParameters = InMeshParameters; }
	const FCADKernelMeshParameters& GetMeshParameters() const { return MeshParameters; }
	FCADKernelMeshParameters& GetMeshParameters() { return MeshParameters; }

	void SetLastTessellationSettings(const FCADKernelTessellationSettings& InTessellationSettings) { LastTessellationSettings = InTessellationSettings; }
	const FCADKernelTessellationSettings& GetLastTessellationSettings() const { return LastTessellationSettings; }
	
	CADKERNELEDITOR_API TSharedPtr<UE::CADKernel::FModel> GetModel();

	CADKERNELEDITOR_API virtual bool SetFromFile(const TCHAR* FilePath, bool bForTechSoft = false);

#if PLATFORM_DESKTOP
	CADKERNELEDITOR_API bool SetModel(TSharedPtr<UE::CADKernel::FModel>& Model, double UnitModelToCentimeter = 1.);

	CADKERNELEDITOR_API A3DRiRepresentationItem* GetRepresentation();
	CADKERNELEDITOR_API bool SetRepresentation(A3DRiRepresentationItem* Representation, int32 MaterialID, double UnitRepresentationToCentimeter = 1.);

	CADKERNELEDITOR_API bool Tessellate(UE::Geometry::FDynamicMesh3& MeshOut);
	CADKERNELEDITOR_API bool Tessellate(FMeshDescription& MeshOut);

	CADKERNELEDITOR_API bool Retessellate(const FCADKernelRetessellationSettings& Settings, UE::Geometry::FDynamicMesh3& MeshOut);
	CADKERNELEDITOR_API bool Retessellate(const FCADKernelRetessellationSettings& Settings, FMeshDescription& MeshOut);
#endif

	/*
	 ** The SetRawData is only for internal use to facilitate the transition
	 ** out of UDatasmithParametricSurfaceData into the new UParametricSurfaceData class
	 */
	virtual void SetRawData(const TArray<uint8>& InRawData, bool bForTechSoft = false)
	{
		TArray<uint8>& RawData = bForTechSoft ? TechSoftRawData : CADKernelRawData;
		RawData = InRawData;
	}

protected:
	CADKERNELEDITOR_API virtual void Serialize(FArchive& Ar) override;

protected:
	UPROPERTY()
	FCADKernelModelParameters ModelParameters;

	UPROPERTY()
	FCADKernelMeshParameters MeshParameters;

	UPROPERTY(EditAnywhere, Category = NURBS)
	FCADKernelTessellationSettings LastTessellationSettings;

	TArray<uint8> CADKernelRawData;
	TArray<uint8> TechSoftRawData;
};
