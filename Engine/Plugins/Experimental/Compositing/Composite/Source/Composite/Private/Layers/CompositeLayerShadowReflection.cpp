// Copyright Epic Games, Inc. All Rights Reserved.

#include "Layers/CompositeLayerShadowReflection.h"

#include "CompositeActor.h"
#include "Components/PrimitiveComponent.h"
#include "Components/CompositeShadowReflectionCatcherComponent.h"

UCompositeLayerShadowReflection::UCompositeLayerShadowReflection(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	Operation = ECompositeCoreMergeOp::Multiply;
	bAutoConfigureActors = true;
}

UCompositeLayerShadowReflection::~UCompositeLayerShadowReflection() = default;

#if WITH_EDITOR
void UCompositeLayerShadowReflection::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.GetMemberPropertyName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bIsEnabled))
	{
		ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>();
		if (IsValid(CompositeActor))
		{
			CompositeActor->ActivateSceneCaptures(this, bIsEnabled);
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Actors))
	{
		if (bAutoConfigureActors)
		{
			ConfigurePrimitivesForShadowReflectionCatching();
		}
	}
}
#endif

bool UCompositeLayerShadowReflection::GetProxy(FTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const
{
	using namespace UE::CompositeCore;
	constexpr int32 NumInputs = 2;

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
		Inputs.SetNum(NumInputs);

		for (int32 Index = 0; Index < NumInputs; ++Index)
		{
			const TObjectPtr<UCompositeShadowReflectionCatcherComponent>& Component = ShadowReflectionPair[Index];
			const FIntPoint& RenderResolution = CompositeActor->RenderResolution;

			FExternalTexture& ExternalTexture = InContext.ExternalTextures.AddDefaulted_GetRef();
			ExternalTexture.Texture = Component->FindOrCreateRenderTarget(RenderResolution.X, RenderResolution.Y);
			ExternalTexture.Metadata.bInvertedAlpha = true;
			ExternalTexture.Metadata.bDistorted = false;
			ExternalTexture.Metadata.Encoding = UE::CompositeCore::EEncoding::Linear;

			int32 TexIndex = InContext.ExternalTextures.Num() - 1;
			Inputs[Index].Set<FPassExternalResourceDesc>({ EXTERNAL_RANGE_START_ID + TexIndex });
		}

		DivisionProxy = InFrameAllocator.Create<FMergePassProxy>(MoveTemp(Inputs));
		DivisionProxy->MergeOp = ECompositeCoreMergeOp::Divide;
		DivisionProxy->bUseLensDistortion = false;
	}
	else
	{
		return false;
	}

	FPassInputDeclArray Inputs;
	Inputs.SetNum(NumInputs);
	// Input 0 to be replaced with shadow reflection
	Inputs[1] = GetDefaultSecondInput(InContext);

	Proxy = InFrameAllocator.Create<FMergePassProxy>(MoveTemp(Inputs));
	Proxy->MergeOp = GetOperation(InContext);
	if (DivisionProxy)
	{
		Proxy->AddSubPasses(0, { DivisionProxy });
	}

	OutProxy = Proxy;
	return true;
}

const TArray<AActor*> UCompositeLayerShadowReflection::GetActors() const
{
	return Actors;
}

void UCompositeLayerShadowReflection::SetActors(TArray<AActor*> InActors)
{
	Actors = MoveTemp(InActors);

	if (bAutoConfigureActors)
	{
		ConfigurePrimitivesForShadowReflectionCatching();
	}
}

void UCompositeLayerShadowReflection::ConfigurePrimitivesForShadowReflectionCatching()
{
	for (AActor* Actor : Actors)
	{
		if (IsValid(Actor))
		{
			if (UPrimitiveComponent* PrimitiveComponent = Actor->GetComponentByClass<UPrimitiveComponent>())
			{
				PrimitiveComponent->SetHiddenInSceneCapture(true);
				PrimitiveComponent->SetAffectIndirectLightingWhileHidden(true);
				PrimitiveComponent->SetCastHiddenShadow(true);
			}
		}
	}
}

