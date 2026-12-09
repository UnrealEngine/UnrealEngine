// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PVMeshBuilderSettings.h"

#include "PCGNode.h"
#include "ProceduralVegetationModule.h"
#include "PVCommon.h"
#include "PVCustomVersion.h"

#include "Data/PCGBasePointData.h"

#include "DataTypes/PVData.h"
#include "DataTypes/PVGrowthData.h"
#include "DataTypes/PVImportedMeshData.h"
#include "DataTypes/PVImportedMeshLODData.h"
#include "DataTypes/PVLODData.h"
#include "DataTypes/PVMeshBuilderParams.h"
#include "DataTypes/PVMeshBuilderSettingsData.h"
#include "DataTypes/PVMeshData.h"
#include "DataTypes/PVPlantProfileData.h"
#include "DataTypes/PVTrunkTextureSetupData.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Helpers/PCGSettingsHelpers.h"
#include "Helpers/PVAnalyticsHelper.h"
#include "Helpers/PVUtilities.h"

#include "Implementations/PVBoneBuilder.h"
#include "Implementations/PVMeshBuilder.h"

#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

#define LOCTEXT_NAMESPACE "PVMeshBuilderSettings"

#if WITH_EDITOR
FLinearColor UPVMeshBuilderSettings::GetNodeTitleColor() const
{
	return PV::NodeColors::Mesh;
}

FText UPVMeshBuilderSettings::GetCategoryOverride() const
{
	return PV::Categories::Mesh;
}


FText UPVMeshBuilderSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Mesh Builder"); 
}

FText UPVMeshBuilderSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Build a 3D mesh from the plant skeleton with materials, displacement, and detail control."
		"\n\n"
		"Converts the grown skeleton into a renderable mesh. Configure mesh resolution, branch radius shaping, profile detail, displacement, skeleton noise, and material assignments."
	);
}

void UPVMeshBuilderSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.Property
		&& PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(FPVMeshBuilderDisplacementParams, Texture))
	{
		DisplacementWarnings.Empty();
		if (MesherSettings.Displacement.Texture)
		{
			FPVMeshBuilder::ExtractDisplacementData(MesherSettings.Displacement.Texture, MesherSettings.DisplacementValues, DisplacementWarnings);
		}
		else
		{
			MesherSettings.DisplacementValues.Empty();
		}

		Modify();
	}
}

void UPVMeshBuilderSettings::PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent)
{
	Super::PostEditChangeChainProperty(PropertyChangedEvent);

	FProperty* Property = PropertyChangedEvent.Property;
	FProperty* MemberProperty = nullptr;

	if (PropertyChangedEvent.PropertyChain.GetActiveMemberNode())
	{
		MemberProperty = PropertyChangedEvent.PropertyChain.GetActiveMemberNode()->GetValue();
	}

	if (MemberProperty && Property)
	{
		if (MemberProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UPVMeshBuilderSettings, MesherSettings))
		{
			FName Name = Property->GetFName();
			
			if(Name == "Material")
			{
				static const FProperty* MaterialSetupsProperty = FPVMaterialSettings::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FPVMaterialSettings, MaterialSetups));
				int Index = PropertyChangedEvent.GetArrayIndex(MaterialSetupsProperty);

				if (Index >= 0 && MesherSettings.MaterialDetails.MaterialSetups.Num() > Index)
				{
					if (UMaterialInterface* Mat = MesherSettings.MaterialDetails.MaterialSetups[Index].Material)
					{
						FString MatPath = Mat->GetPathName();
						PV::Analytics::SendMaterialChangeEvent(MatPath);	
					}
					
				}
			}
		}
	}
}

void UPVMeshBuilderSettings::PostLoad()
{
	Super::PostLoad();

	DisplacementWarnings.Empty();
	if (MesherSettings.Displacement.Texture)
	{
		FPVMeshBuilder::ExtractDisplacementData(MesherSettings.Displacement.Texture, MesherSettings.DisplacementValues, DisplacementWarnings);
	}
	else
	{
		MesherSettings.DisplacementValues.Empty();
	}

	if (UserDataVersion < FPVCustomVersion::MesherLODArray && LODSettings.LODs.IsEmpty())
	{
		LODSettings.SkeletonResolution = MesherSettings.MeshDetails_DEPRECATED.SkeletonResolution_DEPRECATED;
		LODSettings.LODs.Emplace_GetRef().MeshDetails = MesherSettings.MeshDetails_DEPRECATED;
	}
}

void UPVMeshBuilderSettings::ApplyDeprecationBeforeUpdatePins(UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InInputPins,
	TArray<TObjectPtr<UPCGPin>>& InOutputPins)
{
	Super::ApplyDeprecationBeforeUpdatePins(InOutNode, InInputPins, InOutputPins);

	if (UserDataVersion >= FPVCustomVersion::MesherLODArray)
	{
		return;
	}

	InOutNode->RenameInputPin(PV::Pins::MeshBuilderMeshDetailsInputLabel, PV::Pins::MeshBuilderLODsInputLabel, /*bInBroadcastUpdate=*/false);
}

bool UPVMeshBuilderSettings::CanEditChange(const FProperty* InProperty) const
{
	if (!InProperty || !Super::CanEditChange(InProperty))
	{
		return false;
	}

	if (InProperty->GetOwnerStruct() == FPVBoneBuilderParams::StaticStruct())
	{
		return bCreateBones;
	}

	const UPCGNode* Node = Cast<UPCGNode>(GetOuter());
	if (!Node)
	{
		return true;
	}

	auto Disconnected = [Node](const FName& PinLabel) -> bool
	{
		return !Node->IsInputPinConnected(PinLabel);
	};

	if (InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UPVMeshBuilderSettings, LODSettings)
		|| InProperty->GetOwnerStruct() == FPVMeshBuilderLODChainParams::StaticStruct())
	{
		return Disconnected(PV::Pins::MeshBuilderLODsInputLabel);
	}

	if (InProperty->GetOwnerStruct() == FPVMeshBuilderParams::StaticStruct())
	{
		const FName PropName = InProperty->GetFName();

		if (PropName == GET_MEMBER_NAME_CHECKED(FPVMeshBuilderParams, ProfileDetails))
		{
			return Disconnected(PV::Pins::MeshBuilderProfileDetailsInputLabel);
		}

		if (PropName == GET_MEMBER_NAME_CHECKED(FPVMeshBuilderParams, BranchRadius))
		{
			return Disconnected(PV::Pins::MeshBuilderBranchRadiusInputLabel);
		}

		if (PropName == GET_MEMBER_NAME_CHECKED(FPVMeshBuilderParams, Displacement))
		{
			return Disconnected(PV::Pins::MeshBuilderDisplacementInputLabel);
		}

		if (PropName == GET_MEMBER_NAME_CHECKED(FPVMeshBuilderParams, SkeletonShaping))
		{
			return Disconnected(PV::Pins::MeshBuilderSkeletonShapingInputLabel);
		}

		if (PropName == GET_MEMBER_NAME_CHECKED(FPVMeshBuilderParams, MaterialDetails))
		{
			return Disconnected(PV::Pins::MeshBuilderMaterialDetailsInputLabel);
		}
	}

	return true;
}
#endif

FPCGDataTypeIdentifier UPVMeshBuilderSettings::GetInputPinTypeIdentifier() const
{
	return PV::Types::SkeletonFamilyInput();
}

FPCGDataTypeIdentifier UPVMeshBuilderSettings::GetOutputPinTypeIdentifier() const
{
	// Output is always Mesh regardless of which skeleton-family input is wired, so no dynamic-pin mirroring here.
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoMesh::AsId() };
}

FPCGElementPtr UPVMeshBuilderSettings::CreateElement() const
{
	return MakeShared<FPVMeshBuilderElement>();
}

TArray<FPCGPinProperties> UPVMeshBuilderSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Properties = Super::InputPinProperties();

#if WITH_EDITORONLY_DATA
	// The skeleton input accepts the whole family (Growth / ImportedMesh / ImportedMeshLOD). When an imported-mesh
	// type is wired we deform its retained geometry; a bare skeleton (Growth) synthesizes tubes as usual.
	if (Properties.Num() > 0)
	{
		Properties[0].Tooltip = LOCTEXT("GrowthInputMeshTooltip",
			"Plant skeleton to build a mesh from. If an imported mesh (from Mesh Import) is wired, "
			"that geometry is deformed by the edited skeleton; otherwise tube geometry is synthesized.");
	}
#endif

	FPCGPinProperties& ProfilePin = Properties.Emplace_GetRef(PV::Pins::MeshBuilderProfileInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoPlantProfile::AsId()});
	ProfilePin.SetAllowMultipleConnections(false);
	ProfilePin.SetAdvancedPin();
	ProfilePin.bAllowMultipleData = false;

	FPCGPinProperties& PinTrunkTextureSetup = Properties.Emplace_GetRef(TEXT("Trunk Texture Setup"), FPCGDataTypeIdentifier{ FPVDataTypeInfoTrunkTextureSetup::AsId()});
	PinTrunkTextureSetup.SetAllowMultipleConnections(false);
	PinTrunkTextureSetup.SetOverrideOrUserParamPin();
	PinTrunkTextureSetup.bAllowMultipleData = false;

	FPCGPinProperties& SkeletonShapingSettingsPin = Properties.Emplace_GetRef(PV::Pins::MeshBuilderSkeletonShapingInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoMeshBuilderSkeletonShaping::AsId() });
	SkeletonShapingSettingsPin.SetAllowMultipleConnections(false);
	SkeletonShapingSettingsPin.SetAdvancedPin();
	SkeletonShapingSettingsPin.bAllowMultipleData = false;

	FPCGPinProperties& BranchRadiusSettingsPin = Properties.Emplace_GetRef(PV::Pins::MeshBuilderBranchRadiusInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoMeshBuilderBranchRadius::AsId() });
	BranchRadiusSettingsPin.SetAllowMultipleConnections(false);
	BranchRadiusSettingsPin.SetAdvancedPin();
	BranchRadiusSettingsPin.bAllowMultipleData = false;

	FPCGPinProperties& PlantProfileSettingsPin = Properties.Emplace_GetRef(PV::Pins::MeshBuilderProfileDetailsInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoMeshBuilderProfileDetail::AsId() });
	PlantProfileSettingsPin.SetAllowMultipleConnections(false);
	PlantProfileSettingsPin.SetAdvancedPin();
	PlantProfileSettingsPin.bAllowMultipleData = false;

	FPCGPinProperties& LODSettingsPin = Properties.Emplace_GetRef(PV::Pins::MeshBuilderLODsInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoMeshLOD::AsId() });
	LODSettingsPin.SetAllowMultipleConnections(false);
	LODSettingsPin.SetAdvancedPin();
	LODSettingsPin.bAllowMultipleData = false;

	FPCGPinProperties& MaterialSettingsPin = Properties.Emplace_GetRef(PV::Pins::MeshBuilderMaterialDetailsInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoMeshBuilderMaterialDetail::AsId() });
	MaterialSettingsPin.SetAllowMultipleConnections(false);
	MaterialSettingsPin.SetAdvancedPin();
	MaterialSettingsPin.bAllowMultipleData = false;

	FPCGPinProperties& DisplacementSettingsPin = Properties.Emplace_GetRef(PV::Pins::MeshBuilderDisplacementInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoMeshBuilderDisplacement::AsId() });
	DisplacementSettingsPin.SetAllowMultipleConnections(false);
	DisplacementSettingsPin.SetAdvancedPin();
	DisplacementSettingsPin.bAllowMultipleData = false;

	return Properties;
}

bool FPVMeshBuilderElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVMeshBuilderElement::Execute);

	check(InContext);

	const UPVMeshBuilderSettings* Settings = InContext->GetInputSettings<UPVMeshBuilderSettings>();
	check(Settings);

	FManagedArrayCollection PlantProfileCollection;

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PV::Pins::MeshBuilderProfileInputLabel))
	{
		if (const UPVPlantProfileData* Profile = Cast<UPVPlantProfileData>(Input.Data))
		{
			PlantProfileCollection = Profile->GetCollection();
		}
	}

	const TArray<FPCGTaggedData>& Inputs = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	const TArray<FPCGTaggedData>& InputTrunkTextureSetups = InContext->InputData.GetInputsByPin(TEXT("Trunk Texture Setup"));

	if (!Inputs.IsEmpty())
	{
		if (const UPVData* InputData = Cast<UPVData>(Inputs[0].Data))
		{
			const FManagedArrayCollection& SkeletonCollection = InputData->GetCollection();

			// Build a local copy of the mesh params so we can patch per-entry
			// bDeriveFromTrunkTextureSetup overrides without mutating the settings asset.
			FPVMeshBuilderParams ResolvedParams = Settings->MesherSettings;

			FPVMeshBuilderLODChainParams ResolvedLODSettings = Settings->LODSettings;

			for (const FPCGTaggedData& TD : InContext->InputData.GetInputsByPin(PV::Pins::MeshBuilderLODsInputLabel))
			{
				if (const UPVMeshLODData* Data = Cast<UPVMeshLODData>(TD.Data))
				{
					ResolvedLODSettings = Data->Params;
				}
			}

			if (ResolvedLODSettings.LODs.IsEmpty())
			{
				ResolvedLODSettings.LODs.AddDefaulted();
			}

			for (const FPCGTaggedData& TD : InContext->InputData.GetInputsByPin(PV::Pins::MeshBuilderProfileDetailsInputLabel))
			{
				if (const UPVMeshBuilderProfileDetailData* Data = Cast<UPVMeshBuilderProfileDetailData>(TD.Data))
				{
					ResolvedParams.ProfileDetails = Data->Params;
				}
			}

			for (const FPCGTaggedData& TD : InContext->InputData.GetInputsByPin(PV::Pins::MeshBuilderBranchRadiusInputLabel))
			{
				if (const UPVMeshBuilderBranchRadiusData* Data = Cast<UPVMeshBuilderBranchRadiusData>(TD.Data))
				{
					ResolvedParams.BranchRadius = Data->Params;
				}
			}

			for (const FPCGTaggedData& TD : InContext->InputData.GetInputsByPin(PV::Pins::MeshBuilderSkeletonShapingInputLabel))
			{
				if (const UPVMeshBuilderSkeletonShapingData* Data = Cast<UPVMeshBuilderSkeletonShapingData>(TD.Data))
				{
					ResolvedParams.SkeletonShaping = Data->Params;
				}
			}

			for (const FPCGTaggedData& TD : InContext->InputData.GetInputsByPin(PV::Pins::MeshBuilderMaterialDetailsInputLabel))
			{
				if (const UPVMeshBuilderMaterialDetailData* Data = Cast<UPVMeshBuilderMaterialDetailData>(TD.Data))
				{
					ResolvedParams.MaterialDetails = Data->Params;
				}
			}

			// Displacement override: consume the pre-extracted values cached on the override-node
			// data object. The override node performs the extraction once in its
			// PostEditChangeProperty / PostLoad, so the Mesher just copies the cached array.
			for (const FPCGTaggedData& TD : InContext->InputData.GetInputsByPin(PV::Pins::MeshBuilderDisplacementInputLabel))
			{
				if (const UPVMeshBuilderDisplacementData* Data = Cast<UPVMeshBuilderDisplacementData>(TD.Data))
				{
					ResolvedParams.Displacement = Data->Params;
					ResolvedParams.DisplacementValues = Data->Values;
				}
			}

			const UPVTrunkTextureSetupData* TrunkTextureSetup = nullptr;
			if (InputTrunkTextureSetups.IsValidIndex(0))
			{
				TrunkTextureSetup = Cast<UPVTrunkTextureSetupData>(InputTrunkTextureSetups[0].Data);
			}

			// For each MaterialSetup entry marked bDeriveFromTrunkTextureSetup, resolve Material
			// and URange from the Trunk Texture Setup pin matched by generation index.
			// If no matching entry exists (pin not connected or index out of range), the
			// Material is set to null and URange resets to the full default (0, 1).
			const TArray<FPVGenerationUVRange>* GenUVs =
				TrunkTextureSetup ? &TrunkTextureSetup->TrunkTextureSetupInfo.GenerationUVs : nullptr;
			for (int32 i = 0; i < ResolvedParams.MaterialDetails.MaterialSetups.Num(); ++i)
			{
				FTrunkGenerationMaterialSetup& Entry = ResolvedParams.MaterialDetails.MaterialSetups[i];
				if (!Entry.bDeriveFromTrunkTextureSetup)
					continue;

				if (GenUVs && GenUVs->IsValidIndex(i))
				{
					// Only override Material if the TrunkTextureSetup provides a valid one.
					if (TrunkTextureSetup->TrunkTextureSetupInfo.Material)
					{
						Entry.Material = TrunkTextureSetup->TrunkTextureSetupInfo.Material;
					}
					Entry.URange = FFloatRange((*GenUVs)[i].OffsetXStart, (*GenUVs)[i].OffsetXEnd);
				}
				else
				{
					// No matching TrunkTextureSetup generation: set Material null,
					// reset X Range to the full default so nothing unexpected is applied.
					Entry.URange = FFloatRange(0.f, 1.f);
					Entry.Material = nullptr;
				}
			}

			if (!Settings->DisplacementWarnings.IsEmpty())
			{
				PCGLog::LogWarningOnGraph(FText::FromString(FString::Format(TEXT("{0} "), {*Settings->DisplacementWarnings})), InContext);
			}

			UPVMeshData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVMeshData>(InContext);

			PVE_PARAM_DEBUG_INIT(Settings, OutManagedArrayCollectionData);

			TArray<const FManagedArrayCollection*> ImportedLODMeshes;
			if (const UPVImportedMeshData* ImportedMeshData = Cast<UPVImportedMeshData>(InputData))
			{
				if (ImportedMeshData->HasMesh())
				{
					ImportedLODMeshes.Add(ImportedMeshData->GetMesh().Get());
				}
			}
			else if (const UPVImportedMeshLODData* ImportedMeshLODData = Cast<UPVImportedMeshLODData>(InputData))
			{
				const TArray<FPVLODMeshEntry>& LODEntries = ImportedMeshLODData->GetLODEntries();
				ImportedLODMeshes.Reserve(LODEntries.Num());
				for (const FPVLODMeshEntry& LODEntry : LODEntries)
				{
					ImportedLODMeshes.Add(LODEntry.Mesh.Get());
				}
			}

			FManagedArrayCollection BaseSkeleton;
			const bool bHasBaseSkeleton = FPVMeshBuilder::BuildSharedBaseSkeleton(SkeletonCollection, PlantProfileCollection, ResolvedParams,
					ResolvedLODSettings.SkeletonResolution, BaseSkeleton);

			FManagedArrayCollection OriginalSkeleton;
			TArray<int32> RefinedToOriginalPoint;
			const bool bHasOriginalSkeleton = bHasBaseSkeleton
				&& FPVBoneBuilder::RecreateOriginalSkeleton(BaseSkeleton, OriginalSkeleton, &RefinedToOriginalPoint);

			const int32 NumImportedEntries = ImportedLODMeshes.Num();
			int32 FirstReusedLOD = INDEX_NONE;
			int32 FirstSynthesizedLOD = INDEX_NONE;
			bool bAnyLODRequestsImported = false;

			for (int32 LODIndex = 0; LODIndex < ResolvedLODSettings.LODs.Num(); ++LODIndex)
			{
				const bool bRequested = ResolvedLODSettings.LODs[LODIndex].bUseImportedMesh;
				bAnyLODRequestsImported |= bRequested;

				const bool bBacked = bRequested && bHasOriginalSkeleton && ImportedLODMeshes.IsValidIndex(LODIndex)
						&& ImportedLODMeshes[LODIndex] != nullptr
						&& FPVMeshBuilder::CanReuseImportedEntry(*ImportedLODMeshes[LODIndex]);

				if (bBacked)
				{
					FirstReusedLOD = FirstReusedLOD == INDEX_NONE ? LODIndex : FirstReusedLOD;
				}
				else
				{
					FirstSynthesizedLOD = FirstSynthesizedLOD == INDEX_NONE ? LODIndex : FirstSynthesizedLOD;

					if (bRequested && NumImportedEntries > 0 && !ImportedLODMeshes.IsValidIndex(LODIndex))
					{
						UE_LOGF(LogProceduralVegetation, Log,
							"LOD %i synthesizes: Use Imported Mesh is set but the imported chain carries only %i entries.",
							LODIndex, NumImportedEntries);
					}
				}
			}

			if (bAnyLODRequestsImported && NumImportedEntries > 0 && !bHasOriginalSkeleton)
			{
				PCGLog::LogWarningOnGraph(LOCTEXT("ImportedMeshNoOriginalSkeleton",
					"Use Imported Mesh is set, but the original-topology skeleton could not be recreated, so those LODs "
					"synthesize instead. The recreation error above names the offending points."), InContext);
			}

			if (NumImportedEntries > ResolvedLODSettings.LODs.Num())
			{
				UE_LOGF(LogProceduralVegetation, Log,
					"%i of %i imported LOD entries ignored: the Mesh Builder emits the %i LODs it authors.",
					NumImportedEntries - ResolvedLODSettings.LODs.Num(), NumImportedEntries, ResolvedLODSettings.LODs.Num());
			}

			if (FirstReusedLOD != INDEX_NONE && FirstSynthesizedLOD != INDEX_NONE && FirstReusedLOD > FirstSynthesizedLOD)
			{
				UE_LOGF(LogProceduralVegetation, Log,
					"LOD %i reuses imported geometry while the finer LOD %i synthesizes, so this chain may not decrease in cost.",
					FirstReusedLOD, FirstSynthesizedLOD);
			}

			TArray<FPVLODData> LODs;
			if (bHasBaseSkeleton)
			{
				FPVMeshBuilder::GenerateMeshLODs(MoveTemp(BaseSkeleton), PlantProfileCollection, ResolvedParams, ResolvedLODSettings.LODs,
					ImportedLODMeshes, bHasOriginalSkeleton ? &OriginalSkeleton : nullptr, RefinedToOriginalPoint, LODs);
			}

			PVE_PARAM_DEBUG_END()

			if (bHasOriginalSkeleton && Settings->bCreateBones)
			{
				if (!FPVBoneBuilder::CreateBones(OriginalSkeleton, Settings->BoneParams))
				{
					PCGLog::LogWarningOnGraph(LOCTEXT("CreateBonesFailed",
						"Create Bones is set but no bones could be built from the skeleton, so the LODs are emitted unskinned."), InContext);
				}
				else if (!FPVBoneBuilder::SkinLODs(OriginalSkeleton, LODs))
				{
					PCGLog::LogWarningOnGraph(LOCTEXT("SkinLODsFailed",
						"Bones were built but one or more LODs could not be skinned. The errors above name them."), InContext);
				}
			}

			if (bHasOriginalSkeleton)
			{
				OutManagedArrayCollectionData->Initialize(MoveTemp(OriginalSkeleton));
			}
			else
			{
				OutManagedArrayCollectionData->Initialize(FManagedArrayCollection(SkeletonCollection));
			}

			OutManagedArrayCollectionData->InitializeLODs(MoveTemp(LODs));

			FPCGTaggedData& CollectionOutput = InContext->OutputData.TaggedData.Emplace_GetRef();
			CollectionOutput.Data = OutManagedArrayCollectionData;
			CollectionOutput.Pin = PCGPinConstants::DefaultOutputLabel;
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
