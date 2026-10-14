// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/PreviewMaterial/CharacterPreviewMaterialTool.h"

// Core
#include "Algo/Find.h"

// Engine
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

#if WITH_EDITOR
#include "ScopedTransaction.h"
#endif

// CharacterEditTools
#include "Tools/PreviewMaterial/CharacterPreviewMaterialConfig.h"
#include "CharacterEditToolsLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterPreviewMaterialTool)

#define LOCTEXT_NAMESPACE "CharacterPreviewMaterialTool"

void UCharacterPreviewMaterialTool::Initialize(const FInitParams& InParams)
{
	// Seed the catalog + selection; application is deferred until targets are attached.
	ConfigSet = InParams.ConfigSet;
	State = InParams.InitialState;
	ToolName = InParams.ToolName;

	// No seeded appearance (unconfigured asset): fall back to the config-set default so the tool reports a
	// valid state immediately, letting the host persist a concrete default right after Initialize().
	if (!State.IsValid())
	{
		if (IsValid(ConfigSet))
		{
			State.ActiveAppearanceName = ConfigSet->DefaultAppearance;
		}
	}
}

void UCharacterPreviewMaterialTool::SetTargetMeshes(const TMap<FName, TObjectPtr<USkeletalMesh>>& InMeshesByName)
{
	TargetMeshesByName.Reset();
	for (const TPair<FName, TObjectPtr<USkeletalMesh>>& MeshPair : InMeshesByName)
	{
		if (!IsValid(MeshPair.Value))
		{
			continue;
		}

		// Skip names the config doesn't know about: no material set can resolve to them (likely host wiring bug).
		if (IsValid(ConfigSet) && !ConfigSet->ReferenceMeshes.Contains(MeshPair.Key))
		{
			UE_LOGF(LogCharacterEditTools, Warning,
				"Preview material tool: target mesh name '%ls' is not a reference mesh in the config; ignoring it",
				*MeshPair.Key.ToString());
			continue;
		}

		TargetMeshesByName.Add(MeshPair.Key, MeshPair.Value);
	}

	// Attaching/detaching re-syncs the preview to the active selection without committing.
	{
		TGuardValue<bool> SuppressCommitGuard(bSuppressCommit, true);
		ApplyToTargets();
	}

}

void UCharacterPreviewMaterialTool::SetActiveAppearance(FName InAppearanceName)
{
	ParameterAppearance = NAME_None;
	PreviewAppearance = NAME_None;
	// Transact only State; reconcile paths (bSuppressCommit) open no transaction.
	{
#if WITH_EDITOR
		FScopedTransaction Transaction(LOCTEXT("SetActiveAppearance", "Set Preview Material"), !bSuppressCommit);
		Modify();
#endif
		State.ActiveAppearanceName = InAppearanceName;
	}

	ApplyToTargets();


	if (!bSuppressCommit)
	{
		UE_LOGF(LogCharacterEditTools, Display, "Preview material tool: set active appearance '%ls'", *InAppearanceName.ToString());
		OnCommitted.Broadcast();
	}
}

bool UCharacterPreviewMaterialTool::HasAppearance(FName InAppearanceName) const
{
	return ConfigSet && IsValid(ConfigSet->FindConfig(InAppearanceName));
}

bool UCharacterPreviewMaterialTool::SetPreviewAppearance(FName InAppearanceName)
{
	if (InAppearanceName.IsNone() || !HasAppearance(InAppearanceName))
	{
		return false;
	}
	if (ParameterAppearance != InAppearanceName)
	{
		ParameterAppearance = NAME_None;
	}
	PreviewAppearance = InAppearanceName;
	ApplyToTargets();
	return true;
}

void UCharacterPreviewMaterialTool::ClearPreviewAppearance()
{
	if (!PreviewAppearance.IsNone())
	{
		ParameterAppearance = NAME_None;
		PreviewAppearance = NAME_None;
		ApplyToTargets();
	}
}

FName UCharacterPreviewMaterialTool::GetPreviewAppearance() const
{
	return PreviewAppearance;
}

FName UCharacterPreviewMaterialTool::GetEffectiveAppearance() const
{
	return PreviewAppearance.IsNone() ? GetActiveAppearance() : PreviewAppearance;
}

void UCharacterPreviewMaterialTool::SetPreviewMaterialParameters(FName InAppearanceName, FLinearColor InColor, float InOpacity)
{
	ParameterAppearance = InAppearanceName;
	PreviewColor = InColor;
	PreviewOpacity = FMath::Clamp(InOpacity, 0.0f, 1.0f);
	if (PreviewAppearance == ParameterAppearance && !PreviewAppearance.IsNone())
	{
		for (const TWeakObjectPtr<UMaterialInstanceDynamic>& Material : PreviewMaterialInstances)
		{
			if (UMaterialInstanceDynamic* MID = Material.Get())
			{
				ApplyPreviewParameters(MID);
			}
		}
	}
}

void UCharacterPreviewMaterialTool::ApplyPreviewParameters(UMaterialInstanceDynamic* InMaterial)
{
	if (!ParameterAppearance.IsNone() && PreviewAppearance == ParameterAppearance)
	{
		InMaterial->SetVectorParameterValue(TEXT("BaseColor"), PreviewColor);
		InMaterial->SetScalarParameterValue(TEXT("Opacity"), PreviewOpacity);
		InMaterial->SetScalarParameterValue(TEXT("Use BaseColor Map"), 0.0f);
	}
}

bool UCharacterPreviewMaterialTool::RestorePreviewMaterials()
{
	bool bRestored = false;
	for (int32 Index = PreviewMaterialBackups.Num() - 1; Index >= 0; --Index)
	{
		const FCharacterPreviewMaterialSlotBackup& Backup = PreviewMaterialBackups[Index];
		if (USkeletalMesh* Mesh = Backup.Mesh.Get())
		{
			if (FSkeletalMaterial* Slot = Algo::FindBy(Mesh->GetMaterials(), Backup.SlotName, &FSkeletalMaterial::MaterialSlotName))
			{
				Slot->MaterialInterface = Backup.Material;
				bRestored = true;
			}
		}
	}
	PreviewMaterialBackups.Reset();
	PreviewMaterialInstances.Reset();
	return bRestored;
}

void UCharacterPreviewMaterialTool::Shutdown()
{
	// Restore slots without notifying hosts or sibling tools during registry teardown.
	RestorePreviewMaterials();
	PreviewAppearance = NAME_None;
	ParameterAppearance = NAME_None;
	TargetMeshesByName.Reset();
	Super::Shutdown();
}

FName UCharacterPreviewMaterialTool::GetActiveAppearance() const
{
	// Persisted State wins; the config-set default is a safety net for when State carries no selection
	// (Initialize() normally seeds it). Not written back to State.
	if (!State.ActiveAppearanceName.IsNone())
	{
		return State.ActiveAppearanceName;
	}

	return IsValid(ConfigSet) ? ConfigSet->DefaultAppearance : NAME_None;
}

FText UCharacterPreviewMaterialTool::GetActiveDisplayName() const
{
	if (const UCharacterPreviewMaterialConfig* Config = ConfigSet ? ConfigSet->FindConfig(GetActiveAppearance()) : nullptr)
	{
		return Config->DisplayName;
	}

	return FText::GetEmpty();
}

TArray<UCharacterPreviewMaterialTool::FAppearanceEntry> UCharacterPreviewMaterialTool::GetAppearances() const
{
	TArray<FAppearanceEntry> Appearances;

	if (ConfigSet)
	{
		Appearances.Reserve(ConfigSet->Configs.Num());
		for (const TPair<FName, TObjectPtr<UCharacterPreviewMaterialConfig>>& ConfigPair : ConfigSet->Configs)
		{
			if (IsValid(ConfigPair.Value) && ConfigPair.Value->bUserSelectable)
			{
				Appearances.Add({ ConfigPair.Key, ConfigPair.Value->DisplayName });
			}
		}
	}

	return Appearances;
}

const FCharacterPreviewMaterialState& UCharacterPreviewMaterialTool::GetState() const
{
	return State;
}

void UCharacterPreviewMaterialTool::SetState(const FCharacterPreviewMaterialState& InState)
{
	// Restore a host-held value (restore-on-open). Undo/redo go through PostEditUndo() instead, not here.
	// Overwrite, then re-apply without a transaction or OnCommitted.
	State = InState;

	{
		TGuardValue<bool> SuppressCommitGuard(bSuppressCommit, true);
		ApplyToTargets();
	}

}

void UCharacterPreviewMaterialTool::ApplyToTargets()
{
	RestorePreviewMaterials();
	const UCharacterPreviewMaterialConfig* Config = GetActiveConfig();
	if (!IsValid(Config) || TargetMeshesByName.IsEmpty())
	{
		NotifyChanged();
		return;
	}

	// Each set names its target mesh (MeshName) and a material per slot. Resolve the live mesh and write the
	// slot materials onto it (matched by slot name); the host's preview actors render the change.
	for (const UCharacterPreviewMaterialSet* MaterialSet : Config->MaterialSets)
	{
		if (!IsValid(MaterialSet))
		{
			continue;
		}

		const TWeakObjectPtr<USkeletalMesh>* FoundMesh = TargetMeshesByName.Find(MaterialSet->MeshName);
		USkeletalMesh* Mesh = FoundMesh ? FoundMesh->Get() : nullptr;
		if (!IsValid(Mesh))
		{
			continue;
		}

		TArray<FSkeletalMaterial>& Materials = Mesh->GetMaterials();
		for (const TPair<FName, TSoftObjectPtr<UMaterialInterface>>& SlotPair : MaterialSet->SlotMaterials)
		{
			UMaterialInterface* ParentMaterial = SlotPair.Value.LoadSynchronous();
			if (!ParentMaterial)
			{
				continue;
			}

			// Apply a MID of the authored parent (not the parent) so downstream tools (eyes/makeup) can drive it.
			// Always parented to the authored material, so re-applying never nests MIDs; the mesh slot keeps it alive.
			if (FSkeletalMaterial* FoundMaterialSlot = Algo::FindBy(Materials, SlotPair.Key, &FSkeletalMaterial::MaterialSlotName))
			{
				UMaterialInstanceDynamic* DynamicMaterial = UMaterialInstanceDynamic::Create(ParentMaterial, this);
				if (DynamicMaterial)
				{
					if (!PreviewAppearance.IsNone())
					{
						FCharacterPreviewMaterialSlotBackup Backup;
						Backup.Mesh = Mesh;
						Backup.SlotName = SlotPair.Key;
						Backup.Material = FoundMaterialSlot->MaterialInterface;
						PreviewMaterialBackups.Add(MoveTemp(Backup));
						PreviewMaterialInstances.Add(DynamicMaterial);
						ApplyPreviewParameters(DynamicMaterial);
					}
					FoundMaterialSlot->MaterialInterface = DynamicMaterial;
				}
				else
				{
					// Should never happen (parent loaded); log rather than silently skip.
					UE_LOGF(LogCharacterEditTools, Warning,
						"Preview material tool: failed to create a dynamic material instance for slot '%ls' (parent '%ls')",
						*SlotPair.Key.ToString(), *ParentMaterial->GetName());
				}
			}
		}
	}
	NotifyChanged();
}

void UCharacterPreviewMaterialTool::ReconcileAfterUndo()
{
	// Base wrapped us in the suppress guard and fires OnCommitted after (asset mirror is stale). Re-apply + repaint.
	ApplyToTargets();
}

const UCharacterPreviewMaterialConfig* UCharacterPreviewMaterialTool::GetActiveConfig() const
{
	// Resolve via the effective appearance (persisted selection, else config-set default).
	return ConfigSet ? ConfigSet->FindConfig(GetEffectiveAppearance()) : nullptr;
}

#undef LOCTEXT_NAMESPACE
