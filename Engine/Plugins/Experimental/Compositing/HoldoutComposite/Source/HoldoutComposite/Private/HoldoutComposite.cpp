// Copyright Epic Games, Inc. All Rights Reserved.

#include "HoldoutComposite.h"
#include "HoldoutCompositeSubsystem.h"
#include "HoldoutCompositeModule.h"
#include "HoldoutCompositeSettings.h"

#include "Components/PrimitiveComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/Texture.h"
#include "UObject/UObjectIterator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(HoldoutComposite)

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
}

AHoldoutComposite::~AHoldoutComposite() = default;

void AHoldoutComposite::PostActorCreated()
{
	Super::PostActorCreated();

#if WITH_EDITOR
	int32 HoldoutCompositeCount = 0;
	for (TObjectIterator<AHoldoutComposite> It; It; ++It)
	{
		HoldoutCompositeCount++;
	}

	if (HoldoutCompositeCount > 1)
	{
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 5.0f, FColor::Red, TEXT("No more than one holdout composite actor is allowed."));
		}

		UE_LOG(LogHoldoutComposite, Error, TEXT("No more than one holdout composite actor is allowed, disabling. Please remove."));
		bIsEnabled = false;
	}
#endif // WITH_EDITOR
}

void AHoldoutComposite::PostRegisterAllComponents()
{
	Super::PostRegisterAllComponents();

	RegisterCompositeImpl();
}

void AHoldoutComposite::PostUnregisterAllComponents()
{
	Super::PostUnregisterAllComponents();

	UnregisterCompositeImpl();
}

void AHoldoutComposite::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	constexpr bool bIsTick = true;
	RegisterCompositeImpl(bIsTick);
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

void AHoldoutComposite::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
}

void AHoldoutComposite::SetIsTemporarilyHiddenInEditor(bool bIsHidden)
{
	Super::SetIsTemporarilyHiddenInEditor(bIsHidden);

	if (IsTemporarilyHiddenInEditor())
	{
		UnregisterCompositeImpl();
	}
	else
	{
		RegisterCompositeImpl();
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

	if (bIsEnabled)
	{
		RegisterCompositeImpl();
	}
	else
	{
		UnregisterCompositeImpl();
	}
}

void AHoldoutComposite::RegisterCompositeImpl(bool bIsTick)
{
	using namespace UE::HoldoutComposite::Private;

	if (GRegisterPrimitivesOnTick != bIsTick)
	{
		return;
	}

	if (!bIsEnabled)
	{
		return;
	}

#if WITH_EDITOR
	if (IsTemporarilyHiddenInEditor())
	{
		return;
	}
#endif

	UHoldoutCompositeSubsystem* Subsystem = UWorld::GetSubsystem<UHoldoutCompositeSubsystem>(GetWorld());
	if (IsValid(Subsystem))
	{
		if (bOverrideDefaultSettings)
		{
			// We leave the default holdout composite priority at 0, since only be one actor per level is allowed.
			constexpr int32 DefaultPriority = 0;
			Subsystem->OverrideCompositeSettings(SettingsOverride, DefaultPriority);
		}
		Subsystem->RegisterPrimitives(GetPrimitives(CompositeMeshActors));
		Subsystem->SetCompositeTextureOverride(bOverrideCompositeTexture ? CompositeTexture : nullptr);
		Subsystem->SetCompositePostProcessMaterials(CompositePostProcessMaterials);
	}
}

void AHoldoutComposite::UnregisterCompositeImpl()
{
	using namespace UE::HoldoutComposite::Private;

	UHoldoutCompositeSubsystem* Subsystem = UWorld::GetSubsystem<UHoldoutCompositeSubsystem>(GetWorld());
	if (IsValid(Subsystem))
	{
		Subsystem->ResetCompositePostProcessMaterials();
		Subsystem->UnregisterPrimitives(GetPrimitives(CompositeMeshActors));
		Subsystem->SetCompositeTextureOverride(nullptr);
		Subsystem->ResetCompositeSettings();
	}
}

