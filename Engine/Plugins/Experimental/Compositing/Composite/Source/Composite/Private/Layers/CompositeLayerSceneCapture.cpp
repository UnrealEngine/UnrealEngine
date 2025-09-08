// Copyright Epic Games, Inc. All Rights Reserved.

#include "Layers/CompositeLayerSceneCapture.h"

#include "CompositeActor.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "CompositeRenderTargetPool.h"
#include "CompositeUtilities.h"
#include "Engine/TextureRenderTarget2D.h"
#include "UObject/Package.h"

UCompositeLayerSceneCapture::UCompositeLayerSceneCapture(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	Operation = ECompositeCoreMergeOp::Over;
	bCustomRenderPass = false;
}

UCompositeLayerSceneCapture::~UCompositeLayerSceneCapture() = default;

void UCompositeLayerSceneCapture::SetEnabled(bool bInEnabled)
{
	Super::SetEnabled(bInEnabled);

	ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>();
	if (IsValid(CompositeActor))
	{
		CompositeActor->ActivateSceneCaptures(this, IsEnabled());
	}
}

void UCompositeLayerSceneCapture::BeginDestroy()
{
	Super::BeginDestroy();

	if (USceneCaptureComponent2D* CaptureComponent = GetSceneCaptureComponent())
	{
		FCompositeRenderTargetPool::Get().ReleaseTarget(CaptureComponent->TextureTarget);
	}
}
	
#if WITH_EDITOR
void UCompositeLayerSceneCapture::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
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
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bCustomRenderPass))
	{
		SetCustomRenderPass(bCustomRenderPass);
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, LayerPasses))
	{
		if (PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayAdd)
		{
			// Always add elements at the start of the array (top of the stack)
			Algo::Rotate(LayerPasses, LayerPasses.Num() - 1);
		}
	}
}
#endif

bool UCompositeLayerSceneCapture::GetProxy(FTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const
{
	using namespace UE::CompositeCore;

	ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>();
	if (!IsValid(CompositeActor))
	{
		return false;
	}

	USceneCaptureComponent2D* CaptureComponent = GetSceneCaptureComponent();
	if (!IsValid(CaptureComponent))
	{
		return false;
	}

	FCompositeRenderTargetPool::Get().ConditionalAcquireTarget(CaptureComponent, CaptureComponent->TextureTarget, GetRenderResolution());

	FExternalTexture& ExternalTexture = InContext.ExternalTextures.AddDefaulted_GetRef();
	ExternalTexture.Texture = CaptureComponent->TextureTarget;
	ExternalTexture.Metadata.bInvertedAlpha = true;
	ExternalTexture.Metadata.bDistorted = CaptureComponent->ShowFlags.LensDistortion;
	ExternalTexture.Metadata.Encoding = UE::CompositeCore::EEncoding::Linear;

	const int32 TexIndex = InContext.ExternalTextures.Num() - 1;
	FPassInputDecl PassInput;
	PassInput.Set<FPassExternalResourceDesc>({ EXTERNAL_RANGE_START_ID + TexIndex });

	AddChildPasses(PassInput, InContext, InFrameAllocator, LayerPasses);

	FPassInputDeclArray Inputs;
	Inputs.SetNum(FixedNumLayerInputs);
	Inputs[0] = PassInput;
	Inputs[1] = GetDefaultSecondInput(InContext);

	OutProxy = InFrameAllocator.Create<FMergePassProxy>(MoveTemp(Inputs), GetMergeOperation(InContext), TEXT("SceneCapture"), ELensDistortionHandling::Disabled);
	return true;
}

const TArray<TSoftObjectPtr<AActor>> UCompositeLayerSceneCapture::GetActors() const
{
	return Actors;
}

void UCompositeLayerSceneCapture::SetActors(TArray<TSoftObjectPtr<AActor>> InActors)
{
	USceneCaptureComponent2D* SceneCaptureComponent = GetSceneCaptureComponent();
	if (IsValid(SceneCaptureComponent))
	{
		// First, we empty show-only actors since our previous logic used them
		SceneCaptureComponent->ShowOnlyActors.Empty();

		TArray<TWeakObjectPtr<UPrimitiveComponent>> ShowOnlyComponents;
		ShowOnlyComponents.Reserve(InActors.Num());

		for (const TSoftObjectPtr<AActor>& SoftActor : InActors)
		{
			if (const AActor* Actor = SoftActor.Get())
			{
				for (UActorComponent* Component : Actor->GetComponents())
				{
					if (UPrimitiveComponent* PrimitiveComponent = Cast<UPrimitiveComponent>(Component))
					{
						ShowOnlyComponents.Add(PrimitiveComponent);
					}
				}
			}
		}

		SceneCaptureComponent->ShowOnlyComponents = ShowOnlyComponents;
	}

	Actors = MoveTemp(InActors);
}

bool UCompositeLayerSceneCapture::IsCustomRenderPass() const
{
	return bCustomRenderPass;
}

void UCompositeLayerSceneCapture::SetCustomRenderPass(bool bInIsFastRenderPass)
{
	bCustomRenderPass = bInIsFastRenderPass;

	USceneCaptureComponent2D* SceneCaptureComponent = GetSceneCaptureComponent();
	if (IsValid(SceneCaptureComponent))
	{
		if (bCustomRenderPass)
		{
			SceneCaptureComponent->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
			SceneCaptureComponent->bRenderInMainRenderer = true;
		}
		else
		{
			SceneCaptureComponent->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR;
			SceneCaptureComponent->bRenderInMainRenderer = false;
		}
	}
}

USceneCaptureComponent2D* UCompositeLayerSceneCapture::GetSceneCaptureComponent() const
{
	ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>();
	if (IsValid(CompositeActor))
	{
		return CompositeActor->FindOrCreateSceneCapture<USceneCaptureComponent2D>(this);
	}

	return nullptr;
}

