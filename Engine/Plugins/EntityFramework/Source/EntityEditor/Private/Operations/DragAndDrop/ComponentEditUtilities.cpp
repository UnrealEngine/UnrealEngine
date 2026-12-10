// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Operations/DragAndDrop/ComponentEditUtilities.h"

#include "AssetRegistry/AssetData.h"
#include "ClassAccess/ClassAccessValidator.h"
#include "DataStorage/Features.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DataStorage/Scope/EditorDataScopeColumns.h" // FEditorModeToolsScope
#include "Editor.h"
#include "EditorModeManager.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Engine/Selection.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "LevelEntity.h"
#include "LevelUtils.h"
#include "Operations/DragAndDrop/EntityUtilities.h"
#include "Prefabs/EntityPrefabEditorMode.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "TedsAssetDataColumns.h"
#include "UObject/UObjectIterator.h"

#define LOCTEXT_NAMESPACE "EntityEditor_ComponentEdit"

namespace UE::EntityEditor::ComponentEdit
{
	namespace ComponentEditLocals
	{
		/** The access rules of the scope that Entity is edited in: the current scope unless EditingScopeRow names one */
		static TSharedRef<const FClassAccessValidator> MakeEntityAccessValidator(verse::entity* Entity, FTedsRowHandle EditingScopeRow)
		{
			const FTedsRowHandle CheckedScopeRow = EditingScopeRow != FTedsRowHandle{} ? EditingScopeRow : UE::Editor::DataStorage::Scope::GetCurrentScope();
			return MakeShared<FClassAccessValidator>(
				FClassAccessValidator::ForEditingScope(CheckedScopeRow, Entity)
					.WithAssetReferenceValidator(FAssetReferenceValidator::ForEntity(Entity)));
		}

		/** The entity's name for messages; a prefab's root is its class default object, so it goes by the prefab's name. */
		static FText GetEntityNameForMessage(TNotNull<const verse::entity*> Entity)
		{
			if (Entity->HasAnyFlags(RF_ClassDefaultObject))
			{
				FString Name = Entity->GetClass()->GetName();
				Name.RemoveFromEnd(TEXT("_C"), ESearchCase::CaseSensitive);
				return FText::FromString(MoveTemp(Name));
			}
			return UE::Editor::DataStorage::Operations::Utilities::GetPlainEntityName(Entity);
		}

		/** CanAddOrReplaceComponent, also returning the component it would replace. */
		static bool CanAddOrReplaceComponentImpl(TNotNull<verse::entity*> Target, TSubclassOf<verse::component> ComponentClass,
			FText* OutReason, verse::component** OutReplaced, FTedsRowHandle EditingScopeRow)
		{
			if (!ComponentClass || ComponentClass->HasAnyClassFlags(CLASS_Abstract))
			{
				return false;
			}
			const FText ComponentName = SceneGraphEditorUtil::GetVerseClassDisplayNameText(*ComponentClass);
			const FText EntityName = GetEntityNameForMessage(Target);
			if (Target->IsA<verse::level_entity>())
			{
				if (OutReason)
				{
					*OutReason = LOCTEXT("AddComponent_LevelEntity", "Components can't be added to the level entity.");
				}
				return false;
			}
			// Templates are exempt, as for selection: a prefab edited in place keeps working if its level is locked afterwards.
			if (ULevel* Level = Target->GetLevel(); Level && !Target->IsTemplate() && FLevelUtils::IsLevelLocked(Level))
			{
				if (OutReason)
				{
					*OutReason = FText::Format(LOCTEXT("AddComponent_LevelLocked", "'{0}' is in a locked level."), EntityName);
				}
				return false;
			}
			if (!UEntityPrefabEditorMode::IsValidEditInPlaceDropTarget(Target))
			{
				if (OutReason)
				{
					*OutReason = FText::Format(LOCTEXT("AddComponent_OutsideEditedPrefab", "'{0}' isn't part of the prefab being edited."), EntityName);
				}
				return false;
			}

			const TSharedRef<const UE::EntityEditor::FClassAccessValidator> AccessValidator = MakeEntityAccessValidator(Target, EditingScopeRow);
			const TValueOrError<UE::EntityEditor::FClassAccessDecision, UE::UnifiedError::FError> Access = AccessValidator->GetClassAccess(ComponentClass.Get(), UE::EntityEditor::EClassAccessVerb::Construct);
			if (Access.HasError() || !Access.GetValue().IsAllowed())
			{
				if (OutReason)
				{
					*OutReason = FText::Format(LOCTEXT("AddComponent_AccessDenied", "Cannot place '{0}' here: {1}"), ComponentName, AccessValidator->DescribeDenial(Access));
				}
				return false;
			}

			const TSubclassOf<verse::component> KeyType = verse::component::GetComponentKeyType(ComponentClass);
			const verse::component* InSlot = Target->GetComponentByType(KeyType ? KeyType : ComponentClass);
			if (InSlot && InSlot->GetClass() == ComponentClass.Get())
			{
				if (OutReason)
				{
					*OutReason = FText::Format(LOCTEXT("AddComponent_AlreadyHas", "'{0}' already has '{1}'."), EntityName, ComponentName);
				}
				return false;
			}
			verse::component* Existing = FindComponentToReplace(Target, ComponentClass);
			if (OutReason)
			{
				*OutReason = Existing
					? FText::Format(LOCTEXT("AddComponent_Replace", "Replaces '{0}' with '{1}' on '{2}'."), SceneGraphEditorUtil::GetVerseClassDisplayNameText(Existing->GetClass()), ComponentName, EntityName)
					: FText::Format(LOCTEXT("AddComponent_Add", "Add '{0}' to '{1}'."), ComponentName, EntityName);
			}
			if (OutReplaced)
			{
				*OutReplaced = Existing;
			}
			return true;
		}
	}

	verse::component* FindComponentToReplace(TNotNull<const verse::entity*> Target, TSubclassOf<verse::component> ComponentClass)
	{
		if (!ComponentClass)
		{
			return nullptr;
		}
		// Look up by slot so a spot light finds an existing rect light.
		const TSubclassOf<verse::component> KeyType = verse::component::GetComponentKeyType(ComponentClass);
		verse::component* Existing = Target->GetComponentByType(KeyType ? KeyType : ComponentClass);
		return Existing && Existing->GetClass() != ComponentClass.Get() ? Existing : nullptr;
	}

	bool CanAddOrReplaceComponent(TNotNull<verse::entity*> Target, TSubclassOf<verse::component> ComponentClass,
		FText* OutReason, FTedsRowHandle EditingScopeRow)
	{
		return ComponentEditLocals::CanAddOrReplaceComponentImpl(Target, ComponentClass, OutReason, nullptr, EditingScopeRow);
	}

	verse::component* AddOrReplaceComponent(TNotNull<verse::entity*> Target, TSubclassOf<verse::component> ComponentClass,
		FText* OutReason, FTedsRowHandle EditingScopeRow)
	{
		verse::component* Existing = nullptr;
		if (!ComponentEditLocals::CanAddOrReplaceComponentImpl(Target, ComponentClass, OutReason, &Existing, EditingScopeRow))
		{
			return nullptr;
		}
		// As in EntityDetails: the element outlives the component until GC, and the prefab viewport dereferences selected components when drawing.
		if (Existing)
		{
			if (const FTypedElementHandle ComponentHandle = EntityTypedElementSupport::AcquireTypedElementHandle(Existing, /*bAllowCreate*/ false))
			{
				const FTypedElementSelectionOptions SelectionOptions = FTypedElementSelectionOptions().SetAllowHidden(true).SetWarnIfLocked(false);
				for (TObjectIterator<UTypedElementSelectionSet> SelectionSetIt; SelectionSetIt; ++SelectionSetIt)
				{
					SelectionSetIt->DeselectElement(ComponentHandle, SelectionOptions);
				}
			}
		}
		if (Existing && !UE::SceneGraphAPI::DestroyComponent(Target, Existing))
		{
			if (OutReason)
			{
				*OutReason = FText::Format(LOCTEXT("AddComponent_ReplaceFailed", "Couldn't remove '{0}' from '{1}'."),
					SceneGraphEditorUtil::GetVerseClassDisplayNameText(Existing->GetClass()), ComponentEditLocals::GetEntityNameForMessage(Target));
			}
			return nullptr;
		}
		verse::component* Created = UE::SceneGraphAPI::CreateComponent(Target, ComponentClass);
		if (!Created && OutReason)
		{
			*OutReason = FText::Format(LOCTEXT("AddComponent_Failed", "Creation of component '{0}' failed."), SceneGraphEditorUtil::GetVerseClassDisplayNameText(*ComponentClass));
		}
		return Created;
	}

	void RefreshEntitySelection(TNotNull<verse::entity*> Entity, FTedsRowHandle EditingScopeRow)
	{
		using namespace UE::Editor::DataStorage;
		const RowHandle ScopeRow = EditingScopeRow != FTedsRowHandle{} ? RowHandle(EditingScopeRow) : Scope::GetCurrentScope();
		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		const FEditorModeToolsScope* ModeToolsScope = Storage && Storage->IsRowAvailable(ScopeRow) ? Storage->GetScopeData<FEditorModeToolsScope>(ScopeRow) : nullptr;
		const TSharedPtr<FEditorModeTools> ModeTools = ModeToolsScope ? ModeToolsScope->ModeTools.Pin() : nullptr;
		UTypedElementSelectionSet* SelectionSet = ModeTools ? ModeTools->GetEditorSelectionSet() : nullptr;
		// The level editor's scope row may carry no FEditorModeToolsScope; its selection is the editor's.
		if (!SelectionSet && GEditor && GEditor->GetSelectedActors())
		{
			SelectionSet = GEditor->GetSelectedActors()->GetElementSelectionSet();
		}
		const FTypedElementHandle Handle = EntityTypedElementSupport::AcquireTypedElementHandle(Entity, true);
		// The prefab editor's set records its selection in TEDS under its own name, so the checks must give it.
		const FName TedsName = SelectionSet ? SelectionSet->GetNameForTedsIntegration() : NAME_None;
		if (SelectionSet && Handle && SelectionSet->IsElementSelected(Handle, FTypedElementIsSelectedOptions().SetNameForTEDSIntegration(TedsName)))
		{
			// Details only rebuilds on a selection change, and pending changes that cancel out aren't one.
			const FTypedElementSelectionOptions Options = FTypedElementSelectionOptions().SetAllowHidden(true).SetNameForTEDSIntegration(TedsName);
			SelectionSet->DeselectElement(Handle, Options);
			SelectionSet->NotifyPendingChanges();
			SelectionSet->SelectElement(Handle, Options);
			SelectionSet->NotifyPendingChanges();
		}
	}

	FScopedClassAssetRow::FScopedClassAssetRow(const FAssetData& ClassAssetData)
	{
		using namespace UE::Editor::DataStorage;
		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		const FSoftObjectPath ClassPath = ClassAssetData.GetSoftObjectPath();
		if (!Storage || Storage->LookupMappedRow(UE::Editor::AssetData::MappingDomain, FMapKeyView(FMapKey(ClassPath))) != InvalidRowHandle)
		{
			return;
		}
		static const FName TableName(TEXT("EntityEditor_ClassAssetTable"));
		TableHandle Table = Storage->FindTable(TableName);
		if (Table == InvalidTableHandle)
		{
			Table = Storage->RegisterTable<FAssetDataColumn_Experimental, FAssetClassColumn>(TableName);
		}
		Row = Storage->AddRow(Table);
		Storage->AddColumn(Row, FAssetDataColumn_Experimental{ .AssetData = ClassAssetData });
		Storage->AddColumn(Row, FAssetClassColumn{ .ClassPath = ClassAssetData.AssetClassPath });
		Storage->MapRow(UE::Editor::AssetData::MappingDomain, FMapKey(ClassPath), Row);
		Path = ClassPath;
	}

	FScopedClassAssetRow::~FScopedClassAssetRow()
	{
		using namespace UE::Editor::DataStorage;
		ICoreProvider* Storage = Row != InvalidRowHandle ? GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName) : nullptr;
		if (Storage)
		{
			Storage->RemoveRowMapping(UE::Editor::AssetData::MappingDomain, FMapKeyView(FMapKey(Path)));
			Storage->BatchRemoveRows({ Row });
		}
	}
}

#undef LOCTEXT_NAMESPACE
