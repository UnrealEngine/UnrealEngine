// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameFramework/Actor.h"
#include "Component.h"
#include "IForwardsSelectionToTypedElement.h"
#include "UpdateConnector.h"

#include "SceneGraph.decal_component.gen.h"

#include "DecalEntityComponent.generated.h"

#define UE_API COMPONENT_API

class UDecalComponent;

namespace verse 
{
class entity;
class material;
class transform_component;

/** Decal Component in the scene graph */
class decal_component : public component
{
	DECAL_COMPONENT_DEF();

public:

	/** component interface */
	COMPONENT_API virtual void OnInitializedInternal() override;
	COMPONENT_API virtual void OnUninitializingInternal() override;
	COMPONENT_API virtual void OnAddedToSceneInternal() override;
	COMPONENT_API virtual void OnRemovingFromSceneInternal() override;
	COMPONENT_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

#if WITH_EDITOR
	/** Get const access to the proxy's decal component - Temporary for DecalEntityComponentVisualizer */
	COMPONENT_API const UDecalComponent* GetProxyDecalComponent() const;
	COMPONENT_API FSoftObjectPath GetDecalAssetName() const;
	COMPONENT_API virtual void SetRenderAsSelected(bool bSelected) override;
#endif
private:

	COMPONENT_API void OnPropertyChangedFromVerse(verse::string const& PropertyName);

	void UpdateTransform(float DeltaTime);

	/** Proxy actor for the decal */
	TObjectPtr<ADecalProxyActor> DecalProxyActor;

	/** Material asset */
	TVal<TNonNullPtr<material>> Material { EDefaultConstructNonNullPtr::UnsafeDoNotUse };

	/** Cache pointer of this entity transform component */
	TWeakObjectPtr<transform_component> TransformComponent;

	/** Listen for transform updates */
	FUpdateConnector UpdateTransformConnector;
};

} // verse

/** Proxy actor class for decal_component */
UCLASS(MinimalAPI, Transient)
class ADecalProxyActor : public AActor
	, public IForwardsSelectionToTypedElement
{
	GENERATED_BODY()

public:
	UE_API ADecalProxyActor(const FObjectInitializer& ObjectInitializer);

#if WITH_EDITOR
	virtual bool IsSelectedInEditor() const override;

	// IForwardsSelectionToTypedElement
	UE_API virtual FTypedElementHandle GetSelectionElement(
		FTypedElementListConstPtr InCurrentSelection,
		const ETypedElementSelectionMethod InSelectionMethod) const override;
#endif // WITH_EDITOR

	UDecalComponent* GetDecalComponent() { return DecalComponent; }

private:

	UPROPERTY()
	TObjectPtr<class UDecalComponent> DecalComponent = nullptr;

#if WITH_EDITORONLY_DATA
public:
	TWeakObjectPtr<verse::entity> SelectionEntity;
	bool bRenderSelected = false;
#endif // WITH_EDITORONLY_DATA
};

#undef UE_API
