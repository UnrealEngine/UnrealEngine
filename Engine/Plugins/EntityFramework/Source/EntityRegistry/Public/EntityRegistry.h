// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Entity.h"
#include "EntityRegistryBase.h"
#include "VerseType.h"

#include "EntityRegistry.generated.h"

namespace verse { class component; }
namespace verse { class entity; }
namespace verse { class entity_registry_component; }

namespace EntityRegistry
{
	ENTITYREGISTRY_API TArray<TNonNullPtr<verse::entity>> FindDescendantEntities(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::entity> EntityType);
	ENTITYREGISTRY_API TArray<TNonNullPtr<verse::entity>> FindDescendantEntitiesWithComponent(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType);
	ENTITYREGISTRY_API TArray<TNonNullPtr<verse::component>> FindDescendantComponents(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType);
	ENTITYREGISTRY_API TArray<TNonNullPtr<verse::entity>> FindAncestorEntities(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::entity> EntityType);
	ENTITYREGISTRY_API TArray<TNonNullPtr<verse::entity>> FindAncestorEntitiesWithComponent(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType);
	ENTITYREGISTRY_API TArray<TNonNullPtr<verse::component>> FindAncestorComponents(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType);

	// Access-filtered variants for Verse callers; results reachable only through fields CallerPath cannot read are omitted per Entity.EnforceAccessSpecifiers.
	ENTITYREGISTRY_API TArray<TNonNullPtr<verse::entity>> FindDescendantEntities(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::entity> EntityType, const UE::Core::FWeakVersePath& CallerPath);
	ENTITYREGISTRY_API TArray<TNonNullPtr<verse::entity>> FindDescendantEntitiesWithComponent(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType, const UE::Core::FWeakVersePath& CallerPath);
	ENTITYREGISTRY_API TArray<TNonNullPtr<verse::component>> FindDescendantComponents(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType, const UE::Core::FWeakVersePath& CallerPath);
	// Ancestors are always reachable through GetParent, so only the component fields are filtered.
	ENTITYREGISTRY_API TArray<TNonNullPtr<verse::entity>> FindAncestorEntitiesWithComponent(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType, const UE::Core::FWeakVersePath& CallerPath);
	ENTITYREGISTRY_API TArray<TNonNullPtr<verse::component>> FindAncestorComponents(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType, const UE::Core::FWeakVersePath& CallerPath);

	ENTITYREGISTRY_API void TraverseDescendantEntityHierarchy(TNonNullPtr<verse::entity> InEntity, TFunctionRef<void(TNonNullPtr<verse::entity>)> PerEntityFunctor, TFunctionRef<void(TNonNullPtr<IEntityRegistryQueryHelper>)> PerEntityRegistryFunctor);
	ENTITYREGISTRY_API void TraverseAncestorEntityHierarchy(TNonNullPtr<verse::entity> InEntity, TFunctionRef<void(TNonNullPtr<verse::entity>)> PerEntityFunctor);

	// Access-filtered traversal; children CallerPath cannot read are pruned per Entity.EnforceAccessSpecifiers, registry cache results are left to PerEntityRegistryFunctor to filter.
	ENTITYREGISTRY_API void TraverseDescendantEntityHierarchy(TNonNullPtr<verse::entity> InEntity, TFunctionRef<void(TNonNullPtr<verse::entity>)> PerEntityFunctor, TFunctionRef<void(TNonNullPtr<IEntityRegistryQueryHelper>)> PerEntityRegistryFunctor, const UE::Core::FWeakVersePath& CallerPath);
}

UCLASS()
class UEntityRegistry final : public UEntityRegistryBase
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;

private:
	friend void EntityRegistry::TraverseDescendantEntityHierarchy(TNonNullPtr<verse::entity>, TFunctionRef<void(TNonNullPtr<verse::entity>)>, TFunctionRef<void(TNonNullPtr<IEntityRegistryQueryHelper>)>);
	friend void EntityRegistry::TraverseDescendantEntityHierarchy(TNonNullPtr<verse::entity>, TFunctionRef<void(TNonNullPtr<verse::entity>)>, TFunctionRef<void(TNonNullPtr<IEntityRegistryQueryHelper>)>, const UE::Core::FWeakVersePath&);

	virtual TArray<TNonNullPtr<verse::entity>> FindDescendantEntities(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::entity> EntityType) const override final;
	virtual TArray<TNonNullPtr<verse::entity>> FindDescendantEntitiesWithComponent(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType) const override final;
	virtual TArray<TNonNullPtr<verse::component>> FindDescendantComponents(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType) const override final;
	virtual TArray<TNonNullPtr<verse::entity>> FindAncestorEntities(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::entity> EntityType) const override final;
	virtual TArray<TNonNullPtr<verse::entity>> FindAncestorEntitiesWithComponent(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType) const override final;
	virtual TArray<TNonNullPtr<verse::component>> FindAncestorComponents(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType) const override final;

	virtual void TraverseDescendantEntityHierarchy(TNonNullPtr<verse::entity> InEntity, TFunctionRef<void(TNonNullPtr<verse::entity>)> PerEntityFunctor, TFunctionRef<void(TNonNullPtr<IEntityRegistryQueryHelper>)> PerEntityRegistryFunctor) const override final;
	virtual void TraverseDescendantEntityHierarchy(TNonNullPtr<verse::entity> InEntity, TFunctionRef<void(TNonNullPtr<verse::entity>)> PerEntityFunctor, TFunctionRef<void(TNonNullPtr<IEntityRegistryQueryHelper>)> PerEntityRegistryFunctor, const UE::Core::FWeakVersePath& CallerPath) const override final;
	virtual void TraverseAncestorEntityHierarchy(TNonNullPtr<verse::entity> InEntity, TFunctionRef<void(TNonNullPtr<verse::entity>)> PerEntityFunctor) const override final;

	virtual bool SendUp(TNonNullPtr<verse::entity> Entity, TInterfaceInstance<verse::scene_event> SceneEvent, const bool bOriginIsExternalSim) const override final;
	virtual bool SendDown(TNonNullPtr<verse::entity> Entity, TInterfaceInstance<verse::scene_event> SceneEvent, const bool bOriginIsExternalSim) const override final;

	static void ForEachDescendantEntityRegistryComponent(TNonNullPtr<verse::entity_registry_component> StartEntityRegistryComponent, TFunctionRef<void(TNonNullPtr<IEntityRegistryQueryHelper>)> PerEntityRegistryFunctor);
	static FForEachEntityHelper::EControlFlow TryVisitDescendantEntityRegistryComponents(TNonNullPtr<verse::entity> InEntity, TFunctionRef<void(TNonNullPtr<IEntityRegistryQueryHelper>)> PerEntityRegistryFunctor);

	virtual void RegisterInternal(TNonNullPtr<verse::entity> Entity) override final;
	virtual void UnregisterInternal(TNonNullPtr<verse::entity> Entity) override final;

	virtual void RegisterInternal(TNonNullPtr<verse::component> Component, TNonNullPtr<verse::entity> Entity) override final;
	virtual void UnregisterInternal(TNonNullPtr<verse::component> Component, TNonNullPtr<verse::entity> Entity) override final;
};
	