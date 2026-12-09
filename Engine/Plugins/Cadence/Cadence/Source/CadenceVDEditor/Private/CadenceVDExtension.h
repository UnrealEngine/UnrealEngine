// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "ExtensionsSystem/ChaosVDExtension.h"
#include "Templates/SharedPointer.h"
#include "Templates/SubclassOf.h"

class FChaosVDTraceProvider;
class IDetailsView;
class SChaosVDMainTab;
class UActorComponent;

/**
 * Cadence's Chaos Visual Debugger extension: FCadenceVDFrameInfoProcessor files each traced FCadenceVDFrameInfo under its game-thread solver
 * frame, UCadenceVDFrameInfoComponent holds the shown frame's for each solver data container, and a details layout for the containers shows it
 * in a "Cadence" category while the selected container's shown frame has one.
 */
class FCadenceVDExtension final : public FChaosVDExtension
{
public:
	FCadenceVDExtension();

	virtual void RegisterDataProcessorsInstancesForProvider(const TSharedRef<FChaosVDTraceProvider>& InTraceProvider) override;
	virtual TConstArrayView<TSubclassOf<UActorComponent>> GetSolverDataComponentsClasses() override;
	virtual void SetCustomPropertyLayouts(IDetailsView* DetailsView, TSharedRef<SChaosVDMainTab> InCVDToolKit) override;

	/** Removes the container layout from every details view still alive that SetCustomPropertyLayouts registered it on; call before the module unloads. */
	void UnregisterCustomPropertyLayouts();

private:
	TArray<TSubclassOf<UActorComponent>> DataComponentsClasses;

	/** The layout binds a function of this module, so the views it went into are kept to take it back out at shutdown. */
	TArray<TWeakPtr<IDetailsView>> CustomizedDetailsViews;
};
