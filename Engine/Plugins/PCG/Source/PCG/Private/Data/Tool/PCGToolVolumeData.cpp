// Copyright Epic Games, Inc. All Rights Reserved.

#include "Data/Tool/PCGToolVolumeData.h"

#include "PCGComponent.h"
#include "PCGContext.h"

#include "Components/BrushComponent.h"
#include "Engine/Engine.h"
#include "Engine/BrushBuilder.h"
#include "Logging/StructuredLog.h"
#include "GameFramework/Volume.h"

#if WITH_EDITOR
#include "ActorFactories/ActorFactory.h"
#endif

#if WITH_EDITOR
void FPCGInteractiveToolWorkingData_Volume::InitializeInternal(const FPCGInteractiveToolWorkingDataContext& Context)
{
	Volume = Cast<AVolume>(Context.OwningActor.Get());
	BrushComponent = FindOrCreateBrushComponent(Context);
}

void FPCGInteractiveToolWorkingData_Volume::OnToolStart(const FPCGInteractiveToolWorkingDataContext& Context)
{
	Super::OnToolStart(Context);

	bool bUpdateTransform = (!OnToolStartBrushComponent || !OnToolStartBrushBuilder);

	if (BrushComponent.IsValid() && !OnToolStartBrushComponent)
	{
		OnToolStartBrushComponent = Cast<UBrushComponent>(StaticDuplicateObject(BrushComponent.Get(), GetTransientPackage()));
	}

	if (Volume.IsValid() && Volume->BrushBuilder && !OnToolStartBrushBuilder)
	{
		OnToolStartBrushBuilder = DuplicateObject<UBrushBuilder>(Volume->BrushBuilder, GetTransientPackage());
	}

	if (Volume.IsValid() && bUpdateTransform)
	{
		OnToolStartVolumeTransform = Volume->GetActorTransform();
	}
}

void FPCGInteractiveToolWorkingData_Volume::OnToolCancel(const FPCGInteractiveToolWorkingDataContext& Context)
{
	if (Volume.IsValid() && BrushComponent.IsValid() && GeneratedResources.GeneratedComponents.Contains(BrushComponent) == false && OnToolStartBrushComponent)
	{
		Volume->SetActorTransform(OnToolStartVolumeTransform);

		if (OnToolStartBrushBuilder)
		{
			// Recreate the brush from the original actor
			UActorFactory::CreateBrushForVolumeActor(Volume.Get(), OnToolStartBrushBuilder);
		}

		// Restore the brush component to its previous state
		UEngine::CopyPropertiesForUnrelatedObjects(OnToolStartBrushComponent, BrushComponent.Get());

		FPropertyChangedEvent EmptyPropertyChangedEvent(nullptr);
		FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(BrushComponent.Get(), EmptyPropertyChangedEvent);
	}

	Super::OnToolCancel(Context);
}

void FPCGInteractiveToolWorkingData_Volume::OnToolShutdown(const FPCGInteractiveToolWorkingDataContext& Context)
{
	if (OnToolStartBrushBuilder)
	{
		OnToolStartBrushBuilder->MarkAsGarbage();
		OnToolStartBrushBuilder = nullptr;
	}

	if (OnToolStartBrushComponent)
	{
		OnToolStartBrushComponent->MarkAsGarbage();
		OnToolStartBrushComponent = nullptr;
	}

	OnToolStartVolumeTransform = FTransform::Identity;

	Super::OnToolShutdown(Context);
}

UBrushComponent* FPCGInteractiveToolWorkingData_Volume::FindOrCreateBrushComponent(const FPCGInteractiveToolWorkingDataContext& Context)
{
	UBrushComponent* MatchingComponent = FindMatchingBrushComponent(Context);

	if (!MatchingComponent)
	{
		MatchingComponent = GenerateMatchingBrushComponent(Context);
		GeneratedResources.GeneratedComponents.Add(MatchingComponent);
	}

	ensureMsgf(MatchingComponent != nullptr, TEXT("Matching Brush Component should always be found after initialization as it was either found or created."));
	return MatchingComponent;
}

UBrushComponent* FPCGInteractiveToolWorkingData_Volume::FindMatchingBrushComponent(const FPCGInteractiveToolWorkingDataContext& Context)
{
	TArray<UBrushComponent*> AllBrushComponents;
	if (Context.OwningActor.IsValid())
	{
		Context.OwningActor->GetComponents<UBrushComponent>(AllBrushComponents, false);
	}

	UBrushComponent* MatchingComponent = nullptr;

	if (!Context.DataInstanceIdentifier.IsNone())
	{
		AllBrushComponents.RemoveAll([DataInstanceIdentifier = Context.DataInstanceIdentifier](UBrushComponent* Candidate)
			{
				return !Candidate || !Candidate->ComponentHasTag(DataInstanceIdentifier);
			});
	}

	MatchingComponent = AllBrushComponents.IsEmpty() ? nullptr : AllBrushComponents[0];

	if (AllBrushComponents.Num() > 1 && MatchingComponent != nullptr)
	{
		UE_LOGFMT(LogPCG, Warning, "More than one brush component found. Choosing the first available: {0}", MatchingComponent->GetName());
	}

	return MatchingComponent;
}

UBrushComponent* FPCGInteractiveToolWorkingData_Volume::GenerateMatchingBrushComponent(const FPCGInteractiveToolWorkingDataContext& Context)
{
	// Can't add a brush component to an actor that have no root.
	if (!Context.OwningActor.IsValid() || !Context.OwningActor->GetRootComponent())
	{
		return nullptr;
	}

	UBrushComponent* MatchingBrushComponent = NewObject<UBrushComponent>(Context.OwningActor.Get());
	// ABrush setup
	MatchingBrushComponent->Mobility = EComponentMobility::Static;
	MatchingBrushComponent->SetCanEverAffectNavigation(false);
	// AVolume setup
	MatchingBrushComponent->AlwaysLoadOnClient = true;
	MatchingBrushComponent->AlwaysLoadOnServer = true;
	// APCGVolume setup
	MatchingBrushComponent->SetCollisionObjectType(ECC_WorldStatic);
	MatchingBrushComponent->SetCollisionResponseToAllChannels(ECR_Ignore);
	MatchingBrushComponent->SetGenerateOverlapEvents(false);
	// Transient until applied, but always transactional.
	MatchingBrushComponent->SetFlags(RF_Transient | RF_Transactional);

	if (!Context.DataInstanceIdentifier.IsNone())
	{
		MatchingBrushComponent->ComponentTags.Add(Context.DataInstanceIdentifier);
	}

	MatchingBrushComponent->RegisterComponent();
	Context.OwningActor->AddInstanceComponent(MatchingBrushComponent);

	return MatchingBrushComponent;
}
#endif // WITH_EDITOR