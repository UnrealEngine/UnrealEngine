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


FMetaHumanCharacterViewportClient::FMetaHumanCharacterViewportClient(
	FEditorModeTools* InModeTools, 
	FPreviewScene* InPreviewScene, 
	TWeakInterfacePtr<IMetaHumanCharacterEditorActorInterface> InEditingActor,
	TWeakObjectPtr<UMetaHumanCharacter> InCharacter)
	: FEditorViewportClient{ InModeTools, InPreviewScene }
	, WeakCharacterActor{InEditingActor}
	, WeakCharacter{InCharacter}
{
	// The real time override is required to make sure the world ticks while the viewport is not active
	// or this requires the user to interact with the viewport to get up to date lighting and textures
	AddRealtimeOverride(true, NSLOCTEXT("FMetaHumanCharacterViewportClient", "RealTimeOverride", "MetaHumanCharacterRealTimeOverride"));
	SetRealtime(true);

	// TODO: Find a better way to hide icons, probably just setting some of the flags. 
	// I tried this by setting flags like collision, bounds, some lighting, icons but it wasn't successful so I'll get back to tidy this
	SetGameView(true);

	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();
	check(Settings);

	FEditorViewportClient::SetCameraSpeedScalar(0.7f);
	FEditorViewportClient::SetCameraSpeedSetting(Settings->CameraSpeed);

	ChangeRenderQuality(InCharacter.Get()->ViewportSettings.RenderingQuality);
	SetPreviewingScreenPercentage(true);
	SetPreviewScreenPercentage(70);
}

static int32 NumTick = 0;

void FMetaHumanCharacterViewportClient::Tick(float InDeltaSeconds)
{
	FEditorViewportClient::Tick(InDeltaSeconds);

	if (!GIntraFrameDebuggingGameThread && GetPreviewScene() != nullptr)
	{
		GetPreviewScene()->GetWorld()->Tick(LEVELTICK_ViewportsOnly, InDeltaSeconds);
	}
}

bool FMetaHumanCharacterViewportClient::InputAxis(const FInputKeyEventArgs& Args)
{
	if (UMetaHumanCharacter* Character = WeakCharacter.Get())
	{
		if (Character->ViewportSettings.CameraFrame != EMetaHumanCharacterCameraFrame::Auto)
		{
			Character->ViewportSettings.CameraFrame = EMetaHumanCharacterCameraFrame::Auto;
			Character->MarkPackageDirty();
		}
	}
	
	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();
	check(Settings);

	const float AdjustedMoveDelta = Args.AmountDepressed * Settings->MouseSensitivityModifier;
	FInputKeyEventArgs ModifiedArgs = Args;
	ModifiedArgs.AmountDepressed = AdjustedMoveDelta;
	
	return FEditorViewportClient::InputAxis(ModifiedArgs);
}

void FMetaHumanCharacterViewportClient::OverridePostProcessSettings(FSceneView& View)
{
	View.OverridePostProcessSettings(PostProcessSettings, /* Blending Weight */ 1.0f);
	// View.bAllosRayTracing = true / false;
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

void FMetaHumanCharacterViewportClient::FocusOnSelectedFrame(EMetaHumanCharacterCameraFrame SelectedFrame)
{
	if (UMetaHumanCharacter* Character = WeakCharacter.Get())
	{
		if (Character->ViewportSettings.CameraFrame != SelectedFrame)
		{
			Character->ViewportSettings.CameraFrame = SelectedFrame;
			Character->MarkPackageDirty();
		}
	}

	FVector CurrentLoc = GetViewLocation();
	switch (SelectedFrame)
	{
	case EMetaHumanCharacterCameraFrame::Face:
		SetViewRotation(FRotator{ 3, -90, 0 });
		FocusOnFace();

		CurrentLoc = GetViewLocation();
		SetViewLocation(FVector{ CurrentLoc.X, CurrentLoc.Y - 75, CurrentLoc.Z + 10 });
		break;
	case EMetaHumanCharacterCameraFrame::Body:
		SetViewRotation(FRotator{ 3, -90, 0 });
		FocusOnBody();
		CurrentLoc = GetViewLocation();
		SetViewLocation(FVector{ CurrentLoc.X, CurrentLoc.Y - 60, CurrentLoc.Z + 5 });
		break;
	case EMetaHumanCharacterCameraFrame::Far:
		SetViewLocation(FVector{ 3, 1500, 245 });
		SetViewRotation(FRotator{ -3, -90, 0 });
		SetLookAtLocation(FVector{ 3, -305, 150 });
		break;
	default:
		break;
	}
}

void FMetaHumanCharacterViewportClient::ChangeRenderQuality(EMetaHumanCharacterRenderingQuality InRenderQuality)
{
	PostProcessSettings.bOverride_BloomIntensity = true;
	PostProcessSettings.bOverride_BloomThreshold = true;

	PostProcessSettings.bOverride_ScreenSpaceReflectionIntensity = true;
	PostProcessSettings.bOverride_ScreenSpaceReflectionQuality = true;
	PostProcessSettings.bOverride_ScreenSpaceReflectionMaxRoughness = true;

	PostProcessSettings.bOverride_DepthOfFieldScale = true;

	PostProcessSettings.bOverride_MotionBlurAmount = true;

	PostProcessSettings.bOverride_RayTracingAO = true;

	EngineShowFlags.SetDepthOfField(true);
	EngineShowFlags.SetAmbientOcclusion(true);

	switch (InRenderQuality)
	{
		//TODO : Discuss about these options with someone from tech art and what should be applied, this is more like a skeleton
		case(EMetaHumanCharacterRenderingQuality::Medium):
			
			PostProcessSettings.BloomIntensity = 3.0f;
			PostProcessSettings.BloomThreshold = -1;

			PostProcessSettings.ScreenSpaceReflectionIntensity = 50.0f;
			PostProcessSettings.ScreenSpaceReflectionQuality = 50.0f;
			PostProcessSettings.ScreenSpaceReflectionMaxRoughness = 0.4f;

			PostProcessSettings.DepthOfFieldScale = 0.5f;

			PostProcessSettings.MotionBlurAmount = 0.5f;

			PostProcessSettings.RayTracingAO = 0;

			EngineShowFlags.SetDynamicShadows(false);
			EngineShowFlags.SetBloom(true);
			EngineShowFlags.SetSubsurfaceScattering(false);
			EngineShowFlags.SetGlobalIllumination(false);

			break;

		case(EMetaHumanCharacterRenderingQuality::High):
		
			PostProcessSettings.BloomIntensity = 5.0f;
			PostProcessSettings.BloomThreshold = 0;

			PostProcessSettings.ScreenSpaceReflectionIntensity = 70.0f;
			PostProcessSettings.ScreenSpaceReflectionQuality = 70.0f;
			PostProcessSettings.ScreenSpaceReflectionMaxRoughness = 0.6f;

			PostProcessSettings.DepthOfFieldScale = 1.0f;

			PostProcessSettings.MotionBlurAmount = 0.5f;

			PostProcessSettings.RayTracingAO = 1;
			PostProcessSettings.RayTracingAOIntensity = 0.5;

			EngineShowFlags.SetDynamicShadows(true);
			EngineShowFlags.SetBloom(true);
			EngineShowFlags.SetSubsurfaceScattering(true);
			EngineShowFlags.SetGlobalIllumination(false);

			break;

		case(EMetaHumanCharacterRenderingQuality::Epic):
			
			PostProcessSettings.BloomIntensity = 8.0f;
			PostProcessSettings.BloomThreshold = 0;

			PostProcessSettings.ScreenSpaceReflectionIntensity = 100.0f;
			PostProcessSettings.ScreenSpaceReflectionQuality = 100.0f;
			PostProcessSettings.ScreenSpaceReflectionMaxRoughness = 1.0f;

			PostProcessSettings.DepthOfFieldScale = 2.0f;

			PostProcessSettings.MotionBlurAmount = 0.25f;

			PostProcessSettings.RayTracingAO = 1;
			PostProcessSettings.RayTracingAOIntensity = 1.0;

			EngineShowFlags.SetDynamicShadows(true);
			EngineShowFlags.SetBloom(true);
			EngineShowFlags.SetSubsurfaceScattering(true);
			EngineShowFlags.SetGlobalIllumination(true);

			break;

		default:

			break;
	}
}

void FMetaHumanCharacterViewportClient::FocusOnFace()
{
	if (IMetaHumanCharacterEditorActorInterface* CharacterActor = WeakCharacterActor.Get())
	{
		FBoxSphereBounds FaceBounds = CharacterActor->GetFaceComponent()->Bounds;
		FocusViewportOnBox(FaceBounds.GetBox());
	}
}

void FMetaHumanCharacterViewportClient::FocusOnBody()
{
	if (IMetaHumanCharacterEditorActorInterface* CharacterActor = WeakCharacterActor.Get())
	{
		FBoxSphereBounds BodyBounds = CharacterActor->GetBodyComponent()->Bounds;
		FocusViewportOnBox(BodyBounds.GetBox());
	}
}
