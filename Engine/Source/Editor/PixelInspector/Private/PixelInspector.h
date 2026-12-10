// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Input/Reply.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Misc/NotifyHook.h"


class AActor;
class IDetailsView;
class UPixelInspectorView;
struct FSlateBrush;


namespace PixelInspector
{

	class FPixelSampler;

	/**
	* Implements the PixelInspector window.
	*/
	class SPixelInspector : public SCompoundWidget, public FNotifyHook
	{
	public:
		/** Default constructor. */
		SPixelInspector();

		/** Virtual destructor. */
		virtual ~SPixelInspector();

		/** Release editor resources once, before editor teardown or when the widget is destroyed. */
		void ReleaseResources();

		SLATE_BEGIN_ARGS(SPixelInspector){}
		SLATE_END_ARGS()

		/**
		* Constructs this widget.
		*/
		void Construct(const FArguments& InArgs);

		//~ Begin SCompoundWidget Interface
		/** Advance the request throttle. Results are polled from the editor through ReadBackSync. */
		virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
		//~ End SCompoundWidget Interface

		void OnApplicationPreInputKeyDownListener(const FKeyEvent& InKeyEvent);

		/** Cancel this panel's request and clear the viewport inspection overlay. */
		void OnWindowClosed();

		/** Button handlers */
		FReply HandleTogglePixelInspectorEnableButton();
		FText GetPixelInspectorEnableButtonText() const;
		FText GetPixelInspectorEnableButtonTooltipText() const;
		const FSlateBrush* GetPixelInspectorEnableButtonBrush() const;


		TOptional<uint32> GetCurrentViewportId() const { return LastViewportId; }
		FIntPoint GetCurrentCoordinate() const { return LastViewportInspectionPosition; }
		TOptional<int32> GetCurrentCoordinateX() const { return LastViewportInspectionPosition.X; }
		void SetCurrentCoordinateX(int32 NewValue);

		/** Cancel the previous UI request before committing a horizontal coordinate. */
		void SetCurrentCoordinateXCommit(int32 NewValue, ETextCommit::Type);

		TOptional<int32> GetCurrentCoordinateY() const { return LastViewportInspectionPosition.Y; }
		void SetCurrentCoordinateY(int32 NewValue);

		/** Cancel the previous UI request before committing a vertical coordinate. */
		void SetCurrentCoordinateYCommit(int32 NewValue, ETextCommit::Type);

		TOptional<int32> GetMaxCoordinateX() const;
		TOptional<int32> GetMaxCoordinateY() const;

		/** End button handlers */

		bool IsPixelInspectorEnable() const { return bIsPixelInspectorEnable;	}

		/** Update the requested viewport pixel and optionally cancel the previous UI request. */
		void SetCurrentCoordinate(FIntPoint NewCoordinate, bool ReleaseAllRequest);

		/** Update the target viewport; cancel obsolete requests on a viewport change or resize. */
		void SetViewportInformation(int32 ViewportUniqueId, FIntPoint ViewportSize);

		/** Request the current viewport pixel through this panel's independent asynchronous sampler. */
		void CreatePixelInspectorRequest(FVector2D InspectViewportUV, int32 ViewportUniqueId);

		/** Poll this panel's sampler without blocking and display a completed snapshot. */
		void ReadBackRequestData();

	protected:

		void OnLevelActorDeleted(AActor* Actor);
		
		void OnRedrawViewport(bool bInvalidateHitProxies);

		/* 
		* Use by the Coordinate mode only, this change the realtime state of the viewport if the state is not true
		*/
		void SetCurrentViewportInRealtime();

		/** Enable sampling or cancel this panel's pending work while retaining reusable resources. */
		void SetPixelInspectorState(bool bInIsPixelInspectorEnabled);

	private:

		/** Stop inspection, clear stale data and show why a request failed. */
		void HandleSamplingError(const FString& Error);

		/** Last sampling failure, displayed until the user starts inspection again. */
		FText SamplingError;

		/** Cancel only UI work and release the displayed snapshot. */
		void ReleaseAllRequests();

		/** Cancel only UI work, keeping the displayed snapshot until a new sample arrives. */
		void CancelPendingRequest();

		FDelegateHandle OnLevelActorDeletedDelegateHandle;
		FDelegateHandle OnEditorCloseHandle;
		FDelegateHandle OnEditorPreExitHandle;
		FDelegateHandle OnRedrawViewportHandle;
		FDelegateHandle OnApplicationPreInputKeyDownListenerHandle;

		bool bIsPixelInspectorEnable;
		bool bResourcesReleased = false;

		/** Saturating UI tick counter used to throttle fresh capture requests. */
		int32 TickSinceLastCreateRequest;

		/** Independent UI request ownership and staging buffers; never shares script cancellation state. */
		TSharedPtr<FPixelSampler> Sampler;

		//////////////////////////////////////////////////////////////////////////
		// Display UObject to use the Detail Property Widget
		
		/** Rooted transient snapshot backing the details panel. */
		UPixelInspectorView *DisplayResult;
		
		FIntPoint LastViewportInspectionSize;
		
		/** Requested viewport pixel, independent of asynchronously completed samples. */
		FIntPoint LastViewportInspectionPosition;
		
		uint32 LastViewportId;

		TSharedPtr<IDetailsView> DisplayDetailsView;

};
}
