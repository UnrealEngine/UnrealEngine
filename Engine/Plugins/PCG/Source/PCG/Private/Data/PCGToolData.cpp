// Copyright Epic Games, Inc. All Rights Reserved.

#include "Data/PCGToolData.h"

#include "PCGComponent.h"
#include "PCGContext.h"
#include "Data/PCGPointArrayData.h"
#include "Helpers/PCGDynamicTrackingHelpers.h"

#include "Components/BrushComponent.h"
#include "Components/SplineComponent.h"
#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "Engine/BrushBuilder.h"
#include "GameFramework/Volume.h"
#include "Logging/StructuredLog.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/Package.h"

#if WITH_EDITOR
#include "InteractiveTool.h"
#include "ActorFactories/ActorFactory.h"
#endif

#if WITH_EDITORONLY_DATA
void FPCGInteractiveToolWorkingData::Initialize(const FPCGInteractiveToolWorkingDataContext& Context)
{
	ensureMsgf(Context.OwningPCGComponent.IsValid() && Context.OwningActor.IsValid(), TEXT("Owning PCG Component or Owning Actor invalid! This should never happen so an assumption was hurt."));

	InitializeInternal(Context);
	
	OnInitializedDelegate.ExecuteIfBound(this);

	bInitialized = true;
}

void FPCGInteractiveToolWorkingData::InitializeInternal(const FPCGInteractiveToolWorkingDataContext& Context)
{
}

void FPCGInteractiveToolWorkingData::OnToolStart(const FPCGInteractiveToolWorkingDataContext& Context)
{
}

void FPCGInteractiveToolWorkingData::OnToolApply(const FPCGInteractiveToolWorkingDataContext& Context)
{
	GeneratedResources.Finalize();
}

void FPCGInteractiveToolWorkingData::OnToolCancel(const FPCGInteractiveToolWorkingDataContext& Context)
{
	GeneratedResources.Cleanup();
}

void FPCGInteractiveToolWorkingDataGeneratedResources::Finalize()
{
	for(TWeakObjectPtr<UActorComponent> GeneratedComponent : GeneratedComponents)
	{
		if(GeneratedComponent.IsValid())
		{
			GeneratedComponent->ClearFlags(RF_Transient);
		}
	}

	GeneratedComponents.Empty();
}

void FPCGInteractiveToolWorkingDataGeneratedResources::Cleanup()
{
	for(TWeakObjectPtr<UActorComponent> GeneratedComponent : GeneratedComponents)
	{
		if(GeneratedComponent.IsValid())
		{
			if(UPCGComponent* PCGComponent = Cast<UPCGComponent>(GeneratedComponent))
			{
				PCGComponent->Cleanup(true);	
			}
			
			GeneratedComponent->DestroyComponent();
		}
	}

	GeneratedComponents.Empty();
}
#endif

#if WITH_EDITORONLY_DATA
FPCGInteractiveToolWorkingDataContext::FPCGInteractiveToolWorkingDataContext(UPCGComponent* InOwningComponent, UInteractiveTool* InInteractiveTool,	UInteractiveToolPropertySet* InPropertySet, FName InDataInstanceIdentifier)
{
	OwningPCGComponent = InOwningComponent;
	OwningActor = OwningPCGComponent->GetOwner();
	DataInstanceIdentifier = InDataInstanceIdentifier;
	InteractiveTool = InInteractiveTool;
	PCGSettings = InPropertySet;
}
#endif

bool FPCGInteractiveToolWorkingData::IsInitialized() const
{
	return bInitialized;
}

bool FPCGInteractiveToolWorkingData::IsValid() const
{
	return true;
}

void FPCGInteractiveToolWorkingData::InitializeRuntimeElementData(FPCGContext* InContext) const
{
}

#if WITH_EDITORONLY_DATA
void FPCGInteractiveToolWorkingData_PointArrayData::InitializeInternal(const FPCGInteractiveToolWorkingDataContext& Context)
{
	GeneratedPointData = NewObject<UPCGPointArrayData>(Context.OwningPCGComponent.Get());
}

void FPCGInteractiveToolWorkingData_PointArrayData::OnToolStart(const FPCGInteractiveToolWorkingDataContext& Context)
{
	OnToolStartPointArray = Cast<UPCGPointArrayData>(StaticDuplicateObject(GeneratedPointData, GetTransientPackage()));
	
	FPCGInteractiveToolWorkingData::OnToolStart(Context);
}

void FPCGInteractiveToolWorkingData_PointArrayData::OnToolCancel(const FPCGInteractiveToolWorkingDataContext& Context)
{
	if(OnToolStartPointArray != nullptr)
	{
		// We'd expect no relationship between the generated point data on tool cancel, but we'll make sure this is correct here.
		GeneratedPointData = Cast<UPCGPointArrayData>(StaticDuplicateObject(OnToolStartPointArray, Context.OwningPCGComponent.Get()));
	}
	
	FPCGInteractiveToolWorkingData::OnToolCancel(Context);
}

void FPCGInteractiveToolWorkingData_PointArrayData::OnResetToolDataRequested(const FPCGInteractiveToolWorkingDataContext& Context)
{
	if (GeneratedPointData)
	{
		GeneratedPointData->SetNumPoints(0);

		FPropertyChangedEvent EmptyPropertyChangedEvent(nullptr);
		FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(GeneratedPointData, EmptyPropertyChangedEvent);
	}
}
#endif

void FPCGInteractiveToolWorkingData_PointArrayData::InitializeRuntimeElementData(FPCGContext* Context) const
{
	FPCGInteractiveToolWorkingData::InitializeRuntimeElementData(Context);

	TArray<FPCGTaggedData>& Outputs = Context->OutputData.TaggedData;

	FPCGTaggedData& Output = Outputs.Emplace_GetRef();

#if WITH_EDITOR
	// Implementation note - we duplicate here to make sure we are not preserving the parent, because it might still change, which would cause issues.
	check(IsInGameThread());
	Output.Data = Cast<UPCGData>(StaticDuplicateObject(GeneratedPointData, GetTransientPackage()));
#else
	Output.Data = GeneratedPointData->DuplicateData(Context);
#endif

#if WITH_EDITOR
	FPCGSelectionKey Key = FPCGSelectionKey::CreateFromObjectPtr(GeneratedPointData);
	FPCGDynamicTrackingHelper::AddSingleDynamicTrackingKey(Context, MoveTemp(Key), false);
#endif
}

bool FPCGInteractiveToolWorkingData_PointArrayData::IsValid() const
{
	return GeneratedPointData != nullptr;
}

UPCGPointArrayData* FPCGInteractiveToolWorkingData_PointArrayData::GetPointArrayData() const
{
	return GeneratedPointData;
}

USplineComponent* FPCGInteractiveToolWorkingData_Spline::GetSplineComponent() const
{
	return SplineComponent.Get();
}

#if WITH_EDITOR
void FPCGInteractiveToolWorkingData_Spline::InitializeInternal(const FPCGInteractiveToolWorkingDataContext& Context)
{	
	SplineComponent = FindOrGenerateSplineComponent(Context);
}

void FPCGInteractiveToolWorkingData_Spline::OnToolStart(const FPCGInteractiveToolWorkingDataContext& Context)
{
	FPCGInteractiveToolWorkingData::OnToolStart(Context);

	if(SplineComponent.IsValid())
	{
		OnToolStartSplineComponent = Cast<USplineComponent>(StaticDuplicateObject(SplineComponent.Get(), GetTransientPackage()));
	}
}

void FPCGInteractiveToolWorkingData_Spline::OnToolCancel(const FPCGInteractiveToolWorkingDataContext& Context)
{
	// If the Spline Component is valid and isn't a generated component, we revert its state.
	if(SplineComponent.IsValid() && GeneratedResources.GeneratedComponents.Contains(SplineComponent) == false)
	{
		if(OnToolStartSplineComponent)
		{
			// We restore the spline component to its previous state
			UEngine::CopyPropertiesForUnrelatedObjects(OnToolStartSplineComponent, SplineComponent.Get());
			
			SplineComponent->UpdateSpline();
			
			OnToolStartSplineComponent->MarkAsGarbage();
			OnToolStartSplineComponent = nullptr;
		}
	}

	// This will delete the spline component if it was generated
	FPCGInteractiveToolWorkingData::OnToolCancel(Context);
}

void FPCGInteractiveToolWorkingData_Spline::OnResetToolDataRequested(const FPCGInteractiveToolWorkingDataContext& Context)
{
	if (SplineComponent.IsValid())
	{
		SplineComponent->ClearSplinePoints();

		FPropertyChangedEvent EmptyPropertyChangedEvent(nullptr);
		FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(SplineComponent.Get(), EmptyPropertyChangedEvent);
	}
}

USplineComponent* FPCGInteractiveToolWorkingData_Spline::FindOrGenerateSplineComponent(const FPCGInteractiveToolWorkingDataContext& Context)
{
	USplineComponent* MatchingSplineComponent = FindMatchingSplineComponent(Context);

	// If we didn't find any spline component to match with, we create it now
	if (MatchingSplineComponent == nullptr)
	{
		MatchingSplineComponent = GenerateMatchingSplineComponent(Context);
		GeneratedResources.GeneratedComponents.Add(MatchingSplineComponent);
	}	
	
	ensureMsgf(MatchingSplineComponent != nullptr, TEXT("Matching Spline Component should always be found after initialization as it was either found or created."));
	return MatchingSplineComponent;
}

USplineComponent* FPCGInteractiveToolWorkingData_Spline::FindMatchingSplineComponent(const FPCGInteractiveToolWorkingDataContext& Context)
{
	TArray<USplineComponent*> AllSplineComponents;
	Context.OwningActor->GetComponents<USplineComponent>(AllSplineComponents, false);
	
	if (!Context.DataInstanceIdentifier.IsNone())
	{
		// When the DataInstanceIdentifier is set, we only care about the splines with the given tag
		AllSplineComponents.RemoveAll([DataInstanceIdentifier = Context.DataInstanceIdentifier](USplineComponent* Candidate)
		{
			return Candidate->ComponentHasTag(DataInstanceIdentifier) == false;
		});
	}

	USplineComponent* MatchingSplineComponent = AllSplineComponents.IsEmpty() ? nullptr : AllSplineComponents[0];

	if(AllSplineComponents.Num() > 1 && MatchingSplineComponent != nullptr)
	{
		UE_LOGFMT(LogPCG, Warning, "More than one spline component found. Choosing the first available: {0}", MatchingSplineComponent->GetName());
	}
	
	return MatchingSplineComponent;
}

USplineComponent* FPCGInteractiveToolWorkingData_Spline::GenerateMatchingSplineComponent(const FPCGInteractiveToolWorkingDataContext& Context)
{
	USplineComponent* MatchingSplineComponent = NewObject<USplineComponent>(Context.OwningActor.Get());
	MatchingSplineComponent->SetMobility(Context.OwningActor->GetRootComponent()->GetMobility());
	MatchingSplineComponent->SetupAttachment(Context.OwningActor->GetRootComponent());
	// Transient until Applied. 
	MatchingSplineComponent->SetFlags(RF_Transient);

	if (Context.DataInstanceIdentifier.IsNone() == false)
	{
		MatchingSplineComponent->ComponentTags.Add(Context.DataInstanceIdentifier);
	}

	MatchingSplineComponent->ClearSplinePoints();
	MatchingSplineComponent->bSplineHasBeenEdited = true;

	// We set it to open or closed using OnInitialized based on the user property
	MatchingSplineComponent->SetClosedLoop(false);
		
	MatchingSplineComponent->RegisterComponent();
	Context.OwningActor->AddInstanceComponent(MatchingSplineComponent);

	return MatchingSplineComponent;
}

USplineComponent* FPCGInteractiveToolWorkingData_SplineSurface::FindMatchingSplineComponent(const FPCGInteractiveToolWorkingDataContext& Context)
{
	TArray<USplineComponent*> AllClosedSplineComponents;
	Context.OwningActor->GetComponents<USplineComponent>(AllClosedSplineComponents, false);

	// We remove all spline components that are open loops since this working data struct is only for spline surfaces
	AllClosedSplineComponents.RemoveAll([](USplineComponent* Candidate)
	{
		return Candidate->IsClosedLoop() == false;
	});
	
	USplineComponent* MatchingSplineComponent = nullptr;
	if (Context.DataInstanceIdentifier.IsNone())
	{
		if(AllClosedSplineComponents.Num() > 0)
		{
			MatchingSplineComponent = AllClosedSplineComponents[0];
		}
	}
	else
	{
		// When the DataInstanceIdentifier is set, we only care about the closed splines with the given tag
		AllClosedSplineComponents.RemoveAll([DataInstanceIdentifier = Context.DataInstanceIdentifier](USplineComponent* Candidate)
		{
			return Candidate->ComponentHasTag(DataInstanceIdentifier) == false;
		});
		
		// If we find a matching spline component with the specific tag, use i
		if (AllClosedSplineComponents.Num() > 0)
		{
			MatchingSplineComponent = Cast<USplineComponent>(AllClosedSplineComponents[0]);
		}
	}

	if(AllClosedSplineComponents.Num() > 1 && MatchingSplineComponent != nullptr)
	{
		UE_LOGFMT(LogPCG, Warning, "More than one spline component found. Choosing the first available: {0}", MatchingSplineComponent->GetName());
	}

	return MatchingSplineComponent;
}

USplineComponent* FPCGInteractiveToolWorkingData_SplineSurface::GenerateMatchingSplineComponent(const FPCGInteractiveToolWorkingDataContext& Context)
{
	USplineComponent* MatchingSplineComponent = NewObject<USplineComponent>(Context.OwningActor.Get());
	MatchingSplineComponent->SetMobility(Context.OwningActor->GetRootComponent()->GetMobility());
	MatchingSplineComponent->SetupAttachment(Context.OwningActor->GetRootComponent());
	// Transient until Applied. 
	MatchingSplineComponent->SetFlags(RF_Transient);

	if (Context.DataInstanceIdentifier.IsNone() == false)
	{
		MatchingSplineComponent->ComponentTags.Add(Context.DataInstanceIdentifier);
	}

	MatchingSplineComponent->ClearSplinePoints();
	MatchingSplineComponent->bSplineHasBeenEdited = true;
	MatchingSplineComponent->SetClosedLoop(true);

	MatchingSplineComponent->RegisterComponent();
	Context.OwningActor->AddInstanceComponent(MatchingSplineComponent);

	return MatchingSplineComponent;
}
#endif // WITH_EDITOR

void FPCGInteractiveToolWorkingData_Spline::InitializeRuntimeElementData(FPCGContext* Context) const
{
	FPCGInteractiveToolWorkingData::InitializeRuntimeElementData(Context);

	TArray<FPCGTaggedData>& Outputs = Context->OutputData.TaggedData;

	if(SplineComponent.IsValid())
	{
		FPCGTaggedData& Output = Outputs.Emplace_GetRef();
		// We duplicate it so that PCG can take 'ownership'.
		// If not, it can't process references and caches properly
		// Might be relying on the fact it shouldn't access the same object over multiple generations
		// And if we recreate it every time it gets properly managed
		// If it gets dropped from cache, it's expected to be invalid
		UPCGSplineData* SplineData = FPCGContext::NewObject_AnyThread<UPCGSplineData>(Context);
		SplineData->Initialize(SplineComponent.Get());
		Output.Data = SplineData;
#if WITH_EDITOR
		FPCGSelectionKey Key = FPCGSelectionKey::CreateFromObjectPtr(SplineComponent.Get());
		FPCGDynamicTrackingHelper::AddSingleDynamicTrackingKey(Context, MoveTemp(Key), false);
#endif
	}
}

bool FPCGInteractiveToolWorkingData_Spline::IsValid() const
{
	return SplineComponent.IsValid();
}

#if WITH_EDITOR
void FPCGInteractiveToolWorkingData_Volume::InitializeInternal(const FPCGInteractiveToolWorkingDataContext& Context)
{
	Volume = Cast<AVolume>(Context.OwningActor.Get());
	BrushComponent = FindOrCreateBrushComponent(Context);
}

void FPCGInteractiveToolWorkingData_Volume::OnToolStart(const FPCGInteractiveToolWorkingDataContext& Context)
{
	FPCGInteractiveToolWorkingData::OnToolStart(Context);

	if (BrushComponent.IsValid())
	{
		OnToolStartBrushComponent = Cast<UBrushComponent>(StaticDuplicateObject(BrushComponent.Get(), GetTransientPackage()));
	}

	if (Volume.IsValid())
	{
		OnToolStartVolumeTransform = Volume->GetActorTransform();

		if (Volume->BrushBuilder)
		{
			OnToolStartBrushBuilder = DuplicateObject<UBrushBuilder>(Volume->BrushBuilder, GetTransientPackage());
		}
	}
}

void FPCGInteractiveToolWorkingData_Volume::OnToolCancel(const FPCGInteractiveToolWorkingDataContext& Context)
{
	if (BrushComponent.IsValid() && GeneratedResources.GeneratedComponents.Contains(BrushComponent) == false && OnToolStartBrushComponent)
	{
		Volume->SetActorTransform(OnToolStartVolumeTransform);

		if (OnToolStartBrushBuilder)
		{
			// Recreate the brush from the original actor
			UActorFactory::CreateBrushForVolumeActor(Volume.Get(), OnToolStartBrushBuilder);
			OnToolStartBrushBuilder->MarkAsGarbage();
			OnToolStartBrushBuilder = nullptr;
		}

		// Restore the brush component to its previous state
		UEngine::CopyPropertiesForUnrelatedObjects(OnToolStartBrushComponent, BrushComponent.Get());
		OnToolStartBrushComponent->MarkAsGarbage();
		OnToolStartBrushComponent = nullptr;
	}

	FPCGInteractiveToolWorkingData::OnToolCancel(Context);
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

	if(!Context.DataInstanceIdentifier.IsNone())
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
	if (!Context.OwningActor.IsValid())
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
	// Transient until applied
	MatchingBrushComponent->SetFlags(RF_Transient);

	if (!Context.DataInstanceIdentifier.IsNone())
	{
		MatchingBrushComponent->ComponentTags.Add(Context.DataInstanceIdentifier);
	}

	MatchingBrushComponent->RegisterComponent();
	Context.OwningActor->AddInstanceComponent(MatchingBrushComponent);

	return MatchingBrushComponent;
}
#endif

FPCGGraphToolData::FPCGGraphToolData()
	: InitialActorClassToSpawn(AActor::StaticClass())
{

}