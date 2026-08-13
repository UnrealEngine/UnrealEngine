// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicEventCollectionViewportClient.h"

#include "AssetEditorModeManager.h"
#include "AudioComponentVisualizer.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "SEditorViewport.h"
#include "SubsonicPreviewScene.h"
#include "UnrealWidget.h"


namespace UE::Subsonic::Editor
{
	namespace ViewportClientPrivate
	{
		// Frames the emitter at the origin from slightly above and behind.
		const FVector DefaultViewLocation(-600.0f, 0.0f, 250.0f);
		const FRotator DefaultViewRotation(-15.0f, 0.0f, 0.0f);
	} // namespace ViewportClientPrivate

	FSubsonicEventCollectionViewportClient::FSubsonicEventCollectionViewportClient(
		const TSharedRef<FSubsonicPreviewScene>& InPreviewScene,
		const TSharedRef<SEditorViewport>& InViewport)
		: FEditorViewportClient(nullptr, &InPreviewScene.Get(), InViewport)
		, PreviewSceneRef(InPreviewScene)
	{
		// Audio and attenuation drawing both advance on the render tick, so the viewport cannot idle.
		SetRealtime(true);

		// The base class builds an FAssetEditorModeManager whenever it is handed none, which is the case
		// here, and two of its defaults are wrong for this viewport. It advertises viewport ITF support,
		// which routes transforms to the interactive gizmo system and suppresses the legacy widget this
		// client draws and answers for. It also resolves its world from the level editor until it is given
		// a preview scene.
		FAssetEditorModeManager& ViewportModeTools = static_cast<FAssetEditorModeManager&>(*GetModeTools());
		ViewportModeTools.SetSupportsViewportITF(false);
		ViewportModeTools.SetPreviewScene(&InPreviewScene.Get());

		SetViewportType(LVT_Perspective);
		SetViewLocation(ViewportClientPrivate::DefaultViewLocation);
		SetViewRotation(ViewportClientPrivate::DefaultViewRotation);

		EngineShowFlags.SetAudioRadius(true);
		EngineShowFlags.SetGrid(true);

		// Raised only while auditioning; see UpdateSpriteVisibility.
		EngineShowFlags.SetBillboardSprites(false);

		// Distance is the whole point of this viewport, so the ground grid and a marked origin are
		// what the emitter's position is read against.
		DrawHelper.bDrawGrid = true;
		DrawHelper.PerspectiveGridSize = UE_OLD_HALF_WORLD_MAX1;
		DrawHelper.AxesLineThickness = 1.0f;
	}

	FSubsonicEventCollectionViewportClient::~FSubsonicEventCollectionViewportClient()
	{
		// This body runs before PreviewSceneRef is released, which is itself before the base subobject is
		// destroyed. Both raw pointers are cleared here so neither is the survivor of a scene this client
		// held the last reference to.
		static_cast<FAssetEditorModeManager&>(*GetModeTools()).SetPreviewScene(nullptr);
		PreviewScene = nullptr;
	}

	void FSubsonicEventCollectionViewportClient::Draw(const FSceneView* View, FPrimitiveDrawInterface* PDI)
	{
		FEditorViewportClient::Draw(View, PDI);

		if (!PreviewSceneRef->IsAuditioning())
		{
			return;
		}

		const AActor* EmitterActor = GetEmitterActor();
		if (!EmitterActor)
		{
			return;
		}

		// Component visualizers are dispatched off the level editor selection, which a preview scene
		// has no part in, so the attenuation shapes are drawn here instead.
		FAudioComponentVisualizer AttenuationVisualizer;
		for (const UActorComponent* ActorComponent : EmitterActor->GetComponents())
		{
			const UAudioComponent* AudioComponent = Cast<UAudioComponent>(ActorComponent);

			// An action that only configures a component never plays it, and a stopped one stays
			// attached rather than being destroyed. The visualizer reads attenuation off the assigned
			// sound alone, so either would keep drawing a shape for something inaudible.
			if (AudioComponent && AudioComponent->IsPlaying())
			{
				AttenuationVisualizer.DrawVisualization(AudioComponent, View, PDI);
			}
		}
	}

	AActor* FSubsonicEventCollectionViewportClient::GetEmitterActor() const
	{
		return PreviewSceneRef->GetEmitterActor();
	}

	UE::Widget::EWidgetMode FSubsonicEventCollectionViewportClient::GetWidgetMode() const
	{
		// Answered rather than set through SetWidgetMode, which reaches for the viewport that
		// SEditorViewport::Construct only assigns after it has built this client.
		return UE::Widget::WM_Translate;
	}

	FVector FSubsonicEventCollectionViewportClient::GetWidgetLocation() const
	{
		if (const AActor* EmitterActor = GetEmitterActor())
		{
			return EmitterActor->GetActorLocation();
		}

		return FEditorViewportClient::GetWidgetLocation();
	}

	bool FSubsonicEventCollectionViewportClient::InputWidgetDelta(FViewport* InViewport, EAxisList::Type CurrentAxis, FVector& Drag, FRotator& Rot, FVector& Scale)
	{
		AActor* EmitterActor = GetEmitterActor();
		if (CurrentAxis == EAxisList::None || !EmitterActor)
		{
			return FEditorViewportClient::InputWidgetDelta(InViewport, CurrentAxis, Drag, Rot, Scale);
		}

		EmitterActor->SetActorLocation(EmitterActor->GetActorLocation() + Drag);
		Invalidate();

		return true;
	}

	void FSubsonicEventCollectionViewportClient::Tick(float DeltaSeconds)
	{
		FEditorViewportClient::Tick(DeltaSeconds);

		if (UWorld* World = PreviewSceneRef->GetWorld())
		{
			World->Tick(LEVELTICK_All, DeltaSeconds);
		}

		UpdateAudioListener();
		UpdateSpriteVisibility(PreviewSceneRef->IsAuditioning());
	}

	void FSubsonicEventCollectionViewportClient::UpdateSpriteVisibility(bool bInIsAuditioning)
	{
		// Every UAudioComponent constructs with bVisualizeComponent set, so the components an audition
		// leaves attached to the emitter each keep a billboard sprite. The sprite is a real primitive
		// rather than a debug draw, so it outlives this client's own drawing and has to be hidden through
		// the show flag that gates it.
		EngineShowFlags.SetBillboardSprites(bInIsAuditioning);
	}

	void FSubsonicEventCollectionViewportClient::UpdateAudioListener() const
	{
		FTransform ListenerTransform(GetViewRotation());
		ListenerTransform.SetLocation(GetViewLocation());

		// Handed to the scene rather than pushed onto its device from here: the listener is device-wide
		// state, and the scene is what knows whether the device is its own to write.
		PreviewSceneRef->SetListenerTransform(ListenerTransform);
	}
} // namespace UE::Subsonic::Editor
