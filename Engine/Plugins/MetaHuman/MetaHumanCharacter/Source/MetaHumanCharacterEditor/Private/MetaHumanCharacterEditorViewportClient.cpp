// Copyright Epic Games, Inc.All Rights Reserved.

#include "MetaHumanCharacterEditorViewportClient.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorLog.h"
#include "MetaHumanCharacterEditorActorInterface.h"
#include "MetaHumanCharacterEditorSettings.h"
#include "PreviewScene.h"
#include "SceneView.h"
#include "ContentStreaming.h"
#include "Components/SkeletalMeshComponent.h"
#include "EngineUtils.h"
#include "Engine/Light.h"
#include "Components/LightComponent.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
FMetaHumanCharacterViewportClient::FMetaHumanCharacterViewportClient(
	FEditorModeTools* InModeTools, 
	FPreviewScene* InPreviewScene,
	TWeakInterfacePtr<IMetaHumanCharacterEditorActorInterface> InEditingActor,
	TWeakObjectPtr<UMetaHumanCharacter> InCharacter)
	: FEditorViewportClient{ InModeTools, InPreviewScene }
	, WeakCharacterActor{InEditingActor}
	, WeakCharacter{InCharacter}
	, bIsViewportFramed{false}
	, AutoSelectedFrame{EMetaHumanCharacterCameraFrame::Face}
	, LastSelectedFrame{EMetaHumanCharacterCameraFrame::Auto}
{
	// The real time override is required to make sure the world ticks while the viewport is not active
	// or this requires the user to interact with the viewport to get up to date lighting and textures
	AddRealtimeOverride(true, NSLOCTEXT("FMetaHumanCharacterViewportClient", "RealTimeOverride", "MetaHumanCharacterRealTimeOverride"));
	SetRealtime(true);

	// This is done in order to enable Advanced Post Process effects that are disabled in FPreviewScene that we use 
	EngineShowFlags.EnableAdvancedFeatures();

	// TODO: Find a better way to hide icons, probably just setting some of the flags. 
	// I tried this by setting flags like collision, bounds, some lighting, icons but it wasn't successful so I'll get back to tidy this
	SetGameView(true);

	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();
	check(Settings);

	FEditorViewportClient::SetCameraSpeedScalar(0.7f);
	FEditorViewportClient::SetCameraSpeedSetting(Settings->CameraSpeed);

	// Allow closeups of the face without clipping
	OverrideNearClipPlane(1.0f);

	EngineShowFlags.SetDepthOfField(true);

	ChangeRenderQuality(InCharacter.Get()->ViewportSettings.RenderingQuality);
}

void FMetaHumanCharacterViewportClient::Tick(float InDeltaSeconds)
{
	FEditorViewportClient::Tick(InDeltaSeconds);

	if (!GIntraFrameDebuggingGameThread && GetPreviewScene() != nullptr)
	{
		GetPreviewScene()->GetWorld()->Tick(LEVELTICK_ViewportsOnly, InDeltaSeconds);
	}

	if (!bIsViewportFramed && Viewport->GetSizeXY().X > 0 && Viewport->GetSizeXY().Y > 0)
	{
		if (UMetaHumanCharacter* Character = WeakCharacter.Get())
		{
			// initial focus on the camera frame as stored in the character
			FocusOnSelectedFrame(Character->ViewportSettings.CameraFrame, /*bInRotate*/ true);
		}
		bIsViewportFramed = true;
	}
}

bool FMetaHumanCharacterViewportClient::InputAxis(const FInputKeyEventArgs& Args)
{
	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();
	check(Settings);

	const float AdjustedMoveDelta = Args.AmountDepressed * Settings->MouseSensitivityModifier;
	FInputKeyEventArgs ModifiedArgs = Args;
	ModifiedArgs.AmountDepressed = AdjustedMoveDelta;
	
	return FEditorViewportClient::InputAxis(ModifiedArgs);
}

bool FMetaHumanCharacterViewportClient::InputKey(const FInputKeyEventArgs& InEventArgs)
{
	if (InEventArgs.Key == EKeys::F && InEventArgs.Event == IE_Pressed)
	{
		if (UMetaHumanCharacter* Character = WeakCharacter.Get())
		{
			FocusOnSelectedFrame(Character->ViewportSettings.CameraFrame, /*bInRotate*/ Viewport->KeyState(EKeys::LeftShift) || Viewport->KeyState(EKeys::RightShift));
			return true;
		}
	}
	TUniquePtr<FViewportCameraTransform> PreViewTransform;
	if (InEventArgs.Key == EKeys::MouseScrollUp)
	{
		// make sure orbit camera is used
		ToggleOrbitCamera(true);
		PreViewTransform = MakeUnique<FViewportCameraTransform>(GetViewTransform());
	}
	const bool Success = FEditorViewportClient::InputKey(InEventArgs);
	if (PreViewTransform && bUsingOrbitCamera)
	{
		// ensure mouse wheel scrolling stops at minimum distance
		float MinDist = 35.0f;
		float PreDist = (PreViewTransform->GetLookAt() - PreViewTransform->GetLocation()).Length();
		float PostDist = (GetViewTransform().GetLookAt() - GetViewTransform().GetLocation()).Length();
		if (PostDist > PreDist || PostDist < MinDist)
		{
			GetViewTransform() = *PreViewTransform;
			FVector Offset = GetViewTransform().GetLocation() - GetViewTransform().GetLookAt();
			FVector OffsetNormalized = Offset.GetSafeNormal();
			GetViewTransform().SetLocation(GetViewTransform().GetLookAt() + OffsetNormalized * MinDist);
		}

	}
	return Success;
}

bool FMetaHumanCharacterViewportClient::ShouldOrbitCamera() const
{
	return true;
}

void FMetaHumanCharacterViewportClient::OverridePostProcessSettings(FSceneView& View)
{
	View.OverridePostProcessSettings(PostProcessSettings, /* Blending Weight */ 1.0f);
	Invalidate();
}

void FMetaHumanCharacterViewportClient::SetupViewForRendering(FSceneViewFamily& InViewFamily, FSceneView& InOutView)
{
	FEditorViewportClient::SetupViewForRendering(InViewFamily, InOutView);

	// Set the streaming boost based on the character editor project settings to allow streaming of textures even with low FoV values
	const int32 StreamingBoost = GetDefault<UMetaHumanCharacterEditorSettings>()->TextureStreamingBoost;
	const float SizeX = InOutView.UnscaledViewRect.Width();
	const float FOVScreenSize = SizeX / FMath::Tan(FMath::DegreesToRadians(ViewFOV * 0.5f));
	IStreamingManager::Get().AddViewInformation(InOutView.ViewMatrices.GetViewOrigin(), SizeX, FOVScreenSize, StreamingBoost);
}

void FMetaHumanCharacterViewportClient::SetAutoFocusToSelectedFrame(EMetaHumanCharacterCameraFrame SelectedFrame, bool bInRotate)
{
	if (SelectedFrame != EMetaHumanCharacterCameraFrame::Auto)
	{
		AutoSelectedFrame = SelectedFrame;

		if (AutoSelectedFrame != LastSelectedFrame)
		{
			if (UMetaHumanCharacter* Character = WeakCharacter.Get())
			{
				if (Character->ViewportSettings.CameraFrame == EMetaHumanCharacterCameraFrame::Auto)
				{
					FocusOnSelectedFrame(Character->ViewportSettings.CameraFrame, bInRotate);
				}
			}
		}
	}
}

void FMetaHumanCharacterViewportClient::FocusOnSelectedFrame(EMetaHumanCharacterCameraFrame SelectedFrame, bool bInRotate)
{
	if (UMetaHumanCharacter* Character = WeakCharacter.Get())
	{
		if (Character->ViewportSettings.CameraFrame != SelectedFrame)
		{
			Character->ViewportSettings.CameraFrame = SelectedFrame;
			Character->MarkPackageDirty();
		}
	}

	// make sure the viewport is in orbit camera mode
	ToggleOrbitCamera(true);

	if (SelectedFrame == EMetaHumanCharacterCameraFrame::Auto)
	{
		SelectedFrame = AutoSelectedFrame;
	}
	LastSelectedFrame = SelectedFrame;

	switch (SelectedFrame)
	{
	case EMetaHumanCharacterCameraFrame::Face:
		if (bInRotate)
		{
			SetViewRotation(FRotator{ 0, 180, 0 });
		}
		FocusOnFace(0.75f, FVector{ 0, 0, 0.4 }, /*bInInstant*/false);
		break;
	case EMetaHumanCharacterCameraFrame::Body:
		if (bInRotate)
		{
			SetViewRotation(FRotator{ 0, 180, 0 });
		}
		FocusOnBody(0.9f, FVector{ 0, 0, 0 }, /*bInInstant*/false);
		break;
	case EMetaHumanCharacterCameraFrame::Far:
		if (bInRotate)
		{
			SetViewRotation(FRotator{ 0, 180, 0 });
		}
		FocusOnBody(1.25f, FVector{ 0, 0, 0 }, /*bInInstant*/false);
		break;
	default:
		break;
	}
}

void FMetaHumanCharacterViewportClient::ChangeRenderQuality(EMetaHumanCharacterRenderingQuality InRenderQuality)
{
	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();
	check(Settings);

	switch (InRenderQuality)
	{
		//TODO : Discuss about these options with someone from tech art and what should be applied, this is more like a skeleton
		case(EMetaHumanCharacterRenderingQuality::Medium):

			PostProcessSettings = Settings->DefaultRenderingQualities[EMetaHumanCharacterRenderingQuality::Medium];
			SetTransmissionForAllLights(false);

			EngineShowFlags.SetDynamicShadows(false);
			EngineShowFlags.SetSubsurfaceScattering(false);
			EngineShowFlags.SetGlobalIllumination(false);
			EngineShowFlags.SetLumenGlobalIllumination(false);
			EngineShowFlags.SetLumenReflections(false);

			SetPreviewingScreenPercentage(true);
			SetPreviewScreenPercentage(50);
			
			break;

		case(EMetaHumanCharacterRenderingQuality::High):

			PostProcessSettings = Settings->DefaultRenderingQualities[EMetaHumanCharacterRenderingQuality::High];

			SetTransmissionForAllLights(true);

			EngineShowFlags.SetDynamicShadows(true);
			EngineShowFlags.SetSubsurfaceScattering(true);
			EngineShowFlags.SetGlobalIllumination(false);
			EngineShowFlags.SetLumenGlobalIllumination(true);
			EngineShowFlags.SetLumenReflections(true);

			SetPreviewingScreenPercentage(true);
			SetPreviewScreenPercentage(70);

			break;

		case(EMetaHumanCharacterRenderingQuality::Epic):

			PostProcessSettings = Settings->DefaultRenderingQualities[EMetaHumanCharacterRenderingQuality::Epic];

			SetTransmissionForAllLights(true);

			EngineShowFlags.SetDynamicShadows(true);
			EngineShowFlags.SetSubsurfaceScattering(true);
			EngineShowFlags.SetGlobalIllumination(true);
			EngineShowFlags.SetLumenGlobalIllumination(true);
			EngineShowFlags.SetLumenReflections(true);

			SetPreviewingScreenPercentage(true);
			SetPreviewScreenPercentage(100);

			break;

		default:

			break;
	}
}

void FMetaHumanCharacterViewportClient::SetTransmissionForAllLights(bool bTransmissionEnabled)
{
	UWorld* World = GetPreviewScene()->GetWorld();
	if(World)
	{
		for(TActorIterator<ALight> LightIt(World); LightIt; ++LightIt)
		{
			ALight* Light = *LightIt;
			ULightComponent* LightComp = Light->GetLightComponent();

			if(LightComp)
			{
				LightComp->bTransmission = bTransmissionEnabled;
				LightComp->MarkRenderStateDirty();
			}
		}
	}
}

void FMetaHumanCharacterViewportClient::FocusOnFace(float InDistanceScale, const FVector& InOffset, bool bInInstant)
{
	if (IMetaHumanCharacterEditorActorInterface* CharacterActor = WeakCharacterActor.Get())
	{
		FBoxSphereBounds FaceBounds = CharacterActor->GetFaceComponent()->Bounds;
		FaceBounds.Origin += FaceBounds.BoxExtent * InOffset;
		FaceBounds = FaceBounds.ExpandBy((InDistanceScale - 1.0f) * FaceBounds.SphereRadius);
		FocusViewportOnBox(FaceBounds.GetBox(), bInInstant);
	}
}

void FMetaHumanCharacterViewportClient::FocusOnBody(float InDistanceScale, const FVector& InOffset, bool bInInstant)
{
	if (IMetaHumanCharacterEditorActorInterface* CharacterActor = WeakCharacterActor.Get())
	{
		FBoxSphereBounds BodyBounds = CharacterActor->GetBodyComponent()->Bounds;
		BodyBounds.Origin += BodyBounds.BoxExtent * InOffset;
		BodyBounds = BodyBounds.ExpandBy((InDistanceScale - 1.0f) * BodyBounds.SphereRadius);
		FocusViewportOnBox(BodyBounds.GetBox(), bInInstant);
	}
}

void FMetaHumanCharacterViewportClient::SetViewportWidget(const TWeakPtr<SEditorViewport>& InEditorViewportWidget)
{
	EditorViewportWidget = InEditorViewportWidget;
}

void FMetaHumanCharacterViewportClient::Draw(FViewport* InViewport, FCanvas* InCanvas)
{
	FEditorViewportClient::Draw(InViewport, InCanvas);

	if (InCanvas)
	{
		if (WeakCharacter.Get())
		{
			FString Text = TEXT("RigState: Unavailable");
			FLinearColor Color = FLinearColor::White;
			if (WeakCharacter.Get()->HasFaceDNA())
			{
				Text = TEXT("RigState: Preview");
			}
			const int32 X = InViewport->GetSizeXY().X - 200;
			const int32 Y = 20;

			FCanvasTextItem TextItem(FVector2D(X, Y), FText::FromString(Text), GEngine->GetLargeFont(), Color);
			TextItem.Scale = FVector2D(1.5f, 1.5f); 
			InCanvas->DrawItem(TextItem);
		}

		if (!ViewportMessage.IsEmpty())
		{
			FLinearColor Color = FLinearColor::Gray;
			const int32 X = 20;
			const int32 Y = 20;

			FCanvasTextItem TextItem(FVector2D(X, Y), ViewportMessage, GEngine->GetLargeFont(), Color);
			InCanvas->DrawItem(TextItem);
		}
	}
}

void FMetaHumanCharacterViewportClient::ClearViewportMessage()
{
	ViewportMessage = FText();
}

void FMetaHumanCharacterViewportClient::SetViewportMessage(const FText& InText)
{
	ViewportMessage = InText;
}
