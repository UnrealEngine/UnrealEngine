// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "VisualizerInterfaces.h"

#include "VisualizerColumns.generated.h"

/** Column containing an ITF Visualizer. */
USTRUCT(meta = (DisplayName = "ITF Visualizer"))
struct FITFVisualizerColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TSharedPtr<UE::InteractiveVisualizers::IVisualizer> Visualizer = nullptr;
};

/** Column containing an ITF Visualizer that persists regardless of selection. Its selector only receives hover. */
USTRUCT(meta = (DisplayName = "ITF Persistent Visualizer"))
struct FITFPersistentVisualizerColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TSharedPtr<UE::InteractiveVisualizers::IVisualizer> Visualizer = nullptr;
};

