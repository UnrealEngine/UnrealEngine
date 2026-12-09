// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Operations/DragAndDrop/RegisterDropOperations.h"

#include "Operations/DragAndDrop/AssetUtilities.h"
#include "Components/AssetComponentHelpers.h"
#include "DragAndDrop/DropOperationInput.h"
#include "DragAndDrop/DropOperationSystem.h"
#include "Entity.h"
#include "Editor.h"
#include "Subsystems/PlacementSubsystem.h"
#include "EntityTypedElementSupport.h"
#include "Operations/DragAndDrop/EntityUtilities.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "TedsAssetDataColumns.h"
#include "TedsOperationInput.h"

#define LOCTEXT_NAMESPACE "DragAndDrop_PlaceComponentAsset"

namespace UE::Editor::DataStorage::Operations
{

namespace PlaceComponentAsset_Private
{

static TSubclassOf<verse::component> LoadComponentClassFromAssetData(const FAssetData* AssetData)
{
	return (AssetData && AssetData->IsValid()) ? FAssetComponentHelpers::FindAssetComponentChildClassForAssetData(*AssetData) : nullptr;
}
	
static bool Probe(const ICoreProvider& Storage, RowHandle InputRow)
{
	// Just test that the source is a component asset.
	RowHandle SourceRow = Utilities::GetSourceRow(Storage, InputRow);
	const FAssetClassColumn* Column = Storage.GetColumn<const FAssetClassColumn>(SourceRow);
	return Column && FAssetComponentHelpers::IsAssetComponentAssetClassPath(Column->ClassPath);
}
	
static TOptional<FResult> PlaceComponentAsset(ICoreProvider& Storage, RowHandle InputRow, bool bApply, bool bPreview)
{
	FText* OutDescription = Utilities::GetDescriptionPtr(Storage, InputRow);
	if (!Utilities::IsValidEntityInput(Storage, InputRow, OutDescription))
	{
		return {};
	}

	const FAssetData* AssetData = Utilities::GetSourceAssetData(Storage, InputRow);
	TSubclassOf<verse::component> ComponentClass = LoadComponentClassFromAssetData(AssetData);
	if (!ComponentClass)
	{
		// No entity path for this asset here (e.g. a mount without Scene Graph): let a placement restriction explain why.
		const UPlacementSubsystem* PlacementSubsystem = GEditor ? GEditor->GetEditorSubsystem<UPlacementSubsystem>() : nullptr;
		if (OutDescription && AssetData && PlacementSubsystem)
		{
			PlacementSubsystem->PassesPlacementRestrictions(*AssetData, nullptr, OutDescription);
		}
		return {};
	}

	verse::entity* TargetEntity = Utilities::GetTargetEntityWithAssetValidation(Storage, InputRow, *AssetData, OutDescription);
	if (!TargetEntity)
	{
		return {};
	}

	if (!SceneGraphUtil::CanParentInstance(TargetEntity, verse::entity::StaticClass(), OutDescription))
	{
		return {};
	}

	if (!bApply)
	{
		if (OutDescription)
		{
			*OutDescription = FText::Format(LOCTEXT("Description", "Place '{0}' as Entity with Component."), UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(*ComponentClass));
		}
		return FResult(); // Successful test call.
	}

	Utilities::FCreateEntityParams Params(TargetEntity);
	Params.EntityName = FName(ComponentClass->GetDisplayNameText().ToString());
	
	Utilities::ParseCreateEntityParams(Params, Storage, InputRow);
	Utilities::FCreateEntityResult ResultPair = Utilities::CreateEntity(Storage, Params);

	if (!SceneGraphAPI::CreateComponent(ResultPair.Entity, ComponentClass))
	{
		verse::entity* Parent = ResultPair.Entity->GetParentNative();
		checkf(Parent != nullptr, TEXT("Expected entity to be parented!"));
		bool bResult = SceneGraphAPI::RemoveOwnedEntity(Parent, ResultPair.Entity);
		checkf(bResult, TEXT("Expected entity to be removed successful!")); (void)bResult;
		if (OutDescription)
		{
			*OutDescription = FText::Format(LOCTEXT("ComponentCreationFailed", "Creation of component '{0}' failed."),
				UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(*ComponentClass));
		}
		return {};
	}

	FTypedElementHandle EntityElementHandle = EntityTypedElementSupport::AcquireTypedElementHandle(ResultPair.Entity, true);
	Storage.AddColumn(InputRow, FDropTypedElementResultColumn{ .Elements = { MoveTemp(EntityElementHandle) } });
	
	FResult Result;
	Result.Created.Add(ResultPair.Row);
	return Result;
}

static bool Test(ICoreProvider& Storage, RowHandle InputRow)
{
	return PlaceComponentAsset(Storage, InputRow, false, false).IsSet();
}

static TOptional<FResult> Apply(ICoreProvider& Storage, RowHandle InputRow)
{
	return PlaceComponentAsset(Storage, InputRow, true, false);
}
	
}
	
void RegisterPlaceComponentAsset(ICoreProvider& Storage)
{
	if (UDropOperationSystem* DropOperations = Storage.FindFactory<UDropOperationSystem>())
	{
		const RowHandle OperationRow = DropOperations->AddOperation(
			FName("PlaceEntityFromComponentAsset"),
			PlaceComponentAsset_Private::Apply,
			PlaceComponentAsset_Private::Test,
			PlaceComponentAsset_Private::Probe
		);
		if (Storage.IsRowAvailable(OperationRow))
		{
			Storage.AddColumn<FConstructorTag>(OperationRow);
		}
	}
}
	
}

#undef LOCTEXT_NAMESPACE
