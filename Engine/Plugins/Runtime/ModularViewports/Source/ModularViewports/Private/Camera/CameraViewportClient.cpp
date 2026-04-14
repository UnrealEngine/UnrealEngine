// Copyright Epic Games, Inc. All Rights Reserved.

#include "Camera/CameraViewportClient.h"
#include "CanvasTypes.h"
#include "EngineModule.h"
#include "LegacyScreenPercentageDriver.h"
#include "UnrealClient.h"
#include "Framework/Application/SlateApplication.h"
#include "SceneView.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Camera/CameraComponent.h"
#include "SceneManagement.h"

namespace UE::CameraViewportClient
{
	namespace
	{
		void CalculateProjectionData(const FViewport& Viewport, const UCameraComponent& Camera, FSceneViewProjectionData& OutProjectionData)
		{
			const FTransform CameraTransform = Camera.GetComponentTransform();
			OutProjectionData.ViewOrigin = CameraTransform.GetLocation();

			FIntPoint ViewportSize = Viewport.GetSizeXY();
			OutProjectionData.SetViewRectangle(FIntRect(0, 0, ViewportSize.X, ViewportSize.Y));

			OutProjectionData.ViewRotationMatrix = FInverseRotationMatrix(CameraTransform.Rotator()) * FMatrix(
				FPlane(0, 0, 1, 0),
				FPlane(1, 0, 0, 0),
				FPlane(0, 1, 0, 0),
				FPlane(0, 0, 0, 1));
			const float MinZ = GNearClippingPlane;
			const float MaxZ = MinZ;

			float XAxisMultiplier;
			float YAxisMultiplier;
			const EAspectRatioAxisConstraint FovType = Camera.bOverrideAspectRatioAxisConstraint
				? Camera.AspectRatioAxisConstraint
				: GetDefault<ULocalPlayer>()->AspectRatioAxisConstraint;
			const bool bMaintainXFOV = (ViewportSize.X > ViewportSize.Y && FovType == AspectRatio_MajorAxisFOV) || FovType == AspectRatio_MaintainXFOV;
			const float ViewportAspectRatio = FMath::Max(1.0f, static_cast<float>(ViewportSize.X)) / FMath::Max(1.0f, static_cast<float>(ViewportSize.Y));
			float MatrixFov;
			if (bMaintainXFOV)
			{
				XAxisMultiplier = 1.0f;
				YAxisMultiplier = ViewportAspectRatio;
				MatrixFov = FMath::Max(0.001f, Camera.FieldOfView) * UE_PI / 360.0f;
			}
			else
			{
				XAxisMultiplier = 1 / ViewportAspectRatio;
				YAxisMultiplier = 1.0f;
				const float HalfXFov = FMath::DegreesToRadians(FMath::Max(0.001f, Camera.FieldOfView) / 2.f);
				const float HalfYFov = FMath::Atan(FMath::Tan(HalfXFov) / FMath::Max(0.001f, Camera.AspectRatio));
				MatrixFov = HalfYFov;
			}
			OutProjectionData.ProjectionMatrix = FReversedZPerspectiveMatrix(MatrixFov, MatrixFov, XAxisMultiplier, YAxisMultiplier, MinZ, MaxZ);
		}

		TUniquePtr<FSceneViewFamilyContext> BuildViewFamily(const FViewport& Viewport, FSceneViewStateReference& ViewState, const UWorld& World, const UCameraComponent& Camera)
		{
			TUniquePtr<FSceneViewFamilyContext> ViewFamily = MakeUnique<FSceneViewFamilyContext>(
				FSceneViewFamily::ConstructionValues(
					&Viewport,
					World.Scene,
					ESFIM_Game
				)
				.SetRealtimeUpdate(true)
				.SetRequireMobileMultiView(false)
			);
			EngineShowFlagOverride(ESFIM_Game, ViewFamily->ViewMode, ViewFamily->EngineShowFlags, false);

			FSceneViewInitOptions ViewInitOptions;

			const AWorldSettings* const WorldSettings = World.GetWorldSettings();
			if (WorldSettings)
			{
				ViewInitOptions.WorldToMetersScale = WorldSettings->WorldToMeters;
			}

			CalculateProjectionData(Viewport, Camera, ViewInitOptions);

			ViewInitOptions.ViewFamily = ViewFamily.Get();
			ViewInitOptions.SceneViewStateInterface = ViewState.GetReference();

			ViewInitOptions.BackgroundColor = FLinearColor::Black;
			ViewInitOptions.FOV = Camera.FieldOfView;

			const FTransform CameraTransform = Camera.GetComponentTransform();
			FSceneView* View = new FSceneView(ViewInitOptions);
			View->ViewLocation = CameraTransform.GetLocation();
			View->ViewRotation = CameraTransform.Rotator();
			ViewFamily->Views.Add(View);

			View->StartFinalPostprocessSettings(View->ViewLocation);
			View->OverridePostProcessSettings(Camera.PostProcessSettings, Camera.PostProcessBlendWeight);
			View->EndFinalPostprocessSettings(ViewInitOptions);

			ViewFamily->bIsHDR = Viewport.IsHDRViewport();

			return ViewFamily;
		}

		void RenderViewFamily(TUniquePtr<FSceneViewFamilyContext>&& ViewFamily, FCanvas& Canvas)
		{
			if (ViewFamily->GetScreenPercentageInterface() == nullptr)
			{
				ViewFamily->SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(*ViewFamily, 1.0));
			}
			GetRendererModule().BeginRenderingViewFamily(&Canvas, ViewFamily.Get());

			if (FSlateApplication::Get().GetPlatformApplication()->IsAllowedToRender())
			{
				Canvas.Flush_GameThread();
			}
		}
	}
}

namespace UE
{
	FCameraViewportClient::FCameraViewportClient(TWeakObjectPtr<UCameraComponent> InCameraComponent)
		: Camera(InCameraComponent)
	{
	}

	UWorld* FCameraViewportClient::GetWorld() const
	{
		return Camera.IsValid()
			? Camera->GetWorld()
			: nullptr;
	}

	void FCameraViewportClient::AddReferencedObjects(FReferenceCollector& Collector)
	{
		FSceneViewStateInterface* Ref = ViewState.GetReference();
		if (Ref)
		{
			Ref->AddReferencedObjects(Collector);
		}
	}

	FString FCameraViewportClient::GetReferencerName() const
	{
		return TEXT("FCameraViewportClient");
	}

	void FCameraViewportClient::CalculateProjectionData(const FViewport& Viewport, FSceneViewProjectionData& OutProjectionData) const
	{
		if (!Camera.IsValid())
		{
			return;
		}

		CameraViewportClient::CalculateProjectionData(Viewport, *Camera, OutProjectionData);
	}

	void FCameraViewportClient::Draw(FViewport* Viewport, FCanvas* Canvas)
	{
		using namespace CameraViewportClient;

		check(Viewport);
		check(Canvas);
		UWorld* World = GetWorld();
		if (!World)
		{
			return;
		}

		// Hypothetically, a camera can move from one world to another
		if (ViewStateWorld != World)
		{
			ViewState.Destroy();
			ViewState.Allocate(World->GetFeatureLevel());
			ViewStateWorld = World;
		}

		TUniquePtr<FSceneViewFamilyContext> ViewFamily = BuildViewFamily(*Viewport, ViewState, *World, *Camera);
		AddStreamingViewInfo(*World, *ViewFamily->Views[0]);
		RenderViewFamily(MoveTemp(ViewFamily), *Canvas);
	}

	bool FCameraViewportClient::InputChar(FViewport* const Viewport, const int32 ControllerId, const TCHAR Character)
	{
		// Absorb all keys so game input events are not routed to the Slate editor frame
		return Viewport->IsSlateViewport() && Viewport->IsPlayInEditorViewport();
	}

	bool FCameraViewportClient::IsFocused(FViewport* Viewport)
	{
		return Viewport->HasFocus() || Viewport->HasMouseCapture();
	}

	bool FCameraViewportClient::RequiresHitProxyStorage()
	{
		return false;
	}

	bool FCameraViewportClient::CaptureMouseOnLaunch()
	{
		return false;
	}

	bool FCameraViewportClient::ShouldDPIScaleSceneCanvas() const
	{
		return false;
	}
}
