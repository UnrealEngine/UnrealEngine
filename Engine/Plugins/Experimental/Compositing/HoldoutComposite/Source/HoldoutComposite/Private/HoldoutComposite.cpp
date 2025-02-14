// Copyright Epic Games, Inc. All Rights Reserved.

#include "HoldoutComposite.h"
#include "HoldoutCompositeSubsystem.h"
#include "HoldoutCompositeModule.h"
#include "HoldoutCompositeSettings.h"

#include "Passes/HoldoutCompositePassMerge.h"

#include "Components/PrimitiveComponent.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/Texture.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "SceneView.h"
#include "UObject/UObjectIterator.h"

#if WITH_EDITOR
#include "Editor.h"
#include "LevelEditorViewport.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(HoldoutComposite)

DECLARE_CYCLE_STAT(TEXT("HoldoutComp - Actor Tick"), STAT_HoldoutComposite_Actor_Tick, STATGROUP_HoldoutComposite);
DECLARE_CYCLE_STAT(TEXT("HoldoutComp - Actor EndOfFrame Update"), STAT_HoldoutComposite_Actor_EndOfFrameUpdate, STATGROUP_HoldoutComposite);

namespace UE
{
	namespace HoldoutComposite
	{
		namespace Private
		{
			TArray<UPrimitiveComponent*> GetPrimitives(TArrayView<TObjectPtr<AActor>> InActors)
			{
				TArray<UPrimitiveComponent*> OutPrimitiveComponents;

				const UHoldoutCompositePluginSettings* Settings = GetDefault<UHoldoutCompositePluginSettings>();
				check(Settings);

				for (const TObjectPtr<AActor>& Actor : InActors)
				{
					TInlineComponentArray<UPrimitiveComponent*> PrimComponents(Actor);

					for (UPrimitiveComponent* PrimitiveComponent : PrimComponents)
					{
						if (Settings->IsAllowedPrimitiveClass(PrimitiveComponent))
						{
							OutPrimitiveComponents.Add(PrimitiveComponent);
						}
					}
				}

				return OutPrimitiveComponents;
			}
		}
	}
}

AHoldoutComposite::AHoldoutComposite(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	if (UE::HoldoutComposite::Private::GRegisterPrimitivesOnTick)
	{
		PrimaryActorTick.bCanEverTick = true;
		PrimaryActorTick.bTickEvenWhenPaused = true;
		PrimaryActorTick.TickGroup = TG_PostUpdateWork;

		PrimaryActorTick.bStartWithTickEnabled = true;
		bAllowTickBeforeBeginPlay = true;
	}

	SetActorEnableCollision(false);

	// Note: Default setup here should match UE::HoldoutComposite::Private::FRenderWork::GetDefault();
	Passes_SSRInput.Add(CreateDefaultSubobject<UHoldoutCompositePassMerge>(TEXT("MergePass_SSRInput")));
	Passes_AfterToneMap.Add(CreateDefaultSubobject<UHoldoutCompositePassMerge>(TEXT("MergePass_AfterTonemap")));
}

AHoldoutComposite::~AHoldoutComposite() = default;

void AHoldoutComposite::PostActorCreated()
{
	Super::PostActorCreated();
}

void AHoldoutComposite::PostRegisterAllComponents()
{
	using namespace UE::HoldoutComposite::Private;

	Super::PostRegisterAllComponents();

	if (IsActive())
	{
		ApplyAllState();
	}
	UHoldoutCompositeSubsystem* Subsystem = UWorld::GetSubsystem<UHoldoutCompositeSubsystem>(GetWorld());
	if (IsValid(Subsystem))
	{
		Subsystem->RegisterActor(this);
	}
}

void AHoldoutComposite::PostUnregisterAllComponents()
{
	using namespace UE::HoldoutComposite::Private;

	UHoldoutCompositeSubsystem* Subsystem = UWorld::GetSubsystem<UHoldoutCompositeSubsystem>(GetWorld());
	if (IsValid(Subsystem))
	{
		Subsystem->ResetActor();
	}

	RemoveAllState();

	Super::PostUnregisterAllComponents();
}

void AHoldoutComposite::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	SCOPE_CYCLE_COUNTER(STAT_HoldoutComposite_Actor_Tick);

	if (!IsActive())
	{
		return;
	}

	if (UE::HoldoutComposite::Private::GRegisterPrimitivesOnTick)
	{
		UHoldoutCompositeSubsystem* Subsystem = UWorld::GetSubsystem<UHoldoutCompositeSubsystem>(GetWorld());
		if (ensureMsgf(IsValid(Subsystem), TEXT("Unexpected invalid holdout composite subsystem.")))
		{
			Subsystem->RegisterPrimitives(UE::HoldoutComposite::Private::GetPrimitives(CompositeMeshActors));
		}
	}
}

void AHoldoutComposite::BeginDestroy()
{
	Super::BeginDestroy();
}

#if WITH_EDITOR
void AHoldoutComposite::PreEditChange(FProperty* PropertyThatWillChange)
{
	Super::PreEditChange(PropertyThatWillChange);
}

void AHoldoutComposite::PostEditChangeChainProperty(struct FPropertyChangedChainEvent& PropertyChangedEvent)
{
	Super::PostEditChangeChainProperty(PropertyChangedEvent);

	const FName BasePropertyName = (PropertyChangedEvent.MemberProperty ? PropertyChangedEvent.MemberProperty->GetFName() : NAME_None);
	const FName PropertyName = (PropertyChangedEvent.Property ? PropertyChangedEvent.Property->GetFName() : NAME_None);

	if (PropertyName == GET_MEMBER_NAME_STRING_CHECKED(FHoldoutCompositeProcessingPasses, Passes))
	{
		for (FHoldoutCompositeProcessingPasses& Processing : CompositeProcessing)
		{
			for (TObjectPtr<UHoldoutCompositePassBase>& Pass : Processing.Passes)
			{
				if (IsValid(Pass))
				{
					// Disallow input change on input processing passes...
					Pass->SetCanEditInput(false);
				}
			}
		}
	}
}

void AHoldoutComposite::SetIsTemporarilyHiddenInEditor(bool bIsHidden)
{
	Super::SetIsTemporarilyHiddenInEditor(bIsHidden);

	if (IsTemporarilyHiddenInEditor())
	{
		RemoveAllState();
	}
	else if(IsActive())
	{
		ApplyAllState();
	}
}
bool AHoldoutComposite::ShouldTickIfViewportsOnly() const
{
	return UE::HoldoutComposite::Private::GRegisterPrimitivesOnTick ? true : Super::ShouldTickIfViewportsOnly();
}
#endif

bool AHoldoutComposite::IsEnabled() const
{
	return bIsEnabled;
}

void AHoldoutComposite::SetEnabled(bool bInEnabled)
{
	bIsEnabled = bInEnabled;

	if (IsActive())
	{
		ApplyAllState();
	}
	else
	{
		RemoveAllState();
	}
}

UTexture* AHoldoutComposite::GetCompositeTexture() const
{
	return CompositeTexture.Get();
}

void AHoldoutComposite::SetCompositeTexture(UTexture* InCompositeTexture)
{
	if (CompositeTexture != InCompositeTexture)
	{
		CompositeTexture = InCompositeTexture;

		if (IsActive())
		{
			ApplyAllState();
		}
	}
}

bool AHoldoutComposite::IsActive() const
{
	bool bIsActive = bIsEnabled;

#if WITH_EDITOR
	if (IsTemporarilyHiddenInEditor())
	{
		bIsActive = false;
	}
#endif

	return bIsActive;
}

void AHoldoutComposite::ApplyAllState()
{
	UHoldoutCompositeSubsystem* Subsystem = UWorld::GetSubsystem<UHoldoutCompositeSubsystem>(GetWorld());

	if (IsValid(Subsystem))
	{
		Subsystem->RegisterPrimitives(UE::HoldoutComposite::Private::GetPrimitives(CompositeMeshActors));

		Subsystem->SetCompositeTextureOverride(CompositeTexture);
	}
}

void AHoldoutComposite::RemoveAllState()
{
	UHoldoutCompositeSubsystem* Subsystem = UWorld::GetSubsystem<UHoldoutCompositeSubsystem>(GetWorld());
	
	if (IsValid(Subsystem))
	{
		// TODO: We probably want an unregister all method instead, since there can only be one actor anyway.
		Subsystem->UnregisterPrimitives(UE::HoldoutComposite::Private::GetPrimitives(CompositeMeshActors));
		
		Subsystem->SetCompositeTextureOverride(nullptr);
	}
}

