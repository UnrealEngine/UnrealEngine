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

	// This is done in order to enable Advanced Post Process effects that are disabled in FPreviewScene that we use 
	EngineShowFlags.EnableAdvancedFeatures();

	// TODO: Find a better way to hide icons, probably just setting some of the flags. 
	// I tried this by setting flags like collision, bounds, some lighting, icons but it wasn't successful so I'll get back to tidy this
	SetGameView(true);

	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();
	check(Settings);

	FEditorViewportClient::SetCameraSpeedScalar(0.7f);
	FEditorViewportClient::SetCameraSpeedSetting(Settings->CameraSpeed);

	EngineShowFlags.SetDepthOfField(true);
	EngineShowFlags.SetBloom(true);

	ChangeRenderQuality(InCharacter.Get()->ViewportSettings.RenderingQuality);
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
			EngineShowFlags.SetBloom(true);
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
			EngineShowFlags.SetBloom(true);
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
