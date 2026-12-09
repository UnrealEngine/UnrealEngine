// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "InteractionMechanic.h"
#include "MHTechLandmarkTrackingState.h"
#include "MetaHumanCustomMeshContourMechanic.generated.h"

class UMetaHumanConformFromCustomMeshInteractiveTool;
class UMetaHumanLandmarkTrackingEditTool;
class UTexture2D;
class FMHTechCurveController;
class IToolsContextRenderAPI;

UCLASS()
class UMetaHumanCustomMeshContourMechanic : public UInteractionMechanic
{
	GENERATED_BODY()

public:
	virtual void Setup(UInteractiveTool* InTool) override;
	virtual void Shutdown() override;
	virtual void Render(IToolsContextRenderAPI* API) override;
	bool Track(bool bAutoFrame);
	void ClearObservation();
	void Restore();
	void ClearPresentation();
	void OnCurvesEdited();
	bool CanTrack() const;
	bool HasObservation() const;
	FText GetTrackingStatus() const;
	TSharedPtr<FMHTechCurveController> GetCurveDataController() const;
	UTexture2D* GetTrackingTexture() const;
	FIntPoint GetTrackingImageSize() const;

	void SetShowCurves(bool bShow)
	{
		bShowCurves = bShow;
	}

	void SetCurveColor(FLinearColor Color)
	{
		CurveColor = Color;
	}

	/** Viewers refresh or cancel interaction when observation data changes or is cleared. */
	FSimpleMulticastDelegate OnPresentationChanged;

private:
	UPROPERTY()
	TObjectPtr<UMetaHumanConformFromCustomMeshInteractiveTool> Tool;

	UPROPERTY()
	TObjectPtr<UMetaHumanLandmarkTrackingEditTool> TrackingTool;
	void PresentationChanged();
	FText Status;
	bool bShowCurves = true;
	FLinearColor CurveColor = FLinearColor::Green;
};
