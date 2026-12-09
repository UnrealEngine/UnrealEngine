// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Operations/DragAndDrop/RegisterDropOperations.h"

#include "Columns/EntityIdentificationColumns.h"
#include "DragAndDrop/DropOperationInput.h"
#include "DragAndDrop/DropOperationSystem.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "LevelEntity.h"
#include "Operations/DragAndDrop/EntityUtilities.h"
#include "Prefabs/EntityPrefabEditorMode.h"
#include "SceneGraphUtil.h"
#include "TedsOperationInput.h"
#include "TransformEntityComponent.h"

#define LOCTEXT_NAMESPACE "DragAndDrop_ReparentEntity"

namespace UE::Editor::DataStorage::Operations
{

namespace ReparentEntity_Private
{

static bool Probe(const ICoreProvider& Storage, RowHandle InputRow)
{
	// Just test that the source is an entity.
	RowHandle SourceRow = Utilities::GetSourceRow(Storage, InputRow);
	return Storage.HasColumns<FEntityTag>(SourceRow);
}
	
static TOptional<FResult> ReparentEntity(ICoreProvider& Storage, RowHandle InputRow, bool bApply)
{	
	FText* OutDescription = Utilities::GetDescriptionPtr(Storage, InputRow);
	if (!Utilities::IsValidEntityInput(Storage, InputRow, OutDescription))
	{
		return {};
	}

	RowHandle SourceRow = Utilities::GetSourceRow(Storage, InputRow);
	verse::entity* SourceEntity = Utilities::GetEntityFromRow(Storage, SourceRow);
	if (!SourceEntity)
	{
		if (OutDescription)
		{
			*OutDescription = LOCTEXT("SourceInvalid", "Source is not a valid entity.");
		}
		return {};
	}

	const RowHandle TargetRow = Utilities::GetDropTargetRow(Storage, InputRow);

	verse::entity* TargetEntity = nullptr;
	bool bIsWorldRootTarget = false;

	// World row: treat as a drop onto the level entity. 
	// Only reached via the outliner empty-space; this is the only path that root-reparents an entity.
	if (Storage.HasColumns<FWorldTag>(TargetRow))
	{
		const FTypedElementWorldColumn* WorldColumn = Storage.GetColumn<FTypedElementWorldColumn>(TargetRow);
		UWorld* TargetWorld = WorldColumn ? WorldColumn->World.Get() : nullptr;
		if (!TargetWorld || TargetWorld != SourceEntity->GetWorld())
		{
			if (OutDescription)
			{
				*OutDescription = LOCTEXT("TargetInvalid", "Entity cannot be placed on this target.");
			}
			return {};
		}

		TargetEntity = SourceEntity->GetRootEntity();
		bIsWorldRootTarget = true;
		
	}
	else
	{
		TargetEntity = Utilities::GetTargetEntity(Storage, InputRow, OutDescription);
		if (!TargetEntity)
		{
			return {};
		}

		// Reject cross-world targets explicitly
		if (TargetEntity->GetWorld() != SourceEntity->GetWorld())
		{
			if (OutDescription)
			{
				*OutDescription = LOCTEXT("TargetInvalid", "Entity cannot be placed on this target.");
			}
			return {};
		}

		// GetTargetEntity promotes a bare ULevel target (e.g. a viewport drop on empty level geometry) to the
		// source's level-entity root, which is the same object as an intentional root reparent. Suppress that implicit promotion here.
		if (SourceEntity->GetRootEntity() == TargetEntity)
		{
			TargetEntity = nullptr;
		}
	}

	// While editing a prefab in place, only allow dropping onto sub-entities of the prefab being edited
	if (TargetEntity != nullptr && !UEntityPrefabEditorMode::IsValidEditInPlaceDropTarget(TargetEntity, OutDescription))
	{
		return {};
	}

	const bool bWouldReparent = (TargetEntity != nullptr) && (SourceEntity->GetParentNative() != TargetEntity);
	if (bWouldReparent && !SceneGraphUtil::CanParent(TargetEntity, SourceEntity, OutDescription))
	{
		return {};
	}

	const FDropTransformColumn* TransformColumn = Storage.GetColumn<FDropTransformColumn>(InputRow);

	// See if there's nothing to do. That is a successful no-op, so the rest of a mixed selection can still move.
	if (TargetEntity != nullptr && !bWouldReparent
		// Even if there's no actual reparenting, we still support transforming as part of the operation
		&& !TransformColumn)
	{
		if (OutDescription)
		{
			*OutDescription = bIsWorldRootTarget
				? LOCTEXT("AlreadyAtWorldRoot", "Entity is already at world root.")
				: FText::Format(LOCTEXT("AlreadyParented", "Entity is already a child of '{0}'."),
					Utilities::GetPlainEntityName(TargetEntity));
		}
		return FResult();
	}

	if (!bApply)
	{
		if (OutDescription)
		{
			if (bIsWorldRootTarget)
			{
				*OutDescription = FText::Format(LOCTEXT("DescriptionMoveToWorldRoot", "Move '{0}' to world root."),
					Utilities::GetPlainEntityName(SourceEntity));
			}
			else
			{
				*OutDescription = bWouldReparent
					? FText::Format(LOCTEXT("Description", "Reparent '{0}' to '{1}'."),
						Utilities::GetPlainEntityName(SourceEntity), Utilities::GetPlainEntityName(TargetEntity))
					: FText::Format(LOCTEXT("DescriptionMove", "Move '{0}'."), Utilities::GetPlainEntityName(SourceEntity));
			}
		}
		return FResult(); // Successful test call.
	}

	if (bWouldReparent && !SceneGraphAPI::AddEntity(TargetEntity, SourceEntity))
	{
		if (OutDescription)
		{
			*OutDescription = bIsWorldRootTarget
				? FText::Format(LOCTEXT("MoveToWorldRootFailed", "Moving '{0}' to world root failed."),
					Utilities::GetPlainEntityName(SourceEntity))
				: FText::Format(LOCTEXT("UnspecifiedError", "Reparenting '{0}' to '{1}' failed."),
					Utilities::GetPlainEntityName(SourceEntity), Utilities::GetPlainEntityName(TargetEntity));
		}
		return {};
	}
	
	if (TransformColumn)
	{
		if (verse::transform_component* Component = UE::SceneGraphAPI::GetOrCreateComponentByType<verse::transform_component>(SourceEntity))
		{
			bool bInteractive = Storage.HasColumns<FDropPreviewTag>(InputRow)
				// We do an ensure here because preview update operations currently don't involve a reparent, so if this triggers,
				//  either there is a bug, or there is another legitimate path through this op that touches previews aside from 
				//  drop item drags, and we need to make sure that the interactive update is safe for it in a non-reparent case.
				&& ensure(!bWouldReparent);

			if (const FDropRelativeTransformColumn* AuthoredTransform = Storage.GetColumn<FDropRelativeTransformColumn>(SourceRow))
			{
				Utilities::PlaceEntityAtDropTransform(SourceEntity, AuthoredTransform->Value, TransformColumn->Value, bInteractive);
			}
			else
			{
				// An existing entity's rotation and scale are its own, not authored defaults to tilt or reset, so a move only relocates it.
				FTransform NewGlobalTransform = Component->GetGlobalFTransform();
				if (!NewGlobalTransform.GetTranslation().Equals(TransformColumn->Value.GetTranslation()))
				{
					NewGlobalTransform.SetTranslation(TransformColumn->Value.GetTranslation());
					UE::SceneGraphAPI::SetGlobalTransformOnComponent(Component, NewGlobalTransform, ETransformElements::Translation, bInteractive);
				}
			}
		}
	}

	FResult Result;
	Result.Changed.Add(SourceRow);
	return Result;
}

static bool Test(ICoreProvider& Storage, RowHandle InputRow)
{
	return ReparentEntity(Storage, InputRow, false).IsSet();
}

static TOptional<FResult> Apply(ICoreProvider& Storage, RowHandle InputRow)
{
	return ReparentEntity(Storage, InputRow, true);
}
}
	
void RegisterReparentEntity(ICoreProvider& Storage)
{
	if (UDropOperationSystem* DropOperations = Storage.FindFactory<UDropOperationSystem>())
	{
		const RowHandle OperationRow = DropOperations->AddOperation(
			FName("ReparentEntity"),
			ReparentEntity_Private::Apply,
			ReparentEntity_Private::Test,
			ReparentEntity_Private::Probe
		);
		if (Storage.IsRowAvailable(OperationRow))
		{
			Storage.AddColumn<FMutatorTag>(OperationRow);
		}
	}	
}
    
}

#undef LOCTEXT_NAMESPACE
