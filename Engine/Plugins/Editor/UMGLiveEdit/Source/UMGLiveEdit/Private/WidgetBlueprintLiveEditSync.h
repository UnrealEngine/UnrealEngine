// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "Debugging/UMGDebugging.h"
#include "Delegates/IDelegateInstance.h"
#include "HAL/Platform.h"
#include "Misc/CoreMiscDefines.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UClass;
class UObject;
class UUserWidget;
class UWidget;
class UWidgetBlueprint;
class UWidgetBlueprintLiveEditSubsystem;
class UWidgetTree;
struct FPropertyChangedEvent;

/**
 * Rebuilds the running PIE instances of a widget blueprint in place when the structure of its widget tree changes.
 * Property, animation, graph and binding changes leave the instances alone until Compile.
 */
class FWidgetBlueprintLiveEditSync
{
public:
	explicit FWidgetBlueprintLiveEditSync(UWidgetBlueprintLiveEditSubsystem& InSubsystem);
	~FWidgetBlueprintLiveEditSync();

	/** Starts listening for edits; does nothing when already listening. */
	void Start();

	/** Stops listening for edits and forgets every pending edit and applied structure; does nothing when not listening. */
	void Stop();

	bool IsStarted() const;

	/** Rebuilds the live instances whose tree structure differs from their blueprint's source tree; runs on the frame after an edit. */
	void Flush();

private:
	/** The place of one widget in its tree. */
	struct FWidgetSignature
	{
		TObjectKey<UClass> Class;
		FName Parent;
		FName NamedSlot;
		int32 ChildIndex = INDEX_NONE;
		TObjectKey<UClass> SlotClass;

		bool operator==(const FWidgetSignature& Other) const = default;
	};

	/** The structure of one widget tree: the place of each widget, by name. */
	using FTreeSignature = TMap<FName, FWidgetSignature>;

	/** A widget blueprint edited, or with live instances rebuilt from its source tree, since it and its parent blueprints last compiled. */
	struct FDivergedBlueprint
	{
		/** Structure of the source tree the rebuilt instances match. */
		FTreeSignature Applied;

		TSet<TObjectKey<UUserWidget>> RebuiltInstances;

		/** Instances whose last rebuild was refused; a second refusal in a row stops the retries until the next edit. */
		TSet<TObjectKey<UUserWidget>> RefusedInstances;
	};

	void HandleObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent);
	void HandleUserWidgetConstructed(const UE::UMG::FDebugging::FUserWidgetLifetimeArgs& Args);
	void HandleBlueprintCompiled();

	/** Queues WidgetBlueprint for the next flush and schedules that flush. */
	void MarkDirty(UWidgetBlueprint* WidgetBlueprint);

	/** Rebuilds the live instances of one widget blueprint class whose structure differs from its latest source tree. */
	void SyncInstances(UWidgetBlueprint& InstanceBlueprint, const TArray<UUserWidget*>& Instances);

	/** Takes the structure of WidgetTree with NamedSlotContent, by slot name, placed in its named slots as an instance merges it. */
	static FTreeSignature TakeSignature(const UWidgetTree* WidgetTree, const TMap<FName, UWidget*>& NamedSlotContent);

	UWidgetBlueprintLiveEditSubsystem& Subsystem;
	FDelegateHandle ObjectPropertyChangedHandle;
	FDelegateHandle UserWidgetConstructedHandle;
	FDelegateHandle BlueprintCompiledHandle;
	FTSTicker::FDelegateHandle FlushTickerHandle;

	/** Widget blueprints edited since the last flush. */
	TSet<TWeakObjectPtr<UWidgetBlueprint>> PendingBlueprints;

	TMap<TWeakObjectPtr<UWidgetBlueprint>, FDivergedBlueprint> DivergedBlueprints;

	/** True while a flush writes live instances; the change notifications of those writes are not edits. */
	bool bWritingLiveInstances = false;
};
