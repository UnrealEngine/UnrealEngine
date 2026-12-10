// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TedsFeatureOrchestrator.h"
#include "UObject/Object.h"

#include "TedsFeatureContextStore.generated.h"

class UWorld;

/**
 * Owns the objects of a feature context and the signals derived from them.
 * Context objects are held strongly. The store drops them when they are destroyed, replaced, or their world is cleaned up,
 * and notifies the context signals of each change.
 */
UCLASS(Transient)
class UTedsFeatureContextStore final
	: public UObject
	, public UE::Editor::DataStorage::FeatureOrchestrator::IContextSignalRegistry
{
	GENERATED_BODY()

public:
	virtual void PostInitProperties() override;
	virtual void BeginDestroy() override;

	/** Add an object to the context. @returns true if the object was added. */
	bool AddContextObject(UObject* InObject);

	/** Remove an object from the context. @returns true if the object was in the context and removed. */
	bool RemoveContextObject(UObject* InObject);

	// IContextSignalRegistry Interface
	virtual TSharedPtr<UE::Editor::DataStorage::FeatureOrchestrator::IContextSignal> FindContextSignal(UClass* TypeKey) const override;
	virtual void AddContextSignal(UClass* TypeKey, const TSharedRef<UE::Editor::DataStorage::FeatureOrchestrator::IContextSignal>& Signal) override;
	// ~IContextSignalRegistry Interface

private:
	void NotifyContextChanged();
	void OnPostGarbageCollect();
	void OnObjectsReplaced(const TMap<UObject*, UObject*>& ReplacementMap);
	void OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);

	UPROPERTY(Transient)
	TArray<TObjectPtr<UObject>> ContextObjects;

	/** Signals handed out by `IFeatureContext::GetContext<T>()`, keyed by the class of `T`. */
	TMap<UClass*, TSharedPtr<UE::Editor::DataStorage::FeatureOrchestrator::IContextSignal>> ContextSignals;
};
