// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanGeometryExportTool.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/NotNull.h"
#include "MetaHumanCharacterPaletteUnpackHelpers.h"
#include "MetaHumanSkeletalMeshEditTool.h"
#include "MetaHumanTechEditToolsLog.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/CharacterMaterialEditTool.h"
#include "Tools/PreviewMaterial/CharacterPreviewMaterialConfig.h"
#include "Tools/PreviewMaterial/CharacterPreviewMaterialTool.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	/**
	 * Keep material-config and preview mesh keys consistent so material application finds its targets.
	 */
	static const FName ExportFaceMaterialMeshKey(TEXT("Face"));
	static const FName ExportBodyMaterialMeshKey(TEXT("Body"));

	/** Material-edit tools write directly to slot MIDs, so detach any remaining shared preview instances. */
	static bool IsolateDynamicMaterials(
		TNotNull<USkeletalMesh*> InMesh,
		TNotNull<const UCharacterPreviewMaterialTool*> InPreviewMaterialTool)
	{
		TMap<UMaterialInstanceDynamic*, UMaterialInstanceDynamic*> Copies;
		bool bSucceeded = true;
		for (FSkeletalMaterial& MaterialSlot : InMesh->GetMaterials())
		{
			UMaterialInstanceDynamic* DynamicMaterial = Cast<UMaterialInstanceDynamic>(MaterialSlot.MaterialInterface);
			if (!DynamicMaterial || DynamicMaterial->IsIn(InMesh) || DynamicMaterial->IsIn(InPreviewMaterialTool))
			{
				continue;
			}

			UMaterialInstanceDynamic*& Copy = Copies.FindOrAdd(DynamicMaterial);
			if (!Copy)
			{
				Copy = DuplicateObject(DynamicMaterial, GetTransientPackage(),
					MakeUniqueObjectName(GetTransientPackage(), DynamicMaterial->GetClass(), TEXT("SolvedMaterial")));
				if (IsValid(Copy))
				{
					Copy->SetFlags(RF_Transient);
				}
			}
			if (IsValid(Copy))
			{
				MaterialSlot.MaterialInterface = Copy;
			}
			else
			{
				UE_LOGF(LogMetaHumanTechEditTools, Warning,
					"Using the default material for slot '%ls' of '%ls': its preview material could not be copied",
					*MaterialSlot.MaterialSlotName.ToString(), *InMesh->GetName());
				MaterialSlot.MaterialInterface = UMaterial::GetDefaultMaterial(MD_Surface);
				bSucceeded = false;
			}
		}
		return bSucceeded;
	}

	/**
	 * Converts transient-tool dynamic materials into mesh-owned constants that can be saved.
	 */
	static bool ConvertDynamicMaterialsToConstants(USkeletalMesh* InMesh)
	{
		if (!IsValid(InMesh))
		{
			return true;
		}
		bool bSucceeded = true;
		TMap<const UMaterialInstanceDynamic*, UMaterialInstanceConstant*> ConvertedMaterials;

		TArray<FSkeletalMaterial> Materials = InMesh->GetMaterials();
		for (FSkeletalMaterial& MaterialSlot : Materials)
		{
			const UMaterialInstanceDynamic* DynamicMaterial = Cast<UMaterialInstanceDynamic>(MaterialSlot.MaterialInterface);
			if (!DynamicMaterial)
			{
				continue;
			}

			// CreateMaterialInstanceCopy would assert without a parent. A dynamic instance cannot be
			// saved on an exported mesh, so replace it with a persistent fallback.
			if (!DynamicMaterial->Parent)
			{
				UE_LOGF(LogMetaHumanTechEditTools, Warning,
					"Using the default material for slot '%ls' of '%ls': its dynamic material instance has no parent material",
					*MaterialSlot.MaterialSlotName.ToString(), *InMesh->GetName());
				MaterialSlot.MaterialInterface = UMaterial::GetDefaultMaterial(MD_Surface);
				bSucceeded = false;
				continue;
			}

			// Outered to the mesh, so the constant is written into the mesh's own package when saved.
			// Copies only the parameters that differ from the parent, which is why the shared
			// helper is used rather than the engine's flattening equivalent.
			UMaterialInstanceConstant*& ConstantMaterial = ConvertedMaterials.FindOrAdd(DynamicMaterial);
			if (!ConstantMaterial)
			{
				ConstantMaterial = UE::MetaHuman::PaletteUnpackHelpers::CreateMaterialInstanceCopy(DynamicMaterial, InMesh);
			}
			if (IsValid(ConstantMaterial))
			{
				MaterialSlot.MaterialInterface = ConstantMaterial;
			}
			else
			{
				UE_LOGF(LogMetaHumanTechEditTools, Warning,
					"Using the default material for slot '%ls' of '%ls': its dynamic material could not be converted",
					*MaterialSlot.MaterialSlotName.ToString(), *InMesh->GetName());
				MaterialSlot.MaterialInterface = UMaterial::GetDefaultMaterial(MD_Surface);
				bSucceeded = false;
			}
		}

		InMesh->SetMaterials(Materials);

		return bSucceeded;
	}
}

bool UMetaHumanGeometryExportTool::ApplySolvedMeshMaterials(
	const FMetaHumanGeometryExportInput& InInput,
	const FMetaHumanSkelMeshToolMeshTargets& InMeshTargets,
	FName InAppearanceKey) const
{
	TMap<FName, TObjectPtr<USkeletalMesh>> MeshesByName;
	if (IsValid(InMeshTargets.FaceMesh))
	{
		MeshesByName.Add(ExportFaceMaterialMeshKey, InMeshTargets.FaceMesh);
	}
	if (IsValid(InMeshTargets.BodyMesh))
	{
		MeshesByName.Add(ExportBodyMaterialMeshKey, InMeshTargets.BodyMesh);
	}
	if (MeshesByName.IsEmpty())
	{
		return false;
	}
	const auto ConvertRemainingDynamicMaterials = [&MeshesByName]()
	{
		bool bConverted = true;
		for (const TPair<FName, TObjectPtr<USkeletalMesh>>& MeshPair : MeshesByName)
		{
			bConverted &= ConvertDynamicMaterialsToConstants(MeshPair.Value);
		}
		return bConverted;
	};

	const UCharacterPreviewMaterialsConfig* PreviewMaterialsConfig = InInput.PreviewMaterialsConfig.Get();
	if (!IsValid(PreviewMaterialsConfig))
	{
		UE_LOGF(LogMetaHumanTechEditTools, Error,
			"Preparing materials for '%ls': no preview-materials config was supplied",
			*InInput.CharacterName);
		ConvertRemainingDynamicMaterials();
		return false;
	}
	FName EffectiveAppearance = InAppearanceKey.IsNone()
		? PreviewMaterialsConfig->DefaultAppearance : InAppearanceKey;
	if (!IsValid(PreviewMaterialsConfig->FindConfig(EffectiveAppearance)))
	{
		if (!InAppearanceKey.IsNone() && IsValid(PreviewMaterialsConfig->FindConfig(PreviewMaterialsConfig->DefaultAppearance)))
		{
			UE_LOGF(LogMetaHumanTechEditTools, Warning,
				"Preparing materials for '%ls': appearance '%ls' is unavailable; using default appearance '%ls'",
				*InInput.CharacterName, *InAppearanceKey.ToString(), *PreviewMaterialsConfig->DefaultAppearance.ToString());
			EffectiveAppearance = PreviewMaterialsConfig->DefaultAppearance;
		}
		else
		{
			UE_LOGF(LogMetaHumanTechEditTools, Error,
				"Preparing materials for '%ls': appearance '%ls' and the default appearance are unavailable",
				*InInput.CharacterName, *EffectiveAppearance.ToString());
			ConvertRemainingDynamicMaterials();
			return false;
		}
	}

	// Throwaway tools, as with the mesh solver: the logic that turns an appearance into per-slot materials
	// lives in the tool. These instances apply the input snapshot without registration or transactions.
	const TStrongObjectPtr<UCharacterPreviewMaterialTool> PreviewMaterialTool(
		NewObject<UCharacterPreviewMaterialTool>(GetTransientPackage()));

	// Seed the resolved appearance. The preview tool only falls back for an unset key, not a stale one.
	const UCharacterPreviewMaterialTool::FInitParams PreviewMaterialInitParams
	{
		.ConfigSet = PreviewMaterialsConfig,
		.InitialState = FCharacterPreviewMaterialState
		{
			.ActiveAppearanceName = EffectiveAppearance
		},
		.InitialMaterialOverrideState = InInput.MaterialOverrideState,
	};

	PreviewMaterialTool->Initialize(PreviewMaterialInitParams);

	// Attaching the meshes is what applies: every slot the appearance names gets a dynamic instance of its
	// authored material, and slots with an applicable override get an instance of the override material.
	PreviewMaterialTool->SetTargetMeshes(MeshesByName);
	const TArray<FCharacterMaterialSlotRestriction>& OverrideRestrictions = PreviewMaterialTool->GetOverrideRestrictions();

	// Slots the appearance did not replace may still hold shared MIDs. Keep
	// their copies transient; the exporter also excludes preexisting mesh-owned MIDs from saving.
	bool bMaterialsIsolated = true;
	for (const TPair<FName, TObjectPtr<USkeletalMesh>>& MeshPair : MeshesByName)
	{
		bMaterialsIsolated &= IsolateDynamicMaterials(MeshPair.Value.Get(), PreviewMaterialTool.Get());
	}

	// Apply appearance first: material-edit tools need existing dynamic instances and do not create them.
	bool bSavedMaterialEditsApplied = true;
	for (const FMetaHumanGeometryExportMaterialState& MaterialState : InInput.MaterialStates)
	{
		const FName MaterialToolName = MaterialState.ToolName;
		const FInstancedPropertyBag& PersistedBag = MaterialState.State;
		const UCharacterMaterialEditConfig* MaterialConfig = MaterialState.Config;
		if (!IsValid(MaterialConfig))
		{
			if (PersistedBag.GetPropertyBagStruct())
			{
				UE_LOGF(LogMetaHumanTechEditTools, Error,
					"Could not apply saved '%ls' material state for '%ls': no material-edit config is registered",
					*MaterialToolName.ToString(), *InInput.CharacterName);
				bSavedMaterialEditsApplied = false;
			}
			else
			{
				UE_LOGF(LogMetaHumanTechEditTools, Warning,
					"Preparing '%ls' without '%ls' material edits: no material-edit config is registered",
					*InInput.CharacterName, *MaterialToolName.ToString());
			}
			continue;
		}

		// Seed from the committed input snapshot, or the config's schema defaults when no state was supplied.
		const FInstancedPropertyBag& SeedBag =
			PersistedBag.GetPropertyBagStruct() ? PersistedBag : MaterialConfig->CustomPropertiesStruct;

		FInstancedStruct InitialState;
		InitialState.InitializeAs(SeedBag.GetPropertyBagStruct(), SeedBag.GetValue().GetMemory());

		const UCharacterMaterialEditTool::FInitParams MaterialEditInitParams
		{
			.InitialState = MoveTemp(InitialState),
			.ToolName = MaterialToolName,
			.Config = MaterialConfig,
		};

		const TStrongObjectPtr<UCharacterMaterialEditTool> MaterialEditTool(
			NewObject<UCharacterMaterialEditTool>(GetTransientPackage()));
		MaterialEditTool->Initialize(MaterialEditInitParams);

		// Attaching applies, as above.
		MaterialEditTool->SetTargetMeshes(MeshesByName, OverrideRestrictions);
	}

	// Slots can now hold tool-owned or transient copied dynamic instances. Freeze each one into a
	// constant the mesh owns, while the meshes still carry them.
	const bool bMaterialsConverted = ConvertRemainingDynamicMaterials();

	const bool bSucceeded = (InAppearanceKey.IsNone() || EffectiveAppearance == InAppearanceKey)
		&& PreviewMaterialTool->DidMaterialOverridesApplySuccessfully()
		&& bMaterialsIsolated && bSavedMaterialEditsApplied && bMaterialsConverted;
	if (bSucceeded)
	{
		UE_LOGF(LogMetaHumanTechEditTools, Display,
			"Applied appearance '%ls' and converted the material instances for '%ls'",
			*EffectiveAppearance.ToString(), *InInput.CharacterName);
	}
	else
	{
		UE_LOGF(LogMetaHumanTechEditTools, Error,
			"Material preparation for '%ls' with appearance '%ls' was incomplete",
			*InInput.CharacterName, *EffectiveAppearance.ToString());
	}
	return bSucceeded;
}
