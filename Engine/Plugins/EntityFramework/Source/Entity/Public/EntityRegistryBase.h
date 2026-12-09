// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InterfaceInstance.h"
#include "Subsystems/WorldSubsystem.h"
#include "Templates/NonNullSubclassOf.h"
#include "VerseType.h"

#include "EntityRegistryBase.generated.h"

#define UE_API ENTITY_API

class AActor;
class UWorld;

namespace verse { class component; }
namespace verse { class entity; }
namespace verse { class scene_event; }


class IEntityRegistryQueryHelper
{
public:
	virtual ~IEntityRegistryQueryHelper(){};

	virtual TArray<TNonNullPtr<verse::entity>> FindEntities(TNonNullSubclassOf<verse::entity> EntityType) const = 0;
	virtual TArray<TNonNullPtr<verse::entity>> FindEntitiesWithComponent(TNonNullSubclassOf<verse::component> ComponentType) const = 0;
	virtual TArray<TNonNullPtr<verse::component>> FindComponents(TNonNullSubclassOf<verse::component> ComponentType) const = 0;
};

UCLASS(MinimalAPI, Abstract)
class UEntityRegistryBase : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	UE_API static UEntityRegistryBase* GetFromWorld(const UWorld* World);
	
	// Only use these member functions if you for dependency reasons cannot use the free functions in the EntityRegistry namespace in the EntityRegistry module. 

	virtual TArray<TNonNullPtr<verse::entity>> FindDescendantEntities(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::entity> EntityType) const PURE_VIRTUAL(UEntityRegistryBase::FindDescendantEntities, return {}; );
	virtual TArray<TNonNullPtr<verse::entity>> FindDescendantEntitiesWithComponent(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType) const PURE_VIRTUAL(UEntityRegistryBase::FindDescendantEntitiesWithComponent, return {}; );
	virtual TArray<TNonNullPtr<verse::component>> FindDescendantComponents(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType) const PURE_VIRTUAL(UEntityRegistryBase::FindDescendantComponents, return {}; );
	virtual TArray<TNonNullPtr<verse::entity>> FindAncestorEntities(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::entity> EntityType) const PURE_VIRTUAL(UEntityRegistryBase::FindAncestorEntities, return {}; );
	virtual TArray<TNonNullPtr<verse::entity>> FindAncestorEntitiesWithComponent(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType) const PURE_VIRTUAL(UEntityRegistryBase::FindAncestorEntitiesWithComponent, return {}; );
	virtual TArray<TNonNullPtr<verse::component>> FindAncestorComponents(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType) const PURE_VIRTUAL(UEntityRegistryBase::FindAncestorComponents, return {}; );

	virtual void TraverseDescendantEntityHierarchy(TNonNullPtr<verse::entity> InEntity, TFunctionRef<void(TNonNullPtr<verse::entity>)> PerEntityFunctor, TFunctionRef<void(TNonNullPtr<IEntityRegistryQueryHelper>)> PerEntityRegistryFunctor) const PURE_VIRTUAL(UEntityRegistryBase::TraverseDescendantEntityHierarchy, );
	// Access-filtered traversal for Verse callers; children CallerPath cannot read are pruned per Entity.EnforceAccessSpecifiers.
	virtual void TraverseDescendantEntityHierarchy(TNonNullPtr<verse::entity> InEntity, TFunctionRef<void(TNonNullPtr<verse::entity>)> PerEntityFunctor, TFunctionRef<void(TNonNullPtr<IEntityRegistryQueryHelper>)> PerEntityRegistryFunctor, const UE::Core::FWeakVersePath& CallerPath) const PURE_VIRTUAL(UEntityRegistryBase::TraverseDescendantEntityHierarchy, );
	virtual void TraverseAncestorEntityHierarchy(TNonNullPtr<verse::entity> InEntity, TFunctionRef<void(TNonNullPtr<verse::entity>)> PerEntityFunctor) const PURE_VIRTUAL(UEntityRegistryBase::TraverseAncestorEntityHierarchy, );

	virtual bool SendUp(TNonNullPtr<verse::entity> Entity, TInterfaceInstance<verse::scene_event> SceneEvent, const bool bOriginIsExternalSim) const PURE_VIRTUAL(UEntityRegistryBase::SendUp, return false; );
	virtual bool SendDown(TNonNullPtr<verse::entity> Entity, TInterfaceInstance<verse::scene_event> SceneEvent, const bool bOriginIsExternalSim) const PURE_VIRTUAL(UEntityRegistryBase::SendDown, return false; );

protected:
	friend verse::entity;
	friend verse::component;

	UE_API static bool IsValidObject(TNonNullPtr<const UObject> Object);

	UE_API void Register(TNonNullPtr<verse::entity> Entity);
	UE_API void Unregister(TNonNullPtr<verse::entity> Entity);

	UE_API void Register(TNonNullPtr<verse::component> Component, TNonNullPtr<verse::entity> Entity);
	UE_API void Unregister(TNonNullPtr<verse::component> Component, TNonNullPtr<verse::entity> Entity);

	/** Iterative implementation of SendUp. CheckEntity and CheckComponent should return whether a supplied entity/component implements OnReceive(:scene_event). */
	UE_API static bool SendUp_Impl(TNonNullPtr<verse::entity> Entity, TInterfaceInstance<verse::scene_event> SceneEvent, TFunctionRef<bool(TNonNullPtr<verse::entity>)> CheckEntity, TFunctionRef<bool(TNonNullPtr<verse::component>)> CheckComponent, const bool bOriginIsExternalSim);
	/** Iterative implementation of SendDown. CheckEntity and CheckComponent should return whether a supplied entity/component implements OnReceive(:scene_event). */
	UE_API static bool SendDown_Impl(TNonNullPtr<verse::entity> Entity, TInterfaceInstance<verse::scene_event> SceneEvent, TFunctionRef<bool(TNonNullPtr<verse::entity>)> CheckEntity, TFunctionRef<bool(TNonNullPtr<verse::component>)> CheckComponent, const bool bOriginIsExternalSim);

private:
	// Should be overridden
	virtual void RegisterInternal(TNonNullPtr<verse::entity> Entity) PURE_VIRTUAL(UEntityRegistryBase::RegisterInternal, );
	virtual void UnregisterInternal(TNonNullPtr<verse::entity> Entity) PURE_VIRTUAL(UEntityRegistryBase::UnregisterInternal, );

	virtual void RegisterInternal(TNonNullPtr<verse::component> Component, TNonNullPtr<verse::entity> Entity) PURE_VIRTUAL(UEntityRegistryBase::RegisterInternal, );
	virtual void UnregisterInternal(TNonNullPtr<verse::component> Component, TNonNullPtr<verse::entity> Entity) PURE_VIRTUAL(UEntityRegistryBase::UnregisterInternal, );
};

#undef UE_API
