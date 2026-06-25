// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/MaterialEditing/CharacterMaterialEditTool.h"

// Core
#include "Containers/UnrealString.h"
#include "Math/Color.h"

// CoreUObject
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"
#include "UObject/UnrealType.h"

// Engine
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInstanceDynamic.h"

// UnrealEd
#include "ScopedTransaction.h"

// CharacterEditTools
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditMapping.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterMaterialEditTool)

#define LOCTEXT_NAMESPACE "CharacterMaterialEditTool"

void UCharacterMaterialEditTool::Initialize(const FInitParams& InParams)
{
	// Seed committed + working copies and metadata. No broadcast.
	State = InParams.InitialState;
	WorkingState = InParams.InitialState;
	TransactionSessionName = InParams.TransactionSessionName;
	ToolName = InParams.ToolName;
	Config = InParams.Config;
}

void UCharacterMaterialEditTool::PreviewState(const FInstancedStruct& InState)
{
	// Live edit: update WorkingState and repaint; Commit() publishes.
	WorkingState = InState;

	NotifyChanged();
}

void UCharacterMaterialEditTool::SetState(const FInstancedStruct& InState)
{
	// Restore a host-held value: align committed + working state, repaint, no persist.
	State = InState;
	WorkingState = InState;

	NotifyChanged();
}

const FInstancedStruct& UCharacterMaterialEditTool::GetState() const
{
	return WorkingState;
}

void UCharacterMaterialEditTool::NotifyEdited()
{
	// Live edit: repaint only. Persistence happens on Commit().
	NotifyChanged();
}

void UCharacterMaterialEditTool::Commit()
{
	// No-op if unchanged -- avoids an empty undo transaction.
	if (WorkingState == State)
	{
		return;
	}

	// Modify() snapshots the old State so undo restores the pre-edit value.
	const FText TransactionLabel = TransactionSessionName.IsEmptyOrWhitespace()
		? LOCTEXT("CommitState", "Edit Character Tool State")
		: TransactionSessionName;

	FScopedTransaction Transaction(TransactionLabel);
	Modify();

	State = WorkingState;

	NotifyCommitted();
}

const UCharacterMaterialEditConfig* UCharacterMaterialEditTool::GetConfig() const
{
	return Config;
}

void UCharacterMaterialEditTool::SetTargetMeshes(const TMap<FName, TObjectPtr<USkeletalMesh>>& InMeshesByName)
{
	TargetMeshes.Reset();
	for (const TPair<FName, TObjectPtr<USkeletalMesh>>& MeshPair : InMeshesByName)
	{
		TargetMeshes.Add(MeshPair.Key, MeshPair.Value);
	}

	// Sync onto the freshly-attached meshes (no-op when detaching).
	ApplyToTargets();
}

void UCharacterMaterialEditTool::ApplyToTargets()
{
	if (!Config || TargetMeshes.IsEmpty())
	{
		return;
	}

	const FConstStructView StateView(GetState());
	if (!StateView.GetScriptStruct())
	{
		return;
	}

	// Each mapping reads its source value(s) and writes its target slots' MIDs.
	const FCharacterMaterialEditApplyContext ApplyContext{ StateView, TargetMeshes };
	for (const TObjectPtr<UCharacterMaterialEditMapping>& Mapping : Config->Mappings)
	{
		if (IsValid(Mapping))
		{
			Mapping->Apply(ApplyContext);
		}
	}
}

void UCharacterMaterialEditTool::PostInitProperties()
{
	Super::PostInitProperties();

	// Only bind the self-apply on real instances, not the CDO.
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		return;
	}

	// Self-apply: OnChanged pushes state onto the materials, so the host needs no wiring.
	OnChanged.AddUObject(this, &UCharacterMaterialEditTool::ApplyToTargets);
}

void UCharacterMaterialEditTool::ReconcileAfterUndo()
{
	// Re-sync the NonTransactional working copy to the undo-restored State and repaint.
	WorkingState = State;

	NotifyChanged();
}

#undef LOCTEXT_NAMESPACE
