// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Operations/DragAndDrop/EntityUtilities.h"

#include "Operations/DragAndDrop/AssetUtilities.h"
#include "Columns/EntityIdentificationColumns.h"
#include "DataStorage/Features.h"
#include "DragAndDrop/DropOperationInput.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Engine/Level.h"
#include "Entity.h"
#include "EntityNameHelpers.h"
#include "LevelEntity.h"
#include "SceneGraphUtil.h"
#include "TransformEntityComponent.h"

#define LOCTEXT_NAMESPACE "DragAndDrop_EntityUtilities"

namespace UE::Editor::DataStorage::Operations::Utilities
{

namespace EntityUtilities_Private
{
	
static verse::entity* GetEntityFromObject(TNotNull<UObject*> Object, FText* OutError)
{
	if (verse::entity* Entity = Cast<verse::entity>(Object))
	{
		return Entity;
	}
	else if (ULevel* Level = Cast<ULevel>(Object))
	{
		TNotNull<ALevelEntity*> LevelEntityActor = ALevelEntity::GetOrCreateLevelEntityActor(Level);
		return LevelEntityActor->GetLevelEntity();
	}
	
	if (OutError)
	{
		*OutError = LOCTEXT("TargetInvalid", "Target is not a valid entity.");
	}
	return nullptr;
}
	
}
	
bool IsValidEntityInput(const ICoreProvider& Storage, RowHandle InputRow, FText* OutDescription)
{
	if (!GetDropFolderPath(Storage, InputRow).IsNone())
	{
		if (OutDescription)
		{
			*OutDescription = LOCTEXT("NoFolderSupport", "Entities do not support Actor folders.");
		}
		return false;
	}
	return true;
}

verse::entity* GetEntityFromRow(const ICoreProvider& Storage, RowHandle Row)
{
	if (!Storage.HasColumns<FEntityTag>(Row))
	{
		return nullptr;
	}

	const FTypedElementUObjectColumn* Column = Storage.GetColumn<FTypedElementUObjectColumn>(Row);
	if (!Column)
	{
		return nullptr;
	}

	constexpr bool bEvenIfPendingKill = true;
	UObject* Object = Column->Object.Get(bEvenIfPendingKill);
	return CastChecked<verse::entity>(Object, ECastCheckedType::NullAllowed);
}

verse::entity* GetTargetEntity(const ICoreProvider& Storage, RowHandle InputRow, FText* OutError)
{
	UObject* Object = GetTargetObject(Storage, InputRow, OutError);
	return Object ? EntityUtilities_Private::GetEntityFromObject(Object, OutError) : nullptr;
}

verse::entity* GetTargetEntityWithAssetValidation(const ICoreProvider& Storage, RowHandle InputRow, const FAssetData& AssetData, FText* OutError)
{
	UObject* Object = GetTargetObjectWithAssetValidation(Storage, InputRow, AssetData, OutError);
	return Object ? EntityUtilities_Private::GetEntityFromObject(Object, OutError) : nullptr;
}

FText GetPlainEntityName(TNotNull<const verse::entity*> Entity)
{
	EntityNameHelpers::FUniversallyUniqueObjectNameResult Result;
	if (EntityNameHelpers::ParseUniversallyUniqueObjectName(Entity->GetFName(), &Result))
	{
		return FText::FromString(Result.PlainName.Left(Result.SuffixIndex));
	}
	return FText::FromName(Entity->GetFName());
}

void ParseCreateEntityParams(FCreateEntityParams& InOutParams, const ICoreProvider& Storage, RowHandle InputRow)
{
	if (const FDropNameColumn* Column = Storage.GetColumn<FDropNameColumn>(InputRow))
	{
		InOutParams.EntityName = Column->Value;
	}
	if (InOutParams.EntityName.IsNone())
	{
		FString Name = InOutParams.EntityType->GetName();
		Name.RemoveFromEnd("_C", ESearchCase::CaseSensitive);
		InOutParams.EntityName = FName(MoveTemp(Name));
	}

	if (const FDropTransformColumn* Column = Storage.GetColumn<FDropTransformColumn>(InputRow))
	{
		InOutParams.DropTransform = Column->Value;
	}

	if (Storage.HasColumns<FDropPreviewTag>(InputRow))
	{
		InOutParams.EntityName = FName(InOutParams.EntityName.ToString() + TEXT("_preview"));
		InOutParams.EntityFlags = RF_Transient;
		InOutParams.bPreview = true;
	}
}

FCreateEntityResult CreateEntity(ICoreProvider& Storage, const FCreateEntityParams& Params)
{
	// The drop is applied through the creation params so the transform is written before the entity is attached. Writing it
	// afterwards is a non-interactive edit on an initialized entity, which tears the whole subtree down and reinitializes it.
	SceneGraphUtil::FCreateEntityParams CreateParams = Params;
	FTransform AuthoredLocalTransform = FTransform::Identity;
	if (Params.DropTransform.IsSet())
	{
		if (const verse::transform_component* Component = Params.EntityType->GetDefaultObject<verse::entity>()->GetComponentByType<verse::transform_component>())
		{
			AuthoredLocalTransform = Component->GetLocalFTransform();
		}
		FTransform ParentGlobalTransform = FTransform::Identity;
		if (const verse::transform_component* ParentComponent = Params.ParentEntity ? Params.ParentEntity->GetComponentByType<verse::transform_component>() : nullptr)
		{
			ParentGlobalTransform = ParentComponent->GetGlobalFTransform();
		}
		// SceneGraphUtil::CreateEntity sets coordinates in the local system, while the drop transform is in global coordinates.
		const FTransform InitialLocalTransform = (AuthoredLocalTransform * *Params.DropTransform).GetRelativeTransform(ParentGlobalTransform);
		CreateParams.InitialTransform = InitialLocalTransform;
		CreateParams.TransformedElements = GetChangedTransformElements(AuthoredLocalTransform, InitialLocalTransform);
	}

	TNotNull<verse::entity*> NewEntity = SceneGraphUtil::CreateEntity(CreateParams);
	
	const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	checkf(Compatibility != nullptr, TEXT("Expected DataStorageCompatibility to exist."));
	RowHandle Row = Compatibility->FindRowWithCompatibleObject(NewEntity);
	checkf(Row != InvalidRowHandle, TEXT("Expected valid row handle for entity."));

	if (Params.bPreview)
	{
		Storage.AddColumn<FHideRowFromUITag>(Row);
		if (Params.DropTransform.IsSet())
		{
			Storage.AddColumn(Row, FDropRelativeTransformColumn{ .Value = AuthoredLocalTransform });
		}
	}

	return { NewEntity, Row };
}

void PlaceEntityAtDropTransform(TNotNull<verse::entity*> Entity, const FTransform& AuthoredLocalTransform, const FTransform& DropTransform, bool bInteractive)
{
	verse::transform_component* Component = SceneGraphAPI::GetOrCreateComponentByType<verse::transform_component>(Entity);
	if (!Component)
	{
		return;
	}

	const FTransform NewGlobalTransform = AuthoredLocalTransform * DropTransform;
	const ETransformElements TransformedElements = GetChangedTransformElements(Component->GetGlobalFTransform(), NewGlobalTransform);
	if (TransformedElements != ETransformElements::None)
	{
		SceneGraphAPI::SetGlobalTransformOnComponent(Component, NewGlobalTransform, TransformedElements, bInteractive);
	}
}

}

#undef LOCTEXT_NAMESPACE
