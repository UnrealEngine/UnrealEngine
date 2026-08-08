// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR
#include "CoreMinimal.h"
#include "IDetailCustomization.h"
#include "Input/Reply.h"
//#include "ShallowWaterRiverDetails.generated.h"

class UShallowWaterRiverComponent;

class FShallowWaterRiverDetails : public IDetailCustomization
{
public:
	virtual ~FShallowWaterRiverDetails() override;

	/** Makes a new instance of this detail layout class for a specific detail view requesting it */
	static TSharedRef<IDetailCustomization> MakeInstance();

	/** IDetailCustomization interface */
	virtual void CustomizeDetails( IDetailLayoutBuilder& DetailBuilder ) override;

protected:
	void OnWorldDestroyed(class UWorld* InWorld);
	void OnPiEEnd();

	FReply OnResetSelectedSystem();
	FReply OnBakeSelectedSystem();
	FReply OnPaintInputs();

	/** False while the EM_WaterInputPaint editor mode is active - used to grey out Render State and Bake
	 *  during painting. Keys off the mode-active state (not the per-component preview flag) so multi-select
	 *  can't make it report the wrong river; see the implementation. */
	bool IsNotPainting() const;

	/** Bake() reads back the running simulation and self-rejects outside a live sim render state (LiveSim or
	 *  WaterComponentWithLiveSim); this greys the button to match. */
	bool CanBake() const;

	/** "Paint Inputs" when idle, "Stop Painting" while the paint mode is active. */
	FText GetPaintButtonText() const;
	
private:
	TWeakObjectPtr<UShallowWaterRiverComponent> Component;
	IDetailLayoutBuilder* Builder = nullptr;

};
#endif