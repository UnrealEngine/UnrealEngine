// Copyright Epic Games, Inc. All Rights Reserved.

#include "Layers/CompositeLayerShadowReflection.h"

#include "CompositeActor.h"
#include "Components/PrimitiveComponent.h"
#include "Components/CompositeShadowReflectionCatcherComponent.h"
#include "CompositeRenderTargetPool.h"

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
		ConfigurePrimitivesForHiddenShadowReflectionCatching();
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

	TStaticArray<UCompositeShadowReflectionCatcherComponent*, 2> ShadowReflectionPair;
	ShadowReflectionPair[0] = CompositeActor->FindOrCreateSceneCapture<UCompositeShadowReflectionCatcherComponent>(this, 0, FName("ShadowReflectionCatcher_CG"));
	ShadowReflectionPair[1] = CompositeActor->FindOrCreateSceneCapture<UCompositeShadowReflectionCatcherComponent>(this, 1, FName("ShadowReflectionCatcher_NoCG"));

	FMergePassProxy* Proxy = nullptr;
	FMergePassProxy* DivisionProxy = nullptr;

	bool bValidComponents = true;

	for (const UCompositeShadowReflectionCatcherComponent* Component : ShadowReflectionPair)
	{
		bValidComponents &= IsValid(Component);
	}

	if(bValidComponents)
	{
		// Update hidden actors
		ShadowReflectionPair[1]->HiddenActors = Actors;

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
	
	if (DivisionProxy == nullptr)
	{
		return false;
	}

	FPassInputDeclArray Inputs;
	Inputs.SetNum(FixedNumLayerInputs);
	Inputs[0].Set<const FCompositeCorePassProxy*>(DivisionProxy);
	Inputs[1] = GetDefaultSecondInput(InContext);

	OutProxy = InFrameAllocator.Create<FMergePassProxy>(MoveTemp(Inputs), GetMergeOperation(InContext), TEXT("ShadowRefl Mul"));
	return true;
}

const TArray<AActor*> UCompositeLayerShadowReflection::GetActors() const
{
	return Actors;
}

void UCompositeLayerShadowReflection::SetActors(TArray<AActor*> InActors)
{
	Actors = MoveTemp(InActors);

	ConfigurePrimitivesForHiddenShadowReflectionCatching();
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

	for (AActor* Actor : Actors)
	{
		if (IsValid(Actor))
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

