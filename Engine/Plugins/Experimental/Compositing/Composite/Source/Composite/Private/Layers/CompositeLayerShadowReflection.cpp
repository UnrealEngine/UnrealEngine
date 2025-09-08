// Copyright Epic Games, Inc. All Rights Reserved.

#include "Layers/CompositeLayerShadowReflection.h"

#include "CompositeActor.h"
#include "Components/PrimitiveComponent.h"
#include "Components/CompositeShadowReflectionCatcherComponent.h"
#include "CompositeRenderTargetPool.h"
#include "Containers/StaticArray.h"

UCompositeLayerShadowReflection::UCompositeLayerShadowReflection(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	Operation = ECompositeCoreMergeOp::Multiply;
	AutoConfigureActors = ECompositeHiddenInSceneCaptureConfiguration::None;
}

UCompositeLayerShadowReflection::~UCompositeLayerShadowReflection() = default;

void UCompositeLayerShadowReflection::SetEnabled(bool bInEnabled)
{
	Super::SetEnabled(bInEnabled);

	ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>();
	if (IsValid(CompositeActor))
	{
		CompositeActor->ActivateSceneCaptures(this, IsEnabled());
	}
}

void UCompositeLayerShadowReflection::BeginDestroy()
{
	Super::BeginDestroy();

	if (USceneCaptureComponent2D* CaptureComponent = CachedSceneCapture_CG.Get())
	{
		FCompositeRenderTargetPool::Get().ReleaseTarget(CaptureComponent->TextureTarget);
	}
	if (USceneCaptureComponent2D* CaptureComponent = CachedSceneCapture_NoCG.Get())
	{
		FCompositeRenderTargetPool::Get().ReleaseTarget(CaptureComponent->TextureTarget);
	}
}

#if WITH_EDITOR
void UCompositeLayerShadowReflection::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.GetMemberPropertyName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bIsEnabled))
	{
		SetEnabled(bIsEnabled);
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Actors))
	{
		SetActors(MoveTemp(Actors));
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, AutoConfigureActors))
	{
		ConfigurePrimitivesForHiddenShadowReflectionCatching();
	}
}
#endif

bool UCompositeLayerShadowReflection::GetProxy(FTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const
{
	using namespace UE::CompositeCore;

	ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>();
	if (!IsValid(CompositeActor))
	{
		return false;
	}

	CachedSceneCapture_CG = FindOrCreateSceneCapture_CG(*CompositeActor);
	CachedSceneCapture_NoCG = FindOrCreateSceneCapture_NoCG(*CompositeActor);

	// Cached scene captures are now expected to be valid, early out if not.
	if (!ensure(CachedSceneCapture_CG.IsValid() && CachedSceneCapture_NoCG.IsValid()))
	{
		return false;
	}

	FMergePassProxy* DivisionProxy = nullptr;

	{
		// Setup division proxy
		TStaticArray<UCompositeShadowReflectionCatcherComponent*, 2> ShadowReflectionPair;
		ShadowReflectionPair[0] = CachedSceneCapture_CG.Get();
		ShadowReflectionPair[1] = CachedSceneCapture_NoCG.Get();

		FPassInputDeclArray Inputs;
		Inputs.SetNum(2);

		for (int32 Index = 0; Index < 2; ++Index)
		{
			const TObjectPtr<UCompositeShadowReflectionCatcherComponent>& Component = ShadowReflectionPair[Index];
			FCompositeRenderTargetPool::Get().ConditionalAcquireTarget(Component, Component->TextureTarget, GetRenderResolution());

			FExternalTexture& ExternalTexture = InContext.ExternalTextures.AddDefaulted_GetRef();
			ExternalTexture.Texture = Component->TextureTarget;
			ExternalTexture.Metadata.bInvertedAlpha = true;
			ExternalTexture.Metadata.bDistorted = Component->ShowFlags.LensDistortion;
			ExternalTexture.Metadata.Encoding = UE::CompositeCore::EEncoding::Linear;

			int32 TexIndex = InContext.ExternalTextures.Num() - 1;
			Inputs[Index].Set<FPassExternalResourceDesc>({ EXTERNAL_RANGE_START_ID + TexIndex });
		}

		DivisionProxy = InFrameAllocator.Create<FMergePassProxy>(MoveTemp(Inputs), ECompositeCoreMergeOp::Divide, TEXT("ShadowRefl Div"), ELensDistortionHandling::Disabled);
	}

	FPassInputDeclArray Inputs;
	Inputs.SetNum(FixedNumLayerInputs);
	Inputs[0].Set<const FCompositeCorePassProxy*>(DivisionProxy);
	Inputs[1] = GetDefaultSecondInput(InContext);

	OutProxy = InFrameAllocator.Create<FMergePassProxy>(MoveTemp(Inputs), GetMergeOperation(InContext), TEXT("ShadowRefl Mul"));
	return true;
}

const TArray<TSoftObjectPtr<AActor>> UCompositeLayerShadowReflection::GetActors() const
{
	return Actors;
}

void UCompositeLayerShadowReflection::SetActors(TArray<TSoftObjectPtr<AActor>> InActors)
{
	Actors = MoveTemp(InActors);

	ConfigurePrimitivesForHiddenShadowReflectionCatching();

	ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>();
	if (!IsValid(CompositeActor))
	{
		return;
	}

	if (!CachedSceneCapture_NoCG.IsValid())
	{
		CachedSceneCapture_NoCG = FindOrCreateSceneCapture_NoCG(*CompositeActor);
	}

	// Early exit if the cached scene depth capture is still not valid
	if (!ensure(CachedSceneCapture_NoCG.IsValid()))
	{
		return;
	}

	// First, we empty hidden actors since our previous logic used them
	CachedSceneCapture_NoCG->HiddenActors.Empty();

	// Update hidden components
	TArray<TWeakObjectPtr<UPrimitiveComponent> > HiddenComponents;
	HiddenComponents.Reserve(Actors.Num());

	for (const TSoftObjectPtr<AActor>& SoftActor : Actors)
	{
		if (const AActor* Actor = SoftActor.Get())
		{
			for (UActorComponent* Component : Actor->GetComponents())
			{
				if (UPrimitiveComponent* PrimitiveComponent = Cast<UPrimitiveComponent>(Component))
				{
					HiddenComponents.Add(PrimitiveComponent);
				}
			}
		}
	}

	CachedSceneCapture_NoCG->HiddenComponents = HiddenComponents;
}

void UCompositeLayerShadowReflection::ConfigurePrimitivesForHiddenShadowReflectionCatching()
{
	bool bHideActorsInSceneCapture = false;

	switch (AutoConfigureActors)
	{
	case ECompositeHiddenInSceneCaptureConfiguration::None:
		return;
	case ECompositeHiddenInSceneCaptureConfiguration::Hidden:
		bHideActorsInSceneCapture = true;
		break;
	case ECompositeHiddenInSceneCaptureConfiguration::Visible:
	default:
		break;
	}

	for (TSoftObjectPtr<AActor>& Actor : Actors)
	{
		if (Actor.IsValid())
		{
			if (UPrimitiveComponent* PrimitiveComponent = Actor->GetComponentByClass<UPrimitiveComponent>())
			{
				PrimitiveComponent->SetHiddenInSceneCapture(bHideActorsInSceneCapture);
				PrimitiveComponent->SetAffectIndirectLightingWhileHidden(bHideActorsInSceneCapture);
				PrimitiveComponent->SetCastHiddenShadow(bHideActorsInSceneCapture);
			}
		}
	}
}

UCompositeShadowReflectionCatcherComponent* UCompositeLayerShadowReflection::FindOrCreateSceneCapture_CG(ACompositeActor& InOuter) const
{
	return InOuter.FindOrCreateSceneCapture<UCompositeShadowReflectionCatcherComponent>(this, 0, FName("ShadowReflectionCatcher_CG"));
}

UCompositeShadowReflectionCatcherComponent* UCompositeLayerShadowReflection::FindOrCreateSceneCapture_NoCG(ACompositeActor& InOuter) const
{
	return InOuter.FindOrCreateSceneCapture<UCompositeShadowReflectionCatcherComponent>(this, 1, FName("ShadowReflectionCatcher_NoCG"));
}

