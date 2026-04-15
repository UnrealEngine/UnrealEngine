// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ViewportClient.h"
#include "SceneView.h"
#include "UObject/GCObject.h"
#include "SceneTypes.h"

#define UE_API MODULARVIEWPORTS_API

class UCameraComponent;
class FSceneViewFamilyContext;

namespace UE
{
	/** A Viewport Client that renders a single UCameraComponent. */
	class FCameraViewportClient : public FCommonViewportClient, public FGCObject
	{
		TWeakObjectPtr<UCameraComponent> Camera;
		TWeakObjectPtr<UWorld> ViewStateWorld;
		FSceneViewStateReference ViewState;

	public:
		UE_API FCameraViewportClient(TWeakObjectPtr<UCameraComponent>);

		const TWeakObjectPtr<UCameraComponent>& GetCameraComponent() const
		{
			return Camera;
		}

		/** Extracts projection data (view rect, rotation matrix, projection matrix) from the camera.
		 * 
		 * Only safe to call within GC Lock.
		 */
		UE_API void CalculateProjectionData(const FViewport& Viewport, FSceneViewProjectionData& OutProjectionData) const;

		// FGCObject interface
		virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		virtual FString GetReferencerName() const override;
		// ~FGCObject interface

		// FViewportClient interface
		virtual UWorld* GetWorld() const override;
		virtual void Draw(FViewport* Viewport, FCanvas* Canvas) override;
		virtual bool InputChar(FViewport* const Viewport, const int32 ControllerId, const TCHAR Character) override;
		virtual bool IsFocused(FViewport* Viewport) override;
		virtual bool RequiresHitProxyStorage() override;
		virtual bool CaptureMouseOnLaunch() override;
		virtual bool ShouldDPIScaleSceneCanvas() const override;
		// ~FViewportClient interface
	};
}

#undef UE_API
