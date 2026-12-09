// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "EditorViewportClient.h"
#include "Templates/SharedPointer.h"
#include "UnrealWidgetFwd.h"

class AActor;
class SEditorViewport;


namespace UE::Subsonic::Editor
{
	class FSubsonicPreviewScene;

	/**
	 * Viewport client for the Event Collection Editor preview scene.
	 *
	 * The camera is the audio listener, so flying toward or away from the emitter is how attenuation
	 * is auditioned.
	 *
	 * Attenuation shapes are drawn from the Subsonic sounds playing on the preview scene's device, while the
	 * AudioRadius show flag of the view family is set, so setting that flag on this client is what scopes the
	 * shapes to this viewport.
	 *
	 * Everything this client makes visible is a view-family show flag for that reason. The console gate
	 * behind au.3dVisualize.Enabled would reach further -- it belongs to the device manager, not to a
	 * device or a viewport, so raising it for the length of an audition turns the engine's own audio
	 * debug drawing on across every open editor.
	 *
	 * A shape follows the playing sound: one that was only configured, or has finished, draws nothing.
	 */
	class FSubsonicEventCollectionViewportClient final : public FEditorViewportClient
	{
	public:
		FSubsonicEventCollectionViewportClient(const TSharedRef<FSubsonicPreviewScene>& InPreviewScene, const TSharedRef<SEditorViewport>& InViewport);
		virtual ~FSubsonicEventCollectionViewportClient() override;

		//~ Begin FEditorViewportClient interface
		virtual void Draw(const FSceneView* View, FPrimitiveDrawInterface* PDI) override;
		virtual FVector GetWidgetLocation() const override;
		virtual UE::Widget::EWidgetMode GetWidgetMode() const override;
		virtual bool InputWidgetDelta(FViewport* InViewport, EAxisList::Type CurrentAxis, FVector& Drag, FRotator& Rot, FVector& Scale) override;
		virtual void Tick(float DeltaSeconds) override;
		//~ End FEditorViewportClient interface

	private:
		AActor* GetEmitterActor() const;

		// Hands the camera transform to the preview scene to place its listener at.
		void UpdateAudioListener() const;

		// Held strongly because the base class keeps the same scene as a raw pointer and reads it from
		// its own scene accessor, draw and tick. Whoever else owns the scene may drop it first -- the
		// hosting widget releases its own reference before the base subobject that owns this client, so
		// this can be the last one. Being a derived member it is also released before the base is
		// destroyed, which is why the destructor clears the base's pointer rather than leaving the two
		// to disagree for the length of the teardown.
		TSharedRef<FSubsonicPreviewScene> PreviewSceneRef;
	};
} // namespace UE::Subsonic::Editor
