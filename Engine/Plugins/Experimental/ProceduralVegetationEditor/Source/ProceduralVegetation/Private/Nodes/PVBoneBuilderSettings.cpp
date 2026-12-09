// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PVBoneBuilderSettings.h"

#include "ProceduralVegetationModule.h"
#include "PVCommon.h"

#include "Data/PCGBasePointData.h"

#include "DataTypes/PVData.h"
#include "DataTypes/PVMeshData.h"

#include "Facades/PVAttributesNames.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Helpers/PCGSettingsHelpers.h"

#include "Implementations/PVBoneBuilder.h"

#define LOCTEXT_NAMESPACE "PVBoneBuilderSettings"

void UPVBoneBuilderSettings::PostLoad()
{
	Super::PostLoad();

	if (Strength_DEPRECATED != 0.0f && BoneParams.ReductionStrength == 0.0f)
	{
		BoneParams.ReductionStrength = Strength_DEPRECATED;
		Strength_DEPRECATED = 0.0f;
	}
}

#if WITH_EDITOR
FLinearColor UPVBoneBuilderSettings::GetNodeTitleColor() const
{
	return PV::NodeColors::BoneBuilder;
}

FText UPVBoneBuilderSettings::GetCategoryOverride() const
{
	return PV::Categories::Mesh;
}


FText UPVBoneBuilderSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Bone Builder");
}

FText UPVBoneBuilderSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Build the bone hierarchy for the incoming mesh and skin every level of detail against it."
		"\n\n"
		"Turn on Overwrite Existing Bones to replace the bones the input arrives with, so each tier can carry its own "
		"hierarchy. Reduction is one of the parameters: fewer bones = faster runtime cost but less accurate sway."
	);
}
#endif

FPCGDataTypeIdentifier UPVBoneBuilderSettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoMesh::AsId() };
}

FPCGDataTypeIdentifier UPVBoneBuilderSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoMesh::AsId() };
}

FPCGElementPtr UPVBoneBuilderSettings::CreateElement() const
{
	return MakeShared<FPVBoneBuilderElement>();
}

bool FPVBoneBuilderElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVBoneBuilderElement::ExecuteInternal);

	check(InContext);

	const UPVBoneBuilderSettings* InputSettings = InContext->GetInputSettings<UPVBoneBuilderSettings>();
	check(InputSettings);

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if (const UPVMeshData* InputData = Cast<UPVMeshData>(Input.Data))
		{
			UPVMeshData* OutMeshData = CastChecked<UPVMeshData>(InputData->DuplicateData(InContext));

			const int32 NumIncomingBones = InputData->GetCollection().NumElements(PV::GroupNames::BonesGroup);
			if (NumIncomingBones > 0 && !InputSettings->bOverwriteExistingBones)
			{
				UE_LOGF(LogProceduralVegetation, Verbose,
					"Kept the incoming bone hierarchy of %i bones rather than rebuilding it.", NumIncomingBones);

				InContext->OutputData.TaggedData.Emplace(OutMeshData);
				continue;
			}

			if (!FPVBoneBuilder::CreateBones(OutMeshData->GetCollection(), InputSettings->BoneParams))
			{
				PCGLog::LogErrorOnGraph(LOCTEXT("CreateBonesFailed", "Can not build bones. The input carries no skeleton to build them from."), InContext);
				return true;
			}

			if (!FPVBoneBuilder::SkinLODs(OutMeshData->GetCollection(), OutMeshData->GetMutableLODs()))
			{
				PCGLog::LogErrorOnGraph(LOCTEXT("SkinLODsFailed", "Can not skin the LODs against the new bone hierarchy."), InContext);
				return true;
			}

			InContext->OutputData.TaggedData.Emplace(OutMeshData);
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
