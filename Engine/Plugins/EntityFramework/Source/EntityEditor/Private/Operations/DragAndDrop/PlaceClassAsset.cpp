// Copyright Epic Games, Inc. All Rights Reserved.

#include "Operations/DragAndDrop/RegisterDropOperations.h"

#include "AssetRegistry/AssetData.h"
#include "Operations/DragAndDrop/AssetUtilities.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DragAndDrop/DropOperationInput.h"
#include "DragAndDrop/DropOperationSystem.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "IVerseAccessSpecifierProvider.h"
#include "Operations/DragAndDrop/EntityUtilities.h"
#include "SceneGraphEditorUtil.h"
#include "TedsOperationInput.h"

#define LOCTEXT_NAMESPACE "DragAndDrop_PlaceClassAsset"

namespace UE::Editor::DataStorage::Operations
{

namespace PlaceClassAsset_Private
{
	
static TSubclassOf<verse::entity> LoadEntityClassFromClassAsset(const FAssetData* AssetData)
{
	return (AssetData && AssetData->IsValid()) ? Cast<UClass>(AssetData->GetAsset()) : nullptr;
}

static bool Probe(const ICoreProvider& Storage, RowHandle InputRow)
{
	const UClass* AssetClass = Utilities::GetSourceAssetClass(Storage, InputRow);
	if (AssetClass && AssetClass->IsChildOf<UClass>())
	{
		const FAssetData* AssetData = Utilities::GetSourceAssetData(Storage, InputRow);
		// This loads the asset! Unfortunately, there is no way to identify the contained class without loading.
		return LoadEntityClassFromClassAsset(AssetData) != nullptr;
	}
	return false;
}

static TOptional<FResult> PlaceClassAsset(ICoreProvider& Storage, RowHandle InputRow, bool bApply, bool bPreview)
{
	FText* OutDescription = Utilities::GetDescriptionPtr(Storage, InputRow);
	if (!Utilities::IsValidEntityInput(Storage, InputRow, OutDescription))
	{
		return {};
	}

	const FAssetData* AssetData = Utilities::GetSourceAssetData(Storage, InputRow);
	TSubclassOf<verse::entity> EntityClass = LoadEntityClassFromClassAsset(AssetData);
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

	// Gate construct access against the scope the new entity actually lands in; escalating from the
	// target row resolves the Edit In Place scope when the target is part of an edited prefab subtree.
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
	Utilities::FCreateEntityResult ResultPair = Utilities::CreateEntity(Storage, Params);

	FTypedElementHandle EntityElementHandle = EntityTypedElementSupport::AcquireTypedElementHandle(ResultPair.Entity, true);
	Storage.AddColumn(InputRow, FDropTypedElementResultColumn{ .Elements = { MoveTemp(EntityElementHandle) } });
	
	FResult Result;
	Result.Created.Add(ResultPair.Row);
	return Result;
}

static bool Test(ICoreProvider& Storage, RowHandle InputRow)
{
	return PlaceClassAsset(Storage, InputRow, false, false).IsSet();
}

static TOptional<FResult> Apply(ICoreProvider& Storage, RowHandle InputRow)
{
	return PlaceClassAsset(Storage, InputRow, true, false);
}
	
}
	
void RegisterPlaceClassAsset(ICoreProvider& Storage)
{
	if (UDropOperationSystem* DropOperations = Storage.FindFactory<UDropOperationSystem>())
	{
		const RowHandle OperationRow = DropOperations->AddOperation(
			FName("PlaceEntityFromClassAsset"),
			PlaceClassAsset_Private::Apply,
			PlaceClassAsset_Private::Test,
			PlaceClassAsset_Private::Probe
		);
		if (Storage.IsRowAvailable(OperationRow))
		{
			Storage.AddColumn<FConstructorTag>(OperationRow);
		}
	}
}
	
}

#undef LOCTEXT_NAMESPACE
