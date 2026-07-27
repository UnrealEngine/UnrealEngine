// Copyright Epic Games, Inc. All Rights Reserved.

#include "Operations/DragAndDrop/RegisterDropOperations.h"

#include "AssetRegistry/AssetData.h"
#include "Operations/DragAndDrop/AssetUtilities.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DragAndDrop/DropOperationInput.h"
#include "DragAndDrop/DropOperationSystem.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "EntityTypedElementSupport.h"
#include "IVerseAccessSpecifierProvider.h"
#include "Operations/DragAndDrop/EntityUtilities.h"
#include "SceneGraphEditorUtil.h"
#include "TedsOperationInput.h"
#include "EntityNameHelpers.h"

#define LOCTEXT_NAMESPACE "DragAndDrop_PlacePrefabAsset"

namespace UE::Editor::DataStorage::Operations
{

namespace PlacePrefabAsset_Private
{
	
static TSubclassOf<verse::entity> LoadEntityClassFromPrefabAsset(const FAssetData* AssetData)
{
	if (AssetData && AssetData->IsValid())
	{
		if (const UEntityPrefab* EntityPrefab = Cast<UEntityPrefab>(AssetData->GetAsset()))
		{
			return EntityPrefab->GeneratedClass.Get();
		}
	}
	return nullptr;
}

static bool Probe(const ICoreProvider& Storage, RowHandle InputRow)
{
	// Just test that the source is an entity prefab asset.
	const UClass* AssetClass = Utilities::GetSourceAssetClass(Storage, InputRow);
	return AssetClass && AssetClass->IsChildOf<UEntityPrefab>();
}
	
static TOptional<FResult> PlacePrefabAsset(ICoreProvider& Storage, RowHandle InputRow, bool bApply, bool bPreview)
{
	FText* OutDescription = Utilities::GetDescriptionPtr(Storage, InputRow);
	if (!Utilities::IsValidEntityInput(Storage, InputRow, OutDescription))
	{
		return {};
	}

	const FAssetData* AssetData = Utilities::GetSourceAssetData(Storage, InputRow);
	TSubclassOf<verse::entity> EntityClass = LoadEntityClassFromPrefabAsset(AssetData);
	if (!EntityClass)
	{
		return {};
	}

	verse::entity* TargetEntity = Utilities::GetTargetEntityWithAssetValidation(Storage, InputRow, *AssetData, OutDescription);
	if (!TargetEntity)
	{
		return {};
	}

	if (!SceneGraphUtil::CanParentInstance(TargetEntity, EntityClass, OutDescription))
	{
		return {};
	}

	// Gate construct access against the scope the new entity actually lands in.
	// During Edit In Place the target entity is part of the prefab subtree, whose rows carry FEditInPlaceTag, 
	// so escalating from the target row resolves the prefab's editing scope instead of the default level scope
	const RowHandle EditingScopeRow = Scope::GetCurrentScope();
	const RowHandle TargetEntityRow = Storage.LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKey(TargetEntity));
	const RowHandle ScopeVerseRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(Storage, EditingScopeRow, TargetEntityRow);

	if (!UE::SceneGraphEditorUtil::CanConstructClassFromScope(Storage, ScopeVerseRow, EntityClass.Get(), EAccessResult::Full))
	{
		if (OutDescription)
		{
			const FString ScopePath = UE::SceneGraphEditorUtil::ResolveEditingScopeVersePath(Storage, EditingScopeRow, TargetEntityRow);
			*OutDescription = FText::Format(LOCTEXT("ConstructAccessDenied", "Cannot place '{0}' here: its Verse construct access does not allow it in scope '{1}'."), EntityClass->GetDisplayNameText(), FText::FromString(ScopePath));
		}
		return {};
	}

	if (!bApply)
	{
		if (OutDescription)
		{
			*OutDescription = FText::Format(LOCTEXT("Description", "Place '{0}' as Entity."), UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(EntityClass));
		}
		return FResult(); // Successful test call.
	}

	Utilities::FCreateEntityParams Params(TargetEntity, EntityClass);
	Utilities::ParseCreateEntityParams(Params, Storage, InputRow);
	if (!Params.bPreview)
	{
		FName DuplicateIncrementedName = UE::EntityNameHelpers::MakeIncrementedEntityName(Params.ParentEntity, Params.EntityName.ToString());
		Params.SetEntityName(DuplicateIncrementedName);
	}
	Utilities::FCreateEntityResult ResultPair = Utilities::CreateEntity(Storage, Params);

	FTypedElementHandle EntityElementHandle = EntityTypedElementSupport::AcquireTypedElementHandle(ResultPair.Entity, true);
	Storage.AddColumn(InputRow, FDropTypedElementResultColumn{ .Elements = { MoveTemp(EntityElementHandle) } });
	
	FResult Result;
	Result.Created.Add(ResultPair.Row);
	return Result;
}

static bool Test(ICoreProvider& Storage, RowHandle InputRow)
{
	return PlacePrefabAsset(Storage, InputRow, false, false).IsSet();
}

static TOptional<FResult> Apply(ICoreProvider& Storage, RowHandle InputRow)
{
	return PlacePrefabAsset(Storage, InputRow, true, false);
}
	
}
	
void RegisterPlacePrefabAsset(ICoreProvider& Storage)
{
	if (UDropOperationSystem* DropOperations = Storage.FindFactory<UDropOperationSystem>())
	{
		const RowHandle OperationRow = DropOperations->AddOperation(
			FName("PlaceEntityFromPrefabAsset"),
			PlacePrefabAsset_Private::Apply,
			PlacePrefabAsset_Private::Test,
			PlacePrefabAsset_Private::Probe
		);
		if (Storage.IsRowAvailable(OperationRow))
		{
			Storage.AddColumn<FConstructorTag>(OperationRow);
		}
	}
}
	
}

#undef LOCTEXT_NAMESPACE
