// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionSectionHiderSubsystem.h"
#include "ShowFlags/PrimitiveShowFlags.h"

#include "MeshPartitionCompiledSection.h"
#include "MeshPartitionPreviewComponents.h"

#include "EngineShowFlags.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/App.h"
#include "RenderingAvailable.h"
#include "Subsystems/SubsystemCollection.h"

// Worlds loaded before the process could render never created the hider; the re-registration that follows fills it.
static UE::RenderCore::FOnRenderingAvailableRegistration GMeshPartitionSectionHiderRenderingAvailable(ERenderingAvailablePhase::Resources, []()
{
	FSubsystemCollectionBase::ActivateExternalSubsystem(UE::MeshPartition::UMeshPartitionSectionHiderSubsystem::StaticClass());
});

namespace UE::MeshPartition
{
class FSectionHiderViewExtension : public FWorldSceneViewExtension
{
public:
	FSectionHiderViewExtension(const FAutoRegister& InAutoRegister, UWorld* InWorld)
		: FWorldSceneViewExtension(InAutoRegister, InWorld)
	{
	}

	//~ Begin ISceneViewExtension Interface
	virtual void SetupView(FSceneViewFamily& InViewFamily, FSceneView& InView) override
	{
		if (InViewFamily.EngineShowFlags.As<FPrimitiveShowFlags>().Landscape)
		{
			return;
		}

		if (const UMeshPartitionSectionHiderSubsystem* Hider = UWorld::GetSubsystem<UMeshPartitionSectionHiderSubsystem>(GetWorld()))
		{
			Hider->HideSectionsInView(InView);
		}
	}
	//~ End ISceneViewExtension Interface
};

void UMeshPartitionSectionHiderSubsystem::HideSectionsInView(FSceneView& InView) const
{
	for (const TWeakObjectPtr<const AActor>& WeakSection : Sections)
	{
		const AActor* Section = WeakSection.Get();
		if (Section == nullptr)
		{
			continue;
		}

		Section->ForEachComponent<UPrimitiveComponent>(/*bIncludeFromChildActors*/ false, [&InView](const UPrimitiveComponent* InComponent)
		{
			if (InComponent->IsRegistered())
			{
				InView.HiddenPrimitives.Add(InComponent->GetPrimitiveSceneId());
			}
		});
	}
}

bool UMeshPartitionSectionHiderSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	// Activation after a late rendering bring-up reaches every world, and a world being torn down must not gain a subsystem.
	if (const UWorld* World = Cast<UWorld>(Outer); World && (World->bIsTearingDown || World->IsBeingCleanedUp()))
	{
		return false;
	}
	return FApp::CanEverRender() && Super::ShouldCreateSubsystem(Outer);
}

bool UMeshPartitionSectionHiderSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Editor || WorldType == EWorldType::PIE;
}

void UMeshPartitionSectionHiderSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	UWorld* World = GetWorld();
	ViewExtension = FSceneViewExtensions::NewExtension<FSectionHiderViewExtension>(World);

	PostRegisterAllActorComponentsHandle = World->AddOnPostRegisterAllActorComponentsHandler(FOnPostRegisterAllActorComponents::FDelegate::CreateUObject(this, &UMeshPartitionSectionHiderSubsystem::OnPostRegisterAllActorComponents));
	PreUnregisterAllActorComponentsHandle = World->AddOnPreUnregisterAllActorComponentsHandler(FOnPreUnregisterAllActorComponents::FDelegate::CreateUObject(this, &UMeshPartitionSectionHiderSubsystem::OnPreUnregisterAllActorComponents));
}

void UMeshPartitionSectionHiderSubsystem::Deinitialize()
{
	if (const UWorld* World = GetWorld())
	{
		World->RemoveOnPostRegisterAllActorComponentsHandler(PostRegisterAllActorComponentsHandle);
		World->RemoveOnPreUnregisterAllActorComponentsHandler(PreUnregisterAllActorComponentsHandle);
	}

	ViewExtension.Reset();
	Sections.Empty();

	Super::Deinitialize();
}

void UMeshPartitionSectionHiderSubsystem::OnPostRegisterAllActorComponents(AActor* InActor)
{
	if (InActor->IsA<ACompiledSection>() || InActor->FindComponentByClass<UPreviewMeshComponent>() != nullptr)
	{
		Sections.Add(InActor);
	}
}

void UMeshPartitionSectionHiderSubsystem::OnPreUnregisterAllActorComponents(AActor* InActor)
{
	Sections.Remove(InActor);
}
} // namespace UE::MeshPartition
