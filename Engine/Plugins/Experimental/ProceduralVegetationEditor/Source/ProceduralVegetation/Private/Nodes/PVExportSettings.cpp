// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Nodes/PVExportSettings.h"

#include "PCGContext.h"
#include "PVCommon.h"

#include "DataTypes/PVLODData.h"
#include "DataTypes/PVMeshData.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"

#include "Helpers/PCGHelpers.h"
#include "Helpers/PVAnalyticsHelper.h"

#include "Helpers/PVUtilities.h"
#include "Misc/PackageName.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "Utils/PCGLogErrors.h"


#define LOCTEXT_NAMESPACE "PVExportSettings"

namespace
{
	bool ValidateFoliageMeshesAreBaked(const FManagedArrayCollection& InCollection, FPCGContext* InContext)
	{
		const TArray<FString> TransientEntries = PV::Utilities::GetTransientFoliageNames(InCollection);

		if (TransientEntries.IsEmpty())
		{
			return true;
		}

		PCGLog::LogErrorOnGraph(
			FText::Format(
				LOCTEXT("TransientFoliageMesh", "Foliage with a transient mesh cannot be exported: {0}. Bake the mesh on the Foliage Generator first."),
				FText::FromString(FString::Join(TransientEntries, TEXT(", ")))),
			InContext);

		return false;
	}
}

#if WITH_EDITOR
FLinearColor UPVExportSettings::GetNodeTitleColor() const
{
	return PV::NodeColors::Subgraph;
}

FText UPVExportSettings::GetCategoryOverride() const
{
	return PV::Categories::InputOutput;
}


FText UPVExportSettings::GetDefaultNodeTitle() const
{
	return ExportSettings.MeshName.IsNone() 
		? LOCTEXT("NodeTitle", "Export") 
		: FText::FromName(ExportSettings.MeshName);
}

FText UPVExportSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Export the built mesh as a Static Mesh or Skeletal Mesh asset on disk."
		"\n\n"
		"Writes the final mesh to a content folder. Supports Static Mesh (with optional Nanite foliage support) or Skeletal Mesh (with optional bones + wind animation). If foliage meshes don't already have skeletal data and Skeletal Mesh export is selected, the node builds bone data for them."
	);
}
#endif

UPVExportSettings::UPVExportSettings()
{
	if (PCGHelpers::IsNewObjectAndNotDefault(this))
	{
		static FString DefaultMeshName = "Export";
		static FString DefaultAssetPath = "/Game/ProceduralVegetation/";
		static FString DefaultWindSettingsPath = "/ProceduralVegetationEditor/SampleAssets/WindSettings/DefaultTreeWindSettings.DefaultTreeWindSettings";
		ExportSettings.Initialize(DefaultAssetPath, DefaultMeshName, DefaultWindSettingsPath);
	}
}

FPCGDataTypeIdentifier UPVExportSettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoMesh::AsId() };
}

TArray<FPCGPinProperties> UPVExportSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;

	FPCGPinProperties& Pin = Properties.Emplace_GetRef(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Any);
	Pin.SetRequiredPin();
	Pin.SetAllowMultipleConnections(false);
	Pin.bInvisiblePin = true;

	return Properties;
}

FPCGElementPtr UPVExportSettings::CreateElement() const
{
	return MakeShared<FPVExportElement>();
}

#if	WITH_EDITOR
void UPVExportSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.Property
		&& PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(FPVExportParams, WindSettings))
	{
		if (ExportSettings.WindSettings)
		{
			PV::Analytics::SendWindSettingsChangeEvent(ExportSettings.WindSettings->GetPathName());
		}
	}
}

EPCGChangeType UPVExportSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	const FName PropertyName = PropertyChangedEvent.GetPropertyName();
	const FName MemberPropertyName = PropertyChangedEvent.GetMemberPropertyName();

	if (MemberPropertyName == GET_MEMBER_NAME_CHECKED(UPVExportSettings, ExportSettings))
	{
		if (PropertyName == GET_MEMBER_NAME_CHECKED(FDirectoryPath, Path)
			||PropertyName == GET_MEMBER_NAME_CHECKED(FPVExportParams, MeshName))
		{
			return EPCGChangeType::Cosmetic;
		}
	}

	return Super::GetChangeTypeForProperty(PropertyChangedEvent);
}

#endif

namespace PVExport
{
	static bool ValidateIncomingChain(const UPVMeshData& InMeshData, const FPVExportParams& InExportParams, const FPCGContext* InContext)
	{
		const int32 NumLODs = InMeshData.NumLODs();
		if (NumLODs == 0)
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("NoLODs",
				"The incoming mesh carries no LODs, so there is nothing to export. Put a Mesh Builder node upstream."), InContext);
			return false;
		}

		bool bIsExportable = true;
		for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
		{
			const FPVLODData& LOD = InMeshData.GetLOD(LODIndex);
			if (!LOD.IsValid())
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("LODNotExportable",
					"LOD {0} carries no mesh or no skeleton. Export writes the whole chain or nothing."), LODIndex), InContext);
				bIsExportable = false;
			}
		}

		if (!bIsExportable || NumLODs == 1)
		{
			return bIsExportable;
		}

		if (InExportParams.bEnableNanite)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NaniteWithLODChain",
				"Nanite is enabled on a chain of {0} LODs, so only the source LOD will be written and the other {1} will be "
				"dropped. Nanite generates its own detail levels from the source LOD. To keep the authored chain as a "
				"non-Nanite fallback, split it into a Nanite tier and a fallback tier with a LOD Tier Splitter node."),
				NumLODs, NumLODs - 1), InContext);
		}

		return true;
	}
}

bool FPVExportElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVExportElement::ExecuteInternal);

	const UPVExportSettings* Settings = InContext->GetInputSettings<UPVExportSettings>();
	check(Settings);

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if (const UPVMeshData* InputData = Cast<UPVMeshData>(Input.Data))
		{
			FString Error;
			if (!Settings->ExportSettings.Validate(Error))
			{
				PCGLog::LogErrorOnGraph(FText::FromString(Error), InContext);
				return true;
			}

			if (!PVExport::ValidateIncomingChain(*InputData, Settings->ExportSettings, InContext))
			{
				return true;
			}
			
			if (!ValidateFoliageMeshesAreBaked(InputData->GetCollection(), InContext))
			{
				return true;
			}

			InContext->OutputData = InContext->InputData;
		}
		else
		{
			PCGLog::InputOutput::LogInvalidInputDataError(InContext);
			return true;
		}
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
