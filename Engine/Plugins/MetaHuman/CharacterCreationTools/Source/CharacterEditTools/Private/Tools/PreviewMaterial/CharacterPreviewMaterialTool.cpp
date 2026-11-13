// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/PreviewMaterial/CharacterPreviewMaterialTool.h"

#include "Algo/Find.h"
#include "CharacterEditToolsLog.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Templates/Tuple.h"
#include "Tools/CharacterEditAssetLock.h"
#include "Tools/PreviewMaterial/CharacterPreviewMaterialConfig.h"

#if WITH_EDITOR
#include "ScopedTransaction.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterPreviewMaterialTool)

#define LOCTEXT_NAMESPACE "CharacterPreviewMaterialTool"

namespace
{
bool AreMaterialOverrideStatesEqual(const FCharacterMaterialOverrideState& Left, const FCharacterMaterialOverrideState& Right)
{
	if (Left.Overrides.Num() != Right.Overrides.Num())
	{
		return false;
	}

	for (int32 Index = 0; Index < Left.Overrides.Num(); ++Index)
	{
		const FCharacterMaterialOverride& LeftOverride = Left.Overrides[Index];
		const FCharacterMaterialOverride& RightOverride = Right.Overrides[Index];
		if (LeftOverride.Slot.MeshName != RightOverride.Slot.MeshName
			|| LeftOverride.Slot.MaterialSlotName != RightOverride.Slot.MaterialSlotName
			|| LeftOverride.Material != RightOverride.Material
			|| LeftOverride.bEnabled != RightOverride.bEnabled
			|| LeftOverride.bInheritParameters != RightOverride.bInheritParameters)
		{
			return false;
		}
	}

	return true;
}

/** Copies the values InSource's instance chain overrides onto the parameters InTarget's parent also defines. */
void InheritMaterialParameters(const UMaterialInterface& InSource, UMaterialInstanceDynamic& InTarget, const TArray<FName>& InSkippedParameters)
{
	const bool bOverriddenOnly = true;

	TMap<FMaterialParameterInfo, FMaterialParameterMetadata> Parameters;
	InTarget.GetAllParametersOfType(EMaterialParameterType::Scalar, Parameters);
	for (const TPair<FMaterialParameterInfo, FMaterialParameterMetadata>& Pair : Parameters)
	{
		float Value = 0.0f;
		if (!InSkippedParameters.Contains(Pair.Key.Name) && InSource.GetScalarParameterValue(FHashedMaterialParameterInfo(Pair.Key), Value, bOverriddenOnly))
		{
			InTarget.SetScalarParameterValueByInfo(Pair.Key, Value);
		}
	}

	Parameters.Reset();
	InTarget.GetAllParametersOfType(EMaterialParameterType::Vector, Parameters);
	for (const TPair<FMaterialParameterInfo, FMaterialParameterMetadata>& Pair : Parameters)
	{
		FLinearColor Value;
		if (!InSkippedParameters.Contains(Pair.Key.Name) && InSource.GetVectorParameterValue(FHashedMaterialParameterInfo(Pair.Key), Value, bOverriddenOnly))
		{
			InTarget.SetVectorParameterValueByInfo(Pair.Key, Value);
		}
	}

	Parameters.Reset();
	InTarget.GetAllParametersOfType(EMaterialParameterType::Texture, Parameters);
	for (const TPair<FMaterialParameterInfo, FMaterialParameterMetadata>& Pair : Parameters)
	{
		UTexture* Value = nullptr;
		if (!InSkippedParameters.Contains(Pair.Key.Name) && InSource.GetTextureParameterValue(FHashedMaterialParameterInfo(Pair.Key), Value, bOverriddenOnly))
		{
			InTarget.SetTextureParameterValueByInfo(Pair.Key, Value);
		}
	}
}
}

void UCharacterPreviewMaterialTool::Initialize(const FInitParams& InParams)
{
	// Seed the catalog + selection; application is deferred until targets are attached.
	ConfigSet = InParams.ConfigSet;
	State = InParams.InitialState;
	MaterialOverrideState = InParams.InitialMaterialOverrideState;
	WorkingMaterialOverrideState = InParams.InitialMaterialOverrideState;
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
	// Transact the appearance State only; reconcile paths (bSuppressCommit) open no transaction.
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
	OverrideRestrictions.Reset();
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

TArray<FName> UCharacterPreviewMaterialTool::GetAppearanceNames() const
{
	TArray<FName> Names;
	const bool bIsAttached = CheckScriptAttached(TEXT("GetAppearanceNames"));
	if (bIsAttached)
	{
		for (const FAppearanceEntry& Entry : GetAppearances())
		{
			// None is the unset selection, so an unnamed appearance cannot be selected.
			if (!Entry.Key.IsNone())
			{
				Names.Add(Entry.Key);
			}
		}
	}
	return Names;
}

void UCharacterPreviewMaterialTool::SelectAppearance(const FName AppearanceName)
{
	const FCharacterEditOperation Operation = BeginScriptOperation(TEXT("SelectAppearance"));
	if (!Operation.IsAcquired())
	{
		return;
	}

	const TArray<FName> Names = GetAppearanceNames();
	if (!Names.Contains(AppearanceName))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SelectAppearance: no appearance named '%s'; valid appearances: %s."),
			*AppearanceName.ToString(), *FString::JoinBy(Names, TEXT(", "), [](const FName Name) { return Name.ToString(); })));
		return;
	}

	// Set even when the tool already shows it: the asset is the source of truth and may hold another appearance that the
	// tool hasn't been re-seeded with yet, and the commit writes the choice to the asset.
	SetActiveAppearance(AppearanceName);
}

FName UCharacterPreviewMaterialTool::ScriptGetActiveAppearance() const
{
	const bool bIsAttached = CheckScriptAttached(TEXT("GetActiveAppearance"));
	return bIsAttached ? GetActiveAppearance() : NAME_None;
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

TArray<FCharacterMaterialOverrideSlotInfo> UCharacterPreviewMaterialTool::GetMaterialOverrideSlots() const
{
	TArray<FCharacterMaterialOverrideSlotInfo> Slots;
	if (!IsValid(ConfigSet))
	{
		return Slots;
	}

	for (const TPair<FName, TObjectPtr<UCharacterMaterialEditOverrideConfig>>& OverridePair : ConfigSet->MaterialOverrides)
	{
		const UCharacterMaterialEditOverrideConfig* OverrideConfig = OverridePair.Value;
		if (!IsValid(OverrideConfig) || !ConfigSet->ReferenceMeshes.Contains(OverridePair.Key))
		{
			continue;
		}

		for (const FCharacterMaterialEditOverride& Override : OverrideConfig->Overrides)
		{
			if (!Override.bAllowOverride || Override.MaterialSlot.IsNone())
			{
				continue;
			}

			const FCharacterMaterialOverrideSlotInfo* ExistingSlot = Algo::FindBy(Slots, MakeTuple(OverridePair.Key, Override.MaterialSlot),
				[](const FCharacterMaterialOverrideSlotInfo& Info)
				{
					return MakeTuple(Info.Slot.MeshName, Info.Slot.MaterialSlotName);
				});
			if (ExistingSlot)
			{
				continue;
			}

			FCharacterMaterialOverrideSlotInfo& Info = Slots.AddDefaulted_GetRef();
			Info.Slot.MeshName = OverridePair.Key;
			Info.Slot.MaterialSlotName = Override.MaterialSlot;
			Info.Label = Override.Label.IsEmpty()
				? FText::FromName(Override.MaterialSlot)
				: FText::Format(LOCTEXT("OverrideSlotLabel", "{0} ({1})"), Override.Label, FText::FromName(Override.MaterialSlot));
		}
	}

	return Slots;
}

const TArray<FCharacterMaterialSlotRestriction>& UCharacterPreviewMaterialTool::GetOverrideRestrictions() const
{
	return OverrideRestrictions;
}

const FCharacterMaterialOverrideState& UCharacterPreviewMaterialTool::GetMaterialOverrideState() const
{
	return WorkingMaterialOverrideState;
}

const FCharacterMaterialOverrideState& UCharacterPreviewMaterialTool::GetCommittedMaterialOverrideState() const
{
	return MaterialOverrideState;
}

void UCharacterPreviewMaterialTool::PreviewMaterialOverrides(const FCharacterMaterialOverrideState& InState)
{
	WorkingMaterialOverrideState = InState;
	ApplyToTargets();
}

void UCharacterPreviewMaterialTool::CommitMaterialOverrides()
{
	if (bSuppressCommit || AreMaterialOverrideStatesEqual(WorkingMaterialOverrideState, MaterialOverrideState))
	{
		return;
	}

#if WITH_EDITOR
	FScopedTransaction Transaction(LOCTEXT("CommitMaterialOverrides", "Edit Material Overrides"));
	Modify();
#endif

	MaterialOverrideState = WorkingMaterialOverrideState;
	NotifyChanged();
	OnMaterialOverridesCommitted.Broadcast();
}

void UCharacterPreviewMaterialTool::SetMaterialOverrideState(const FCharacterMaterialOverrideState& InState)
{
	MaterialOverrideState = InState;
	WorkingMaterialOverrideState = InState;

	// ApplyToTargets() broadcasts OnChanged on every path.
	ApplyToTargets();
}

void UCharacterPreviewMaterialTool::ApplyToTargets()
{
	RestorePreviewMaterials();
	const UCharacterPreviewMaterialConfig* Config = GetActiveConfig();
	if (!IsValid(Config) || TargetMeshesByName.IsEmpty())
	{
		ApplyMaterialOverrides();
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

	ApplyMaterialOverrides();
	NotifyChanged();
}

const FCharacterMaterialEditOverride* UCharacterPreviewMaterialTool::FindMaterialOverrideConfig(const FCharacterMaterialMeshSlot& InSlot) const
{
	if (!IsValid(ConfigSet))
	{
		return nullptr;
	}

	const TObjectPtr<UCharacterMaterialEditOverrideConfig>* OverrideConfig = ConfigSet->MaterialOverrides.Find(InSlot.MeshName);
	if (!OverrideConfig || !IsValid(*OverrideConfig))
	{
		return nullptr;
	}

	return Algo::FindBy((*OverrideConfig)->Overrides, InSlot.MaterialSlotName, &FCharacterMaterialEditOverride::MaterialSlot);
}

bool UCharacterPreviewMaterialTool::DidMaterialOverridesApplySuccessfully() const
{
	return bMaterialOverridesAppliedSuccessfully;
}

void UCharacterPreviewMaterialTool::ApplyMaterialOverrides()
{
	bMaterialOverridesAppliedSuccessfully = true;
	const FName Appearance = GetEffectiveAppearance();
	for (const FCharacterMaterialOverride& Override : WorkingMaterialOverrideState.Overrides)
	{
		if (!Override.bEnabled || Override.Material.IsNull())
		{
			continue;
		}

		const FCharacterMaterialEditOverride* OverrideConfig = FindMaterialOverrideConfig(Override.Slot);
		if (!OverrideConfig || !OverrideConfig->bAllowOverride)
		{
			continue;
		}

		if (!OverrideConfig->AllowedAppearances.IsEmpty() && !OverrideConfig->AllowedAppearances.Contains(Appearance))
		{
			continue;
		}

		const TWeakObjectPtr<USkeletalMesh>* FoundMesh = TargetMeshesByName.Find(Override.Slot.MeshName);
		USkeletalMesh* Mesh = FoundMesh ? FoundMesh->Get() : nullptr;
		if (!IsValid(Mesh))
		{
			continue;
		}

		FSkeletalMaterial* MaterialSlot = Algo::FindBy(Mesh->GetMaterials(), Override.Slot.MaterialSlotName, &FSkeletalMaterial::MaterialSlotName);
		if (!MaterialSlot)
		{
			continue;
		}

		UMaterialInterface* ParentMaterial = Override.Material.LoadSynchronous();
		if (!ParentMaterial)
		{
			UE_LOGF(LogCharacterEditTools, Warning,
				"Preview material tool: skipping override for slot '%ls' of '%ls': material '%ls' could not be loaded",
				*Override.Slot.MaterialSlotName.ToString(), *Override.Slot.MeshName.ToString(), *Override.Material.ToString());
			bMaterialOverridesAppliedSuccessfully = false;
			continue;
		}

		UMaterialInstanceDynamic* DynamicMaterial = UMaterialInstanceDynamic::Create(ParentMaterial, this);
		if (!DynamicMaterial)
		{
			bMaterialOverridesAppliedSuccessfully = false;
			continue;
		}

		if (Override.bInheritParameters && MaterialSlot->MaterialInterface)
		{
			InheritMaterialParameters(*MaterialSlot->MaterialInterface, *DynamicMaterial, OverrideConfig->SkipInheritanceParameters);
		}

		// Always back up: the slot may hold a material no appearance wrote, and removing the override must restore it.
		FCharacterPreviewMaterialSlotBackup& Backup = PreviewMaterialBackups.AddDefaulted_GetRef();
		Backup.Mesh = Mesh;
		Backup.SlotName = Override.Slot.MaterialSlotName;
		Backup.Material = MaterialSlot->MaterialInterface;
		MaterialSlot->MaterialInterface = DynamicMaterial;

		// Edit tools write the override like any slot MID, unless it opts out of inheriting their parameters.
		FCharacterMaterialSlotRestriction& Restriction = OverrideRestrictions.AddDefaulted_GetRef();
		Restriction.Slot = Override.Slot;
		Restriction.bAcceptsEdits = Override.bInheritParameters;
		Restriction.SkippedParameters = OverrideConfig->SkipInheritanceParameters;
	}
}

void UCharacterPreviewMaterialTool::ReconcileAfterUndo()
{
	WorkingMaterialOverrideState = MaterialOverrideState;
	ApplyToTargets();

	// A live preview may already match the restored value while the host still holds the previous commit.
	// Always let the host reconcile its persisted overrides; it skips writes when they are unchanged.
	OnMaterialOverridesCommitted.Broadcast();
}

const UCharacterPreviewMaterialConfig* UCharacterPreviewMaterialTool::GetActiveConfig() const
{
	// Resolve via the effective appearance (persisted selection, else config-set default).
	return ConfigSet ? ConfigSet->FindConfig(GetEffectiveAppearance()) : nullptr;
}

#undef LOCTEXT_NAMESPACE
