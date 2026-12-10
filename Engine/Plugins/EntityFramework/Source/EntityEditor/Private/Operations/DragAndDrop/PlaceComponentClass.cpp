// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Operations/DragAndDrop/RegisterDropOperations.h"

#include "Operations/DragAndDrop/ComponentEditUtilities.h"

#include "AssetRegistry/AssetData.h"
#include "ClassAccess/ClassAccessValidator.h"
#include "Component.h"
#include "DataStorage/Features.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DragAndDrop/DropOperationInput.h"
#include "DragAndDrop/DropOperationSystem.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "LevelEntity.h"
#include "Operations/DragAndDrop/AssetUtilities.h"
#include "Operations/DragAndDrop/EntityUtilities.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "TedsOperationInput.h"

#define LOCTEXT_NAMESPACE "DragAndDrop_PlaceComponentClass"

namespace UE::Editor::DataStorage::Operations
{
namespace PlaceComponentClass_Private
{
	using namespace UE::EntityEditor::ComponentEdit;

	/** Component classes come as class asset data, such as from a content source palette, reflected assets' classes included. */
	static TSubclassOf<verse::component> GetComponentClass(const ICoreProvider& Storage, RowHandle InputRow, bool bLoad = true)
	{
		const UClass* AssetClass = Utilities::GetSourceAssetClass(Storage, InputRow);
		if (!AssetClass || !AssetClass->IsChildOf<UClass>())
		{
			return nullptr;
		}
		const FAssetData* AssetData = Utilities::GetSourceAssetData(Storage, InputRow);
		UClass* Class = (AssetData && AssetData->IsValid()) ? Cast<UClass>(bLoad ? AssetData->GetAsset() : AssetData->FastGetAsset(/*bLoad*/ false)) : nullptr;
		if (!Class
			|| !Class->IsChildOf(verse::component::StaticClass())
			|| Class->HasAnyClassFlags(CLASS_Abstract))
		{
			return nullptr;
		}
		return Class;
	}

	static bool Probe(const ICoreProvider& Storage, RowHandle InputRow)
	{
		// Probe runs on every drag hover: a dragged component class is already loaded, so don't load here.
		return GetComponentClass(Storage, InputRow, /*bLoad*/ false) != nullptr;
	}

	static TOptional<FResult> PlaceComponentClass(ICoreProvider& Storage, RowHandle InputRow, bool bApply)
	{
		using namespace UE::EntityEditor;

		FText* OutDescription = Utilities::GetDescriptionPtr(Storage, InputRow);
		if (!Utilities::IsValidEntityInput(Storage, InputRow, OutDescription))
		{
			return {};
		}

		const TSubclassOf<verse::component> ComponentClass = GetComponentClass(Storage, InputRow);
		const FAssetData* AssetData = Utilities::GetSourceAssetData(Storage, InputRow);
		if (!ComponentClass || !AssetData)
		{
			return {};
		}

		verse::entity* TargetEntity = Utilities::GetTargetEntityWithAssetValidation(Storage, InputRow, *AssetData, OutDescription);
		if (!TargetEntity)
		{
			return {};
		}

		const FText ComponentName = SceneGraphEditorUtil::GetVerseClassDisplayNameText(*ComponentClass);

		Utilities::FCreateEntityParams Params(TargetEntity);
		// Named after the component without its suffix, so the new entity doesn't read as a component in the outliner.
		FString EntityName = ComponentName.ToString();
		EntityName.RemoveFromEnd(TEXT("_component"));
		Params.EntityName = FName(EntityName.IsEmpty() ? ComponentName.ToString() : EntityName);
		Utilities::ParseCreateEntityParams(Params, Storage, InputRow);

		// A viewport drop carries a transform and places a new entity. A drop on an outliner row adds to that entity. The level entity is
		// never given components this way
		verse::entity* AddTarget = Params.DropTransform.IsSet() ? nullptr : TargetEntity;

		if (AddTarget && !AddTarget->IsA<verse::level_entity>())
		{
			// A preview pass must not change the entity, so adding shows no preview.
			if (!bApply || Utilities::HasDropPreviewTag(Storage, InputRow))
			{
				return CanAddOrReplaceComponent(AddTarget, ComponentClass, OutDescription) ? TOptional<FResult>(FResult()) : TOptional<FResult>();
			}
			if (!AddOrReplaceComponent(AddTarget, ComponentClass, OutDescription))
			{
				return {};
			}

			RefreshEntitySelection(AddTarget);
			FTypedElementHandle EntityElementHandle = EntityTypedElementSupport::AcquireTypedElementHandle(AddTarget, true);
			Storage.AddColumn(InputRow, FDropTypedElementResultColumn{ .Elements = { MoveTemp(EntityElementHandle) } });

			FResult Result;
			const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
			Result.Changed.Add(Compatibility ? Compatibility->FindRowWithCompatibleObject(AddTarget) : Utilities::GetDropTargetRow(Storage, InputRow));
			return Result;
		}

		// The add path checks access in CanAddOrReplaceComponent.
		const FClassAccessValidator ClassValidator = FClassAccessValidator::ForEditingScope(Scope::GetCurrentScope(), TargetEntity)
			.WithAssetReferenceValidator(FAssetReferenceValidator::ForEntity(TargetEntity));
		const TValueOrError<FClassAccessDecision, UE::UnifiedError::FError> ClassAccess = ClassValidator.GetClassAccess(ComponentClass.Get(), EClassAccessVerb::Construct);
		if (ClassAccess.HasError() || !ClassAccess.GetValue().IsAllowed())
		{
			if (OutDescription)
			{
				*OutDescription = FText::Format(LOCTEXT("ConstructAccessDenied", "Cannot place '{0}' here: {1}"),
					SceneGraphEditorUtil::GetVerseClassDisplayNameText(*ComponentClass), ClassValidator.DescribeDenial(ClassAccess));
			}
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
				*OutDescription = FText::Format(LOCTEXT("PlaceDescription", "Place '{0}' as Entity with Component."), ComponentName);
			}
			return FResult();
		}

		Utilities::FCreateEntityResult ResultPair = Utilities::CreateEntity(Storage, Params);
		// A new entity placed at a transform already has a transform_component.
		const TSubclassOf<verse::component> KeyType = verse::component::GetComponentKeyType(ComponentClass);
		const verse::component* InSlot = ResultPair.Entity->GetComponentByType(KeyType ? KeyType : ComponentClass);
		const bool bAlreadyHas = InSlot && InSlot->GetClass() == ComponentClass.Get();
		if (!bAlreadyHas && !SceneGraphAPI::CreateComponent(ResultPair.Entity, ComponentClass))
		{
			verse::entity* Parent = ResultPair.Entity->GetParentNative();
			checkf(Parent != nullptr, TEXT("Expected entity to be parented!"));
			const bool bRemoved = SceneGraphAPI::RemoveOwnedEntity(Parent, ResultPair.Entity);
			checkf(bRemoved, TEXT("Expected entity to be removed successfully!")); (void)bRemoved;
			if (OutDescription)
			{
				*OutDescription = FText::Format(LOCTEXT("ComponentCreationFailed", "Creation of component '{0}' failed."), ComponentName);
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
		return PlaceComponentClass(Storage, InputRow, false).IsSet();
	}

	static TOptional<FResult> Apply(ICoreProvider& Storage, RowHandle InputRow)
	{
		return PlaceComponentClass(Storage, InputRow, true);
	}
}

void RegisterPlaceComponentClass(ICoreProvider& Storage)
{
	if (UDropOperationSystem* DropOperations = Storage.FindFactory<UDropOperationSystem>())
	{
		const RowHandle OperationRow = DropOperations->AddOperation(FName("PlaceComponentClass"),
			PlaceComponentClass_Private::Apply, PlaceComponentClass_Private::Test, PlaceComponentClass_Private::Probe);
		if (Storage.IsRowAvailable(OperationRow))
		{
			Storage.AddColumn<FConstructorTag>(OperationRow);
		}
	}
}

}

#undef LOCTEXT_NAMESPACE
