// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "UObject/ObjectMacros.h"

#include "ComponentVisualizerFactory.generated.h"

/**
 * Transient marker placed on a component's TEDS row when a change may affect its visualizer. The
 * reconcile processor drains it and recomputes the FITFVisualizerColumn, FITFPersistentVisualizerColumn and
 * FEntityComponentVisualizerSelectedTag. Mutating the visualizer columns only in a later phase avoids the add/remove race.
 */
USTRUCT()
struct FEntityComponentVisualizerReconcileTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/** Placed by the reconcile processor on component rows implied by the selection. */
USTRUCT()
struct FEntityComponentVisualizerSelectedTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/** On a transform component row whose FITFPersistentVisualizerColumn holds the default icon rather than a provider's. */
USTRUCT()
struct FEntityDefaultComponentIconTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Component-agnostic TEDS factory driving dedicated visualizers.
 * Manage FITFPersistentVisualizerColumn and FITFVisualizerColumn
 */
UCLASS(Transient)
class UEntityComponentVisualizerDataStorageFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
};
