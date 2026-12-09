// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "SceneGraph/SceneGraphEditorTypes.h"
#include "UObject/OverriddenPropertySet.h"

class FProperty;
class UClass;
class UObject;

/** Override inspection: the operations recorded on an object and its properties, and which of them a creator changed. */
namespace UE::SceneGraphScripting
{
	/** The operation's name as the override system spells it, "Unknown" for a value added since. */
	const TCHAR* OverriddenOperationToString(EOverriddenPropertyOperation Operation);

	/** The reported operation for a recorded one. Unset for None, which no entry lists, and for a value added since. */
	TOptional<ESceneGraphOverrideOperation> ToSceneGraphOverrideOperation(EOverriddenPropertyOperation Operation);

	/** The object's recorded override set, or null when the object has no usable override tracking. */
	const FOverriddenPropertySet* GetUsableOverrides(const UObject* Object);

	/** The operation recorded on the object as a whole, or NotTracked when the object has no usable override tracking. */
	FString GetRootOverrideOperation(const UObject* Object);

	/** The operation Set records for Property at the top level of the object, None when nothing is recorded. */
	EOverriddenPropertyOperation GetPropertyOverrideOperation(const FOverriddenPropertySet& Set, const FProperty* Property);

	/** True for SubObjectsShadowing and Externalized, which record how an override was serialized rather than a change a creator made. */
	bool IsSerializationBookkeeping(ESceneGraphOverrideOperation Operation);

	/** Entries that name a property a creator changed: not the ancestors recorded on the way down to one, and not serialization bookkeeping. */
	int32 CountLeafOverrides(const TArray<FSceneGraphOverrideEntry>& InEntries);

	/** Fills DisplayName and the TopLevel* fields from Property, for a producer that already holds the reflected property. */
	void SetTopLevelProperty(FSceneGraphOverrideEntry& Entry, const FProperty& Property);

	/** The object's recorded overrides, minus removed container elements and anything below an always-overridden property. */
	void DescribeOverrides(UObject* InObject, FString& OutState, TArray<FSceneGraphOverrideEntry>& OutEntries);

	/** Every non-transient property the object's class declares below InBase, as export text with its override state. */
	void DescribeProperties(const UObject* InObject, const UClass* InBase, TArray<FSceneGraphPropertyValue>& OutProperties);

	/** Leaf overrides on the local and global transform values of a transform component; zero for any other object. */
	int32 CountPlacementOverrides(const UObject* Object, const TArray<FSceneGraphOverrideEntry>& Overrides);

	/** Marks an entry intermediate when another returned entry sits below it: a member of its struct, or an element of its container. */
	void MarkIntermediateOverrides(TArray<FSceneGraphOverrideEntry>& Entries, const TArray<const FProperty*>& EntryProperties);

	/** Adds one object of a placement's root, the entity or one of its components, to the placement's override counts. */
	void CountRootOverrides(FSceneGraphPackingPlacement& Placement, UObject* Object);
}
