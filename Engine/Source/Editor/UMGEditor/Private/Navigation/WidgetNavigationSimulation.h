// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Misc/Optional.h"
#include "SlateNavigationEventSimulator.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"

class SWidget;

namespace UE::UMGEditor::Private
{
	/**
	 * Lays Content out in a 1024x1024 virtual window and simulates navigation from every widget that can take focus,
	 * as the designer's Navigation Simulation tab does. Content's parent is restored afterwards.
	 * Returns no results when Slate cannot render.
	 * @param Direction The navigation to simulate, or unset for the four cardinal directions.
	 */
	TArray<FSlateNavigationEventSimulator::FSimulationResult> SimulateDesignerNavigation(TSharedRef<SWidget> Content, int32 UserIndex, ENavigationGenesis Genesis, TOptional<EUINavigation> Direction);
} // namespace UE::UMGEditor::Private
