// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Operations/DragAndDrop/RegisterDropOperations.h"

#include "AssetRegistry/AssetData.h"
#include "ClassAccess/ClassAccessValidator.h"
#include "Operations/DragAndDrop/AssetUtilities.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DragAndDrop/DropOperationInput.h"
#include "DragAndDrop/DropOperationSystem.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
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
	using namespace UE::EntityEditor;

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

	// Gate construct access against the scope the new entity actually lands in (e.g. level's level_root or a prefab's root entity)
	const FClassAccessValidator ClassValidator = FClassAccessValidator::ForEditingScope(Scope::GetCurrentScope(), TargetEntity)
		.WithAssetReferenceValidator(FAssetReferenceValidator::ForEntity(TargetEntity));
	const TValueOrError<FClassAccessDecision, UE::UnifiedError::FError> ClassAccess = ClassValidator.GetClassAccess(EntityClass.Get(), EClassAccessVerb::Construct);
	if (ClassAccess.HasError() || !ClassAccess.GetValue().IsAllowed())
	{
		if (OutDescription)
		{
			*OutDescription = FText::Format(LOCTEXT("ConstructAccessDenied", "Cannot place '{0}' here: {1}"), EntityClass->GetDisplayNameText(), ClassValidator.DescribeDenial(ClassAccess));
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
