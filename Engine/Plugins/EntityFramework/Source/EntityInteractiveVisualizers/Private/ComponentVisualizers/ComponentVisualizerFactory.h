// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "UObject/ObjectMacros.h"

#include "ComponentVisualizerFactory.generated.h"

/**
 * Transient marker placed on a component's TEDS row when a change may affect its visualizer. The
 * reconcile processor drains it and recomputes the FITFVisualizerColumn.
 * Mutating the visualizer column only in a later phase avoids the add/remove race.
 */
USTRUCT()
struct FEntityComponentVisualizerReconcileTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Component-agnostic TEDS factory driving dedicated visualizers.
 * Handle attaching FITFVisualizerColumn to row on selection changes.
 */
UCLASS(Transient)
class UEntityComponentVisualizerDataStorageFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
};
