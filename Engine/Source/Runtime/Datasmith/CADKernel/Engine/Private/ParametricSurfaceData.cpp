// Copyright Epic Games, Inc. All Rights Reserved.

#include "ParametricSurfaceData.h"

#include "CADKernelEnginePrivate.h"
#include "MeshUtilities.h"
#include "TechSoft/TechSoftUtilities.h"

#include "Core/Session.h"
#include "Topo/Model.h"

#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/EnterpriseObjectVersion.h"

#define LOCTEXT_NAMESPACE "ParametricSurfaceData"

const double FUnitConverter::CentimeterToMillimeter = 10.;
const double FUnitConverter::MillimeterToCentimeter = 0.1;
const double FUnitConverter::CentimeterToMeter = 0.01;
const double FUnitConverter::MeterToCentimeter = 100.;
const double FUnitConverter::MillimeterToMeter = 0.001;
const double FUnitConverter::MeterToMillimeter = 1000.;

bool UParametricSurfaceData::SetFromFile(const TCHAR* FilePath, bool bForTechSoft)
{
	if (FPaths::FileExists(FilePath))
	{
		TArray<uint8> ByteArray;

		if (FFileHelper::LoadFileToArray(ByteArray, FilePath))
		{
			TArray<uint8>& RawData = bForTechSoft ? TechSoftRawData : CADKernelRawData;
			RawData = MoveTemp(ByteArray);
			return true;
		}
	}

	return false;
}

void UParametricSurfaceData::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FEnterpriseObjectVersion::GUID);

	if (Ar.IsLoading() && Ar.CustomVer(FEnterpriseObjectVersion::GUID) < FEnterpriseObjectVersion::AddedParametricSurfaceData)
	{
		// #cad_import_todo : Put code to deserialize UDatasmithParametricSurfaceData
		 return;
	}

	Super::Serialize(Ar);

	Ar << CADKernelRawData;
	Ar << TechSoftRawData;
}

TSharedPtr<UE::CADKernel::FModel> UParametricSurfaceData::GetModel()
{
	using namespace UE::CADKernel;

	if (CADKernelRawData.IsEmpty())
	{
		return {};
	}

	TSharedRef<FSession> Session = MakeShared<FSession>(LastTessellationSettings.GetGeometricTolerance(true));
	Session->AddDatabase(CADKernelRawData);

	return Session->GetModelAsShared();
}

A3DRiRepresentationItem* UParametricSurfaceData::GetRepresentation()
{
	using namespace UE::CADKernel;

	if (TechSoftRawData.IsEmpty())
	{
		return {};
	}

	return TechSoftUtilities::GetRepresentation(TechSoftRawData);
}


bool UParametricSurfaceData::Tessellate(UE::Geometry::FDynamicMesh3& MeshOut)
{
	return UE::CADKernel::Private::Tessellate(*this, MeshOut);
}

bool UParametricSurfaceData::Tessellate(FMeshDescription& MeshOut)
{
	return UE::CADKernel::Private::Tessellate(*this, MeshOut);
}

bool UParametricSurfaceData::Retessellate(const FCADKernelRetessellationSettings& Settings, UE::Geometry::FDynamicMesh3& MeshOut)
{
	return UE::CADKernel::Private::Retessellate(*this, Settings, MeshOut);
}

bool UParametricSurfaceData::Retessellate(const FCADKernelRetessellationSettings& Settings, FMeshDescription& MeshOut)
{
	return UE::CADKernel::Private::Retessellate(*this, Settings, MeshOut);
}

#undef LOCTEXT_NAMESPACE // "ParametricSurfaceData"

