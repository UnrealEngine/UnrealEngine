// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PVConvertImportedMeshToMeshDataSettings.h"

#include "PVCommon.h"
#include "Implementations/PVMeshImport.h"
#include "DataTypes/PVImportedMeshData.h"
#include "DataTypes/PVMeshData.h"

#include "PCGContext.h"
#include "PCGPin.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#define LOCTEXT_NAMESPACE "PVConvertImportedMeshToMeshDataSettings"

#if WITH_EDITOR
FLinearColor UPVConvertImportedMeshToMeshDataSettings::GetNodeTitleColor() const
{
	return PV::NodeColors::Mesh;
}

FText UPVConvertImportedMeshToMeshDataSettings::GetCategoryOverride() const
{
	return PV::Categories::Mesh;
}

FText UPVConvertImportedMeshToMeshDataSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Convert Import Mesh To PV Mesh Data");
}

FText UPVConvertImportedMeshToMeshDataSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Convert an Imported Mesh (from Mesh Import) into a PV Mesh Data usable by downstream Mesh consumers "
		"such as the Foliage Distributor and renderer."
		"\n\n"
		"Reads the imported mesh's retained geometry, copies it across, and embeds the skeleton-derived "
		"attributes those nodes read. The input must be an Imported Mesh that actually carries geometry; a "
		"bundle of LODs should be unpacked with Split Imported Mesh LODs first. Hormone-simulation values are "
		"zero on an imported plant, so drive foliage placement with the Foliage Distributor's Parametric mode."
	);
}
#endif

FPCGDataTypeIdentifier UPVConvertImportedMeshToMeshDataSettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoImportedMesh::AsId() };
}

FPCGDataTypeIdentifier UPVConvertImportedMeshToMeshDataSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoMesh::AsId() };
}

FPCGElementPtr UPVConvertImportedMeshToMeshDataSettings::CreateElement() const
{
	return MakeShared<FPVConvertImportedMeshToMeshDataElement>();
}

bool FPVConvertImportedMeshToMeshDataElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVConvertImportedMeshToMeshDataElement::ExecuteInternal);

	check(InContext);

	const TArray<FPCGTaggedData>& Inputs = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	for (const FPCGTaggedData& Input : Inputs)
	{
		// Reads the imported mesh's separate mesh entry (geometry + binding + bind pose + embedded skeleton),
		// so an input carrying only a skeleton and no geometry cannot be converted.
		const UPVImportedMeshData* ImportedMesh = Cast<UPVImportedMeshData>(Input.Data);
		if (!ImportedMesh || !ImportedMesh->HasMesh())
		{
			PCGLog::InputOutput::LogInvalidInputDataError(InContext);
			continue;
		}

		FManagedArrayCollection MeshCollection;
		PV::MeshImport::ConvertImportedMeshToMeshData(*ImportedMesh->GetMesh(), MeshCollection);

		UPVMeshData* OutMeshData = FPCGContext::NewObject_AnyThread<UPVMeshData>(InContext);
		OutMeshData->Initialize(MoveTemp(MeshCollection));

		FPCGTaggedData& Output = InContext->OutputData.TaggedData.Emplace_GetRef();
		Output.Data = OutMeshData;
		Output.Pin = PCGPinConstants::DefaultOutputLabel;
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
