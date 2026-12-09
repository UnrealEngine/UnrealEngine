// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/DataflowSceneSelection.h"

#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Misc/Guid.h"
#include "Selection.h"
#include "UObject/Package.h"


FDataflowSceneSelection::FDataflowSceneSelection()
{
	ElementSelectionSet = NewObject<UTypedElementSelectionSet>(GetTransientPackage(), NAME_None, RF_Transactional);

	// Scene-unique TEDS name so no other editor's outliner or TEDS query can
	// see or mutate our rows.
	const FName TedsName(*FString::Printf(TEXT("DataflowSelectionSet-%s"), *FGuid::NewGuid().ToString()));
	ElementSelectionSet->SetNameForTedsIntegration(TedsName);

	// Wire a USelection to our element set, then remove the sync callback
	// that USelection::SetElementSelectionSet just installed. That callback
	// is the sole path by which a per-instance USelection reaches the
	// static USelection::SelectionChangedEvent / SelectObjectEvent
	// broadcasts, so severing it keeps Dataflow selection changes scene-
	// local. USelection queries (Num, IsSelected, GetSelectedObjects) read
	// directly from the element set and are unaffected.
	auto WireIsolated = [this](USelection* Selection)
	{
		Selection->SetElementSelectionSet(ElementSelectionSet);
		ElementSelectionSet->Legacy_GetElementListSync().OnSyncEvent().RemoveAll(Selection);
	};

	const FString ActorName = FString::Printf(TEXT("DataflowSelectedActors-%s"), *FGuid::NewGuid().ToString());
	ActorSelection = USelection::CreateActorSelection(GetTransientPackage(), *ActorName, RF_Transactional);
	WireIsolated(ActorSelection);

	const FString ComponentName = FString::Printf(TEXT("DataflowSelectedComponents-%s"), *FGuid::NewGuid().ToString());
	ComponentSelection = USelection::CreateComponentSelection(GetTransientPackage(), *ComponentName, RF_Transactional);
	WireIsolated(ComponentSelection);

	const FString ObjectName = FString::Printf(TEXT("DataflowSelectedObjects-%s"), *FGuid::NewGuid().ToString());
	ObjectSelection = USelection::CreateObjectSelection(GetTransientPackage(), *ObjectName, RF_Transactional);
	WireIsolated(ObjectSelection);
}

FDataflowSceneSelection::~FDataflowSceneSelection()
{
	// Unwire before the element set goes away so any late traffic during
	// teardown does not touch a half-destroyed object.
	if (ActorSelection)
	{
		ActorSelection->SetElementSelectionSet(nullptr);
	}
	if (ComponentSelection)
	{
		ComponentSelection->SetElementSelectionSet(nullptr);
	}
	if (ObjectSelection)
	{
		ObjectSelection->SetElementSelectionSet(nullptr);
	}
}

void FDataflowSceneSelection::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(ElementSelectionSet);
	Collector.AddReferencedObject(ActorSelection);
	Collector.AddReferencedObject(ComponentSelection);
	Collector.AddReferencedObject(ObjectSelection);
}
