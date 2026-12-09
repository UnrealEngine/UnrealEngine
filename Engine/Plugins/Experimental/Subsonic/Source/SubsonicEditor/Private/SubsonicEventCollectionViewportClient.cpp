// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicEventCollectionViewportClient.h"
#include "ShowFlags/EditorShowFlags.h"

#include "AssetEditorModeManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "SEditorViewport.h"
#include "SubsonicDeviceUtils.h"
#include "SubsonicPreviewScene.h"
#include "UnrealWidget.h"


namespace UE::Subsonic::Editor
{
	namespace ViewportClientPrivate
	{
		// Frames the emitter at the origin from slightly above and behind.
		const FVector DefaultViewLocation(-600.0f, 0.0f, 250.0f);
		const FRotator DefaultViewRotation(-15.0f, 0.0f, 0.0f);

		const FColor OuterRadiusColor(255, 153, 0);
		const FColor InnerRadiusColor(216, 130, 0);

		// Draws one collected attenuation shape. Mirrors TAttenuatedComponentVisualizer's drawing, which
		// cannot be reused here: it is keyed on a UActorComponent, and a Subsonic sound has none.
		void DrawAttenuationShape(FPrimitiveDrawInterface* PDI, const FTransform& Transform, EAttenuationShape::Type ShapeType
			, const FBaseAttenuationSettings::AttenuationShapeDetails& ShapeDetails)
		{
			const FVector Translation = Transform.GetTranslation();
			const FVector UnitXAxis = Transform.GetUnitAxis(EAxis::X);
			const FVector UnitYAxis = Transform.GetUnitAxis(EAxis::Y);
			const FVector UnitZAxis = Transform.GetUnitAxis(EAxis::Z);
			const bool bHasFalloff = ShapeDetails.Falloff > 0.0f;

			switch (ShapeType)
			{
				case EAttenuationShape::Box:
				{
					if (bHasFalloff)
					{
						DrawOrientedWireBox(PDI, Translation, UnitXAxis, UnitYAxis, UnitZAxis
							, ShapeDetails.Extents + FVector(ShapeDetails.Falloff), OuterRadiusColor, SDPG_World);
						DrawOrientedWireBox(PDI, Translation, UnitXAxis, UnitYAxis, UnitZAxis, ShapeDetails.Extents, InnerRadiusColor, SDPG_World);
					}
					else
					{
						DrawOrientedWireBox(PDI, Translation, UnitXAxis, UnitYAxis, UnitZAxis, ShapeDetails.Extents, OuterRadiusColor, SDPG_World);
					}
				}
				break;

				case EAttenuationShape::Capsule:
				{
					if (bHasFalloff)
					{
						DrawWireCapsule(PDI, Translation, UnitXAxis, UnitYAxis, UnitZAxis, OuterRadiusColor
							, ShapeDetails.Extents.Y + ShapeDetails.Falloff, ShapeDetails.Extents.X + ShapeDetails.Falloff, 25, SDPG_World);
						DrawWireCapsule(PDI, Translation, UnitXAxis, UnitYAxis, UnitZAxis, InnerRadiusColor
							, ShapeDetails.Extents.Y, ShapeDetails.Extents.X, 25, SDPG_World);
					}
					else
					{
						DrawWireCapsule(PDI, Translation, UnitXAxis, UnitYAxis, UnitZAxis, OuterRadiusColor
							, ShapeDetails.Extents.Y, ShapeDetails.Extents.X, 25, SDPG_World);
					}
				}
				break;

				case EAttenuationShape::Cone:
				{
					FTransform ConeOrigin = Transform;
					ConeOrigin.SetScale3D(FVector(1.0f));
					ConeOrigin.SetTranslation(Translation - (UnitXAxis * ShapeDetails.ConeOffset));

					if (bHasFalloff || ShapeDetails.Extents.Z > 0.0f)
					{
						DrawWireSphereCappedCone(PDI, ConeOrigin, ShapeDetails.Extents.X + ShapeDetails.Falloff + ShapeDetails.ConeOffset
							, ShapeDetails.Extents.Y + ShapeDetails.Extents.Z, 16, 4, 10, OuterRadiusColor, SDPG_World);
						DrawWireSphereCappedCone(PDI, ConeOrigin, ShapeDetails.Extents.X + ShapeDetails.ConeOffset
							, ShapeDetails.Extents.Y, 16, 4, 10, InnerRadiusColor, SDPG_World);
					}
					else
					{
						DrawWireSphereCappedCone(PDI, ConeOrigin, ShapeDetails.Extents.X + ShapeDetails.ConeOffset
							, ShapeDetails.Extents.Y, 16, 4, 10, OuterRadiusColor, SDPG_World);
					}

					if (!FMath::IsNearlyZero(ShapeDetails.ConeSphereRadius, UE_KINDA_SMALL_NUMBER))
					{
						if (ShapeDetails.ConeSphereFalloff > 0.0f)
						{
							DrawWireSphereAutoSides(PDI, ConeOrigin, OuterRadiusColor
								, ShapeDetails.ConeSphereRadius + ShapeDetails.ConeSphereFalloff, SDPG_World);
							DrawWireSphereAutoSides(PDI, ConeOrigin, InnerRadiusColor, ShapeDetails.ConeSphereRadius, SDPG_World);
						}
						else
						{
							DrawWireSphereAutoSides(PDI, ConeOrigin, OuterRadiusColor, ShapeDetails.ConeSphereRadius, SDPG_World);
						}
					}
				}
				break;

				case EAttenuationShape::Sphere:
				{
					if (bHasFalloff)
					{
						DrawWireSphereAutoSides(PDI, Translation, OuterRadiusColor, ShapeDetails.Extents.X + ShapeDetails.Falloff, SDPG_World);
						DrawWireSphereAutoSides(PDI, Translation, InnerRadiusColor, ShapeDetails.Extents.X, SDPG_World);
					}
					else
					{
						DrawWireSphereAutoSides(PDI, Translation, OuterRadiusColor, ShapeDetails.Extents.X, SDPG_World);
					}
				}
				break;

				default:
					break;
			}
		}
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

		EngineShowFlags.AsMutable<FEditorShowFlags>().SetAudioRadius(true);
		EngineShowFlags.AsMutable<FEditorShowFlags>().SetGrid(true);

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

		if (!View->Family->EngineShowFlags.As<FEditorShowFlags>().AudioRadius)
		{
			return;
		}

		// A Subsonic sound has no component to dispatch a component visualizer against, so the shapes are
		// collected from the sounds actually playing in the scene's world and drawn here.
		TArray<FSubsonicSoundAttenuationShapes> SoundShapes;
		CollectSoundAttenuationShapes(PreviewSceneRef->GetAudioDeviceId(), PreviewSceneRef->GetWorld(), SoundShapes);
		for (const FSubsonicSoundAttenuationShapes& SoundShape : SoundShapes)
		{
			for (const TPair<EAttenuationShape::Type, FBaseAttenuationSettings::AttenuationShapeDetails>& ShapeDetailsPair : SoundShape.ShapeDetails)
			{
				ViewportClientPrivate::DrawAttenuationShape(PDI, SoundShape.Transform, ShapeDetailsPair.Key, ShapeDetailsPair.Value);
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
