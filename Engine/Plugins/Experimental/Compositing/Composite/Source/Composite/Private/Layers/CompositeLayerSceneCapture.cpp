// Copyright Epic Games, Inc. All Rights Reserved.

#include "Layers/CompositeLayerSceneCapture.h"

#include "CompositeActor.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent2D.h"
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

#if WITH_EDITOR
void UCompositeLayerSceneCapture::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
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
		SetActors(MoveTemp(Actors));
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bCustomRenderPass))
	{
		SetCustomRenderPass(bCustomRenderPass);
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Postprocessing))
	{
		if (PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayAdd)
		{
			// Always add elements at the start of the array (top of the stack)
			Algo::Rotate(Postprocessing, Postprocessing.Num() - 1);
		}
	}
}
#endif

bool UCompositeLayerSceneCapture::GetProxy(FTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const
{
	using namespace UE::CompositeCore;
	constexpr int32 NumInputs = 2;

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

	if (!IsValid(CaptureComponent->TextureTarget))
	{
		const FIntPoint& RenderResolution = CompositeActor->RenderResolution;

		const FName RTName = MakeUniqueObjectName(GetTransientPackage(), UTextureRenderTarget2D::StaticClass(), TEXT("CompositeCaptureRT"));
		CaptureComponent->TextureTarget = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), RTName, RF_Transient);
		CaptureComponent->TextureTarget->SizeX = RenderResolution.X;
		CaptureComponent->TextureTarget->SizeY = RenderResolution.Y;
		CaptureComponent->TextureTarget->RenderTargetFormat = ETextureRenderTargetFormat::RTF_RGBA16f;
		CaptureComponent->TextureTarget->bForceLinearGamma = true;
		//CaptureComponent->TextureTarget->bSupportsUAV = true;

		CaptureComponent->TextureTarget->UpdateResource();
	}

	FExternalTexture& ExternalTexture = InContext.ExternalTextures.AddDefaulted_GetRef();
	ExternalTexture.Texture = CaptureComponent->TextureTarget;
	ExternalTexture.Metadata.bInvertedAlpha = true;
	ExternalTexture.Metadata.bDistorted = false;
	ExternalTexture.Metadata.Encoding = UE::CompositeCore::EEncoding::Linear;

	FPassInputDeclArray Inputs;
	Inputs.SetNum(NumInputs);

	const int32 TexIndex = InContext.ExternalTextures.Num() - 1;
	Inputs[0].Set<FPassExternalResourceDesc>({ EXTERNAL_RANGE_START_ID + TexIndex });
	Inputs[1] = GetDefaultSecondInput(InContext);

	// Copy for subpasses before we move the declared inputs
	FPassInputDecl BaseInput0 = Inputs[0];

	FMergePassProxy* Proxy = InFrameAllocator.Create<FMergePassProxy>(MoveTemp(Inputs));
	Proxy->MergeOp = GetOperation(InContext);

	if (!Postprocessing.IsEmpty())
	{
		TArray<const FCompositeCorePassProxy*> SubPassProxies;
		SubPassProxies.Reserve(Postprocessing.Num());

		bool bFirstValidPass = true;

		// Iterate backwards so that lower passes in the UI are executed first
		for (int32 PassIndex = Postprocessing.Num() - 1; PassIndex >= 0; --PassIndex)
		{
			const TObjectPtr<UCompositePassBase>& SubPass = Postprocessing[PassIndex];

			if (IsValid(SubPass) && SubPass->IsActive())
			{
				FPassInputDecl PassInput;
				if (bFirstValidPass)
				{
					PassInput = BaseInput0;
					bFirstValidPass = false;
				}
				else
				{
					// Default input from previous pass
					PassInput.Set<FPassInternalResourceDesc>({});
				}

				FCompositeCorePassProxy* SubPassProxy;
				if (SubPass->GetProxy(PassInput, InFrameAllocator, SubPassProxy))
				{
					SubPassProxies.Add(SubPassProxy);
				}
			}
		}

		// Apply sub-passes overriding the first input
		Proxy->AddSubPasses(0, SubPassProxies);
	}

	OutProxy = Proxy;
	return true;
}

const TArray<AActor*> UCompositeLayerSceneCapture::GetActors() const
{
	return Actors;
}

void UCompositeLayerSceneCapture::SetActors(TArray<AActor*> InActors)
{
	USceneCaptureComponent2D* SceneCaptureComponent = GetSceneCaptureComponent();
	if (IsValid(SceneCaptureComponent))
	{
		SceneCaptureComponent->ShowOnlyActors = InActors;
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

