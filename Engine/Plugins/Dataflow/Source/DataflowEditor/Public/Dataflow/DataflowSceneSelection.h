// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectPtr.h"

class FReferenceCollector;
class USelection;
class UTypedElementSelectionSet;

/**
 * Per-scene selection container for the Dataflow editor.
 *
 * Owns a private UTypedElementSelectionSet and the three USelection instances
 * (actors / components / objects) that back it. The element set carries a
 * scene-unique TEDS name so nothing outside this scene sees or mutates the
 * rows.
 *
 * Mirrors FChaosVDScene::InitializeSelectionSets. The container is held by
 * FDataflowPreviewSceneBase, referenced via its FGCObject::AddReferencedObjects,
 * and read through the scene-owned FDataflowEditorModeTools mode manager.
 */
class FDataflowSceneSelection
{
public:
	FDataflowSceneSelection();
	~FDataflowSceneSelection();

	FDataflowSceneSelection(const FDataflowSceneSelection&) = delete;
	FDataflowSceneSelection& operator=(const FDataflowSceneSelection&) = delete;

	/** Keeps the owned UObjects alive when the enclosing FGCObject reports references. */
	void AddReferencedObjects(FReferenceCollector& Collector);

	USelection* GetActorSelection() const { return ActorSelection; }
	USelection* GetComponentSelection() const { return ComponentSelection; }
	USelection* GetObjectSelection() const { return ObjectSelection; }
	UTypedElementSelectionSet* GetElementSelectionSet() const { return ElementSelectionSet; }

private:
	TObjectPtr<UTypedElementSelectionSet> ElementSelectionSet;
	TObjectPtr<USelection> ActorSelection;
	TObjectPtr<USelection> ComponentSelection;
	TObjectPtr<USelection> ObjectSelection;
};
