// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ISMPool/ISMPoolActor.h"
#include "ISMPool/ISMPoolComponent.h"
#include "ISMPool/ISMPoolDebugDrawComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ISMPoolActor)

AISMPoolActor::AISMPoolActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	ISMPoolComp = CreateDefaultSubobject<UISMPoolComponent>(TEXT("ISMPoolComp"));
	RootComponent = ISMPoolComp;
}

void AISMPoolActor::BeginPlay()
{
#if UE_ENABLE_DEBUG_DRAWING
	// Left unnamed so that assets still holding the old serialized ISMPoolDebug component cannot be replaced in place.
	UISMPoolDebugDrawComponent* DebugDrawComp = NewObject<UISMPoolDebugDrawComponent>(this, NAME_None, RF_Transient);
	DebugDrawComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	DebugDrawComp->SetCanEverAffectNavigation(false);
	DebugDrawComp->CanCharacterStepUpOn = ECanBeCharacterBase::ECB_No;
	DebugDrawComp->SetGenerateOverlapEvents(false);
	DebugDrawComp->SetupAttachment(ISMPoolComp);
	DebugDrawComp->RegisterComponent();
#endif

	Super::BeginPlay();
}

#if WITH_EDITOR
void AISMPoolActor::PostLoad()
{
	Super::PostLoad();

	// Destroy any debug draw component serialized before it became a transient component created in BeginPlay.
	// The package keeps the export until the asset is resaved, at which point nothing references it and it is dropped.
	if (UISMPoolDebugDrawComponent* SerializedDebugDrawComp = GetComponentByClass<UISMPoolDebugDrawComponent>())
	{
		SerializedDebugDrawComp->DestroyComponent();
	}
}
#endif
