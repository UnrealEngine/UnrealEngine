// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityDragDrop.h"

#include "ClassAccess/ClassAccessValidator.h"
#include "Components/AssetComponentHelpers.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "DragAndDrop/ClassDragDropOp.h"
#include "Editor.h"
#include "Elements/Actor/ActorElementData.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "EntityProxyActor.h"
#include "EntityTypedElementSupport.h"
#include "Factories/AssetFactoryInterface.h"
#include "LevelEntity.h"
#include "MeshEntityComponent.h"
#include "SceneGraphEditorUtil.h"
#include "Subsystems/PlacementSubsystem.h"
#include "TransformEntityComponent.h"

#define LOCTEXT_NAMESPACE "EntityDragDrop"

namespace UE::Editor::Entity
{

enum class EDropQuery
{
	Test,
	Drop,
};

static bool AssetDataPassesFilter(TNotNull<const ULevel*> Target, const FAssetData& AssetData, FText* OutError)
{
	using namespace UE::EntityEditor;

	if (UWorld* World = Target->GetWorld())
	{
		const FAssetData WorldAssetData(World);
		const FAssetReferenceValidator AssetReferenceValidator = FAssetReferenceValidator::ForAsset(WorldAssetData);
		const TValueOrError<FClassAccessDecision, UE::UnifiedError::FError> Access = AssetReferenceValidator.GetAssetAccess(AssetData);
		const bool bAllowed = Access.HasValue() && Access.GetValue().IsAllowed();
		if (OutError != nullptr && !bAllowed)
		{
			*OutError = AssetReferenceValidator.DescribeDenial(Access);
		}
		return bAllowed;
	}
	if (OutError)
	{
		*OutError = LOCTEXT("DropAssetData_NoWorld", "Level not part of a world.");
	}
	return false;
}

static bool AssetDataPassesFilter(TNotNull<const verse::entity*> Target, const FAssetData& AssetData, FText* OutError)
{
	using namespace UE::EntityEditor;

	if (ULevel* Level = Target->GetLevel())
	{
		if (!Level->IsPersistentLevel()) // Target probably belongs to a prefab.
		{
			return AssetDataPassesFilter(TNotNull<ULevel*>(Level), AssetData, OutError);
		}

		const FAssetReferenceValidator AssetReferenceValidator = FAssetReferenceValidator::ForEntity(Target);
		const TValueOrError<FClassAccessDecision, UE::UnifiedError::FError> Access = AssetReferenceValidator.GetAssetAccess(AssetData);
		const bool bAllowed = Access.HasValue() && Access.GetValue().IsAllowed();
		if (OutError != nullptr && !bAllowed)
		{
			*OutError = AssetReferenceValidator.DescribeDenial(Access);
		}
		return bAllowed;
	}
	if (OutError)
	{
		*OutError = LOCTEXT("DropAssetData_NoLevel", "Entity not part of a level.");
	}
	return false;
}

/** Helper to execute Func for both entities and levels. */
template<typename TFunc>
static auto ExecuteEntityTransaction(TNotNull<verse::entity*> Target, TFunc&& Func)
{
	return Func(Target);
}

/** Helper to execute Func for both entities and levels. */
template<typename TFunc>
static auto ExecuteEntityTransaction(TNotNull<ULevel*> Target, TFunc&& Func)
{
	// Dropping on a level, so we need a level entity actor. But if the operation fails, we have to destroy it again.
	bool bCreatedActor = false;
	ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(Target);
	if (!LevelEntityActor)
	{
		LevelEntityActor = ALevelEntity::GetOrCreateLevelEntityActor(Target);
		bCreatedActor = true;
	}

	TNotNull<verse::entity*> Entity = LevelEntityActor->GetLevelEntity();
	auto Result = Func(Entity);
	if (!Result && bCreatedActor)
	{
		LevelEntityActor->Destroy();
	}
	return Result;
}
	
/** Returns the entity that is associated with the given element handle. */
static verse::entity* GetEntityFromElement(const FTypedElementHandle& ElementHandle)
{
	if (ElementHandle.IsSet())
	{
		if (EntityTypedElementSupport::IsEntityHandle(ElementHandle))
		{
			return EntityTypedElementSupport::GetEntity(ElementHandle);
		}

		// Checking for entities is not enough, as it might be an entity proxy actor.
		if (AActor* Actor = ActorElementDataUtil::GetActorFromHandle(ElementHandle, true))
		{
			if (AEntityProxyActor* Proxy = Cast<AEntityProxyActor>(Actor))
			{
				return Proxy->GetEntity();
			}
		}
	}
	return nullptr;
}

static FTypedElementHandle PlaceEntityClass(TNotNull<verse::entity*> Parent, TNotNull<TSubclassOf<verse::entity>> EntityClass, TNotNull<TScriptInterface<IAssetFactoryInterface>> Factory, FText* OutError)
{
	checkf(UE::SceneGraphUtil::CanParentInstance(Parent, EntityClass), TEXT("Expected valid prefab input."));
	
	FTypedElementHandle Result;
	{
		FAssetPlacementInfo Info;
		Info.AssetToPlace = { NotNullGet(EntityClass).Get() };
		Info.FactoryOverride = Factory;
		Info.PreferredLevel = Parent->GetLevel();
		const verse::transform_component* TransformComponent = Parent->GetComponentByType<const verse::transform_component>();
		Info.FinalizedTransform = TransformComponent ? TransformComponent->GetGlobalFTransform() : FTransform::Identity;

		FPlacementOptions Options;
		Options.bIsCreatingPreviewElements = false;

		UPlacementSubsystem* PlacementSubsystem = GEditor->GetEditorSubsystem<UPlacementSubsystem>();
		checkf(PlacementSubsystem != nullptr, TEXT("Expected placement subsystem to exist."));

		TArray<FTypedElementHandle> Elements = PlacementSubsystem->PlaceAsset(Info, Options);
		checkf(Elements.IsEmpty() || Elements.Num() == 1, TEXT("Expected none or one entity as result."));
		if (!Elements.IsEmpty())
		{
			Result = Elements.Top();
		}
	}

	verse::entity* Entity = GetEntityFromElement(Result);
	if (Entity)
	{
		if (Parent == Entity->GetParentNative() || UE::SceneGraphAPI::AddEntity(Parent, Entity))
		{
			return Result;
		}
		else if (OutError)
		{
			FText ClassName = FText::FromString(EntityClass->GetName());
			FText ParentName = FText::FromString(Parent->GetName());
			*OutError = FText::Format(LOCTEXT("PlaceEntityClass_AttachFailed", "Failed to attach new instance of '{0}' to '{1}'."), ClassName, ParentName);
		}
	}
	else if (OutError)
	{
		*OutError = FText::Format(LOCTEXT("PlaceEntityClass_PlacementFailed", "Failed to place entity class '{0}'."), FText::FromString(EntityClass->GetName()));
	}
	
	// Revert everything.
	if (Entity)
	{
		ensureMsgf(UE::SceneGraphAPI::RemoveOwnedEntity(Parent, Entity), TEXT("Expected entity to be removed."));
	}
	return {};
}

static FTypedElementHandle PlaceAssetComponentEntity(TNotNull<verse::entity*> Target, TNotNull<TSubclassOf<verse::component>> AssetComponentClass, FText* OutError)
{
	SceneGraphUtil::FCreateEntityParams EntityParams(Target);
	EntityParams.EntityName = FName(AssetComponentClass->GetDisplayNameText().ToString());
	TNotNull<verse::entity*> Entity = UE::SceneGraphUtil::CreateEntity(EntityParams);

	if (FTypedElementHandle Result = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, true))
	{
		if (verse::component* Component = UE::SceneGraphAPI::CreateComponent(Entity, AssetComponentClass))
		{
			return Result;
		}
	}
	
	ensureMsgf(UE::SceneGraphAPI::RemoveOwnedEntity(Target, Entity), TEXT("Expected entity to be removed."));
	if (OutError)
	{
		*OutError = FText::Format(LOCTEXT("PlaceAssetComponent_ComponentCreationFailed", "Failed creating asset component '{0}'."), FText::FromString(AssetComponentClass->GetName()));
	}
	return {};
}
	
template<EDropQuery Query, typename TTarget>
static TOptional<FTypedElementHandle> DropEntityClass(TNotNull<TTarget*> Target, TNotNull<TSubclassOf<verse::entity>> EntityClass, TScriptInterface<IAssetFactoryInterface> Factory, FText* OutError)
{
	if (!Factory)
	{
		if (UPlacementSubsystem* PlacementSubsystem = GEditor->GetEditorSubsystem<UPlacementSubsystem>())
		{
			Factory = PlacementSubsystem->FindAssetFactoryFromAssetData({ NotNullGet(EntityClass).Get() });
		}
	}
	else if (!Factory->CanPlaceElementsFromAssetData({ NotNullGet(EntityClass).Get() }))
	{
		Factory = nullptr;
	}

	if (!Factory || EntityClass->HasAnyClassFlags(CLASS_Abstract | CLASS_NotPlaceable))
	{
		if (OutError)
		{
			*OutError = LOCTEXT("DropEntityClass_NotPlaceable", "Entity class cannot be placed.");
		}
		return {};
	}
	
	if (!UE::SceneGraphUtil::CanParentInstance(Target, EntityClass, OutError))
	{
		return {};
	}
	
	static_assert(!(Query == EDropQuery::Drop && std::is_const_v<TTarget>));
	if constexpr (std::is_const_v<TTarget>)
	{
		return FTypedElementHandle();
	}
	else
	{
		return ExecuteEntityTransaction(Target, [EntityClass, Factory, OutError](TNotNull<verse::entity*> Entity)
			{
				return PlaceEntityClass(Entity, EntityClass, Factory, OutError);
			});
	}
}
	
template<EDropQuery Query, typename TTarget>
static TOptional<FTypedElementHandle> DropClass(TNotNull<TTarget*> Target, TNotNull<UClass*> Class, TScriptInterface<IAssetFactoryInterface> Factory, FText* OutError)
{
	if (TSubclassOf<verse::entity> EntityClass = Class)
	{
		return DropEntityClass<Query>(Target, EntityClass, Factory, OutError);
	}
	
	if (OutError)
	{
		*OutError = LOCTEXT("DropClass_Unsupported", "Unsupported class.");
	}
	return {};
}
	
template<EDropQuery Query, typename TTarget>
static TOptional<FTypedElementHandle> DropBlueprint(TNotNull<TTarget*> Target, TNotNull<const UBlueprint*> Blueprint, TScriptInterface<IAssetFactoryInterface> Factory, FText* OutError)
{
	UClass* Class = Blueprint->GeneratedClass;
	if (!Class)
	{
		if (OutError)
		{
			*OutError = LOCTEXT("DropBlueprint_NoClass", "Blueprint is invalid.");
		}
		return {};
	}
	
	return DropClass<Query>(Target, Class, Factory, OutError);
}
	
template<EDropQuery Query, typename TTarget>
static TOptional<FTypedElementHandle> DropAssetComponent(TNotNull<TTarget*> Target, const FAssetData& AssetData, FText* OutError)
{
	TSubclassOf<verse::component> AssetComponentClass = FAssetComponentHelpers::FindAssetComponentChildClassForAssetData(AssetData);
	if (AssetComponentClass == nullptr)
	{
		if (OutError)
		{
			*OutError = LOCTEXT("DropAssetComponent_NoClass", "No asset component class found.");
		}
		return {};
	}
	
	if (!UE::SceneGraphUtil::CanParentInstance(Target, verse::entity::StaticClass(), OutError))
	{
		return {};
	}
	
	static_assert(!(Query == EDropQuery::Drop && std::is_const_v<TTarget>));
	if constexpr (std::is_const_v<TTarget>)
	{
		return FTypedElementHandle();
	}	
	else
	{
		return ExecuteEntityTransaction(Target, [AssetComponentClass, OutError](TNotNull<verse::entity*> Entity)
			{
				return PlaceAssetComponentEntity(Entity, AssetComponentClass, OutError);
			});
	}
}

template<EDropQuery Query, typename TTarget>
static TOptional<FTypedElementHandle> DropAssetData(TNotNull<TTarget*> Target, const FAssetData& AssetData, TScriptInterface<IAssetFactoryInterface> Factory, FText* OutError)
{
	if (!AssetDataPassesFilter(Target, AssetData, OutError))
	{
		return {};
	}

	UObject* Asset = AssetData.GetAsset();
	if (!Asset)
	{
		if (OutError)
		{
			*OutError = LOCTEXT("DropAssetData_NoAsset", "Asset failed to load.");	
		}
		return {};
	}
	
	if (const UBlueprint* Blueprint = Cast<const UBlueprint>(Asset))
	{
		return DropBlueprint<Query>(Target, Blueprint, Factory, OutError);
	}
	else if (UClass* Class = Cast<UClass>(Asset))
	{
		return DropClass<Query>(Target, Class, Factory, OutError);
	}
	else if (FAssetComponentHelpers::IsAssetComponentAssetClassPath(AssetData.AssetClassPath))
	{
		return DropAssetComponent<Query>(Target, AssetData, OutError);
	}
	
	if (OutError)
	{
		*OutError = LOCTEXT("DropAssetData_Unsupported", "Unsupported asset data.");	
	}	
	return {};
}
	
template<EDropQuery Query, typename TTarget>
static TOptional<FDropResult> DropAssets(TNotNull<TTarget*> Target, const FAssetDragDropOp& Operation, FText* OutError)
{
	TOptional<FDropResult> Result;
	for (const FAssetData& AssetData : Operation.GetAssets())
	{
		if (TOptional<FTypedElementHandle> SingleResult = DropAssetData<Query>(Target, AssetData, Operation.GetAssetFactory(), OutError))
		{
			if (!Result)
			{
				Result = FDropResult();
			}
			Result->Elements.Emplace(*SingleResult);
		}
		
		if (Query == EDropQuery::Test && Result)
		{
			break;
		}
	}
	
	if (!Result && OutError && OutError->IsEmpty())
	{
		*OutError = LOCTEXT("DropAssets_Unsupported", "Unsupported drop operation.");	
	}
	return Result;
}

template<EDropQuery Query, typename TTarget>
static TOptional<FDropResult> DropClasses(TNotNull<TTarget*> Target, const FClassDragDropOp& Operation, FText* OutError)
{
	TOptional<FDropResult> Result;
	for (const TWeakObjectPtr<UClass>& Class : Operation.ClassesToDrop)
	{
		if (TStrongObjectPtr<UClass> ClassPin = Class.Pin())
		{
			if (TOptional<FTypedElementHandle> SingleResult = DropClass<Query>(Target, ClassPin.Get(), nullptr, OutError))
			{
				if (!Result)
				{
					Result = FDropResult();
				}
				Result->Elements.Emplace(*SingleResult);
			}
		
			if (Query == EDropQuery::Test && Result)
			{
				break;
			}
		}
	}
	
	if (!Result && OutError && OutError->IsEmpty())
	{
		*OutError = LOCTEXT("DropClasses_Unsupported", "Unsupported drop operation.");	
	}
	return Result;
}

template<EDropQuery Query, typename TTarget>
static TOptional<FDropResult> DropInternal(TNotNull<TTarget*> Target, const FDragDropOperation& Operation, FText* OutError)
{
	if (Operation.IsOfType<FAssetDragDropOp>())
	{
		return DropAssets<Query>(Target, static_cast<const FAssetDragDropOp&>(Operation), OutError);
	}
	else if (Operation.IsOfType<FClassDragDropOp>())
	{
		return DropClasses<Query>(Target, static_cast<const FClassDragDropOp&>(Operation), OutError);
	}
	
	if (OutError)
	{
		*OutError = LOCTEXT("Drop_Unsupported", "Unsupported drop operation.");	
	}
	return {};
}
	
bool CanDrop(TNotNull<const verse::entity*> Target, const FDragDropOperation& Operation, FText* OutError)
{
	return DropInternal<EDropQuery::Test>(Target, Operation, OutError).IsSet();
}

TOptional<FDropResult> Drop(TNotNull<verse::entity*> Target, const FDragDropOperation& Operation, FText* OutError)
{
	return DropInternal<EDropQuery::Drop>(Target, Operation, OutError);
}

bool CanDrop(TNotNull<const ULevel*> Target, const FDragDropOperation& Operation, FText* OutError)
{
	return DropInternal<EDropQuery::Test>(Target, Operation, OutError).IsSet();
}

TOptional<FDropResult> Drop(TNotNull<ULevel*> Target, const FDragDropOperation& Operation, FText* OutError)
{
	return DropInternal<EDropQuery::Drop>(Target, Operation, OutError);
}
	
}

#undef LOCTEXT_NAMESPACE
