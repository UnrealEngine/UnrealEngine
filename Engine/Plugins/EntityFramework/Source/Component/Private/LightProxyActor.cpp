// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LightProxyActor.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/LocalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/Scene.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "Misc/AssertionMacros.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LightProxyActor)

const FName ALightProxyActor::LightComponentName(TEXT("LightComponent"));

ALightProxyActor::ALightProxyActor(const FObjectInitializer& ObjectInitializer)
{
	LightComponent = ObjectInitializer.CreateDefaultSubobject<ULightComponent, UPointLightComponent>(this, LightComponentName);
	bReplicates = false;

	SetRootComponent(LightComponent);

	if (ULocalLightComponent* LocalLightComponent = Cast<ULocalLightComponent>(LightComponent))
	{
		LocalLightComponent->SetIntensityUnits(verse::light_component::LocalLightIntensityUnits);
	}
}

TSubclassOf<ALightProxyActor> ALightProxyActor::GetProxyActorClass(const ESceneGraphLightType LightType)
{
	switch (LightType)
	{
	case ESceneGraphLightType::Directional:
		return ADirectionalLightProxyActor::StaticClass();
	case ESceneGraphLightType::Sphere:
	case ESceneGraphLightType::Capsule:
		return APointLightProxyActor::StaticClass();
	case ESceneGraphLightType::Spot:
		return ASpotLightProxyActor::StaticClass();
	case ESceneGraphLightType::Rect:
		return ARectLightProxyActor::StaticClass();
	default:
		checkNoEntry();
		return nullptr;
	}
}

ULightComponent* ALightProxyActor::GetLightComponent() const
{
	return LightComponent;
}

#if WITH_EDITOR

void ALightProxyActor::PreRegisterAllComponents()
{
	Super::PreRegisterAllComponents();

	// Before OnRegister creates the sprite. Transient actor: the flag is never saved.
	if (LightComponent != nullptr && UE::SceneGraphLights::UsesEditorLightIcon(*LightComponent))
	{
		LightComponent->bVisualizeComponent = false;
	}
}

bool ALightProxyActor::IsSelectedInEditor() const
{
	return bRenderSelected;
}

FTypedElementHandle ALightProxyActor::GetSelectionElement(FTypedElementListConstPtr InCurrentSelection, const ETypedElementSelectionMethod InSelectionMethod) const
{
	return UE::EntityTypedElementSupport::GetEntitySelectionElement(SelectionEntity.Get());
}

void ALightProxyActor::SetSelectionEntity(verse::entity* InEntity)
{
	SelectionEntity = InEntity;
}

void ALightProxyActor::SetRenderSelected(const bool bInRenderSelected)
{
	bRenderSelected = bInRenderSelected;
	PushSelectionToProxies();
	MarkComponentsRenderStateDirty();
}

#endif // WITH_EDITOR

APointLightProxyActor::APointLightProxyActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass(LightComponentName, UPointLightComponent::StaticClass()))
{
}

ASpotLightProxyActor::ASpotLightProxyActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass(LightComponentName, USpotLightComponent::StaticClass()))
{
}

ARectLightProxyActor::ARectLightProxyActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass(LightComponentName, URectLightComponent::StaticClass()))
{
}

ADirectionalLightProxyActor::ADirectionalLightProxyActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass(LightComponentName, UDirectionalLightComponent::StaticClass()))
{
}
