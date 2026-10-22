// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Templates/SharedPointer.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

#include "CharacterEditingSession.generated.h"

class FCharacterEditAssetLock;
class UPackage;
class UCharacterEditToolBase;
class UCharacterEditToolProvider;
class UCharacterEditToolRegistry;

/**
 * One asset's editing session: its tools, as each provider's registry, and the asset's operation lock.
 * Holds the asset weakly so a session never keeps an asset loaded.
 */
UCLASS(Transient)
class UCharacterEditingSession : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * Creates the providers' tools for InAsset. The first tool under each name is the one scripts get and is attached to
	 * InLock, which an earlier session may still be holding; later duplicates stay in their provider's registry, unused.
	 */
	void Start(UObject* InAsset, const TSharedRef<FCharacterEditAssetLock>& InLock, TConstArrayView<UCharacterEditToolProvider*> InProviders);

	/** Detaches the tools scripts got and hands each registry back to its provider. The session is unusable afterwards. */
	void End();

	UObject* GetAsset() const;
	const UPackage* GetAssetPackage() const;
	UCharacterEditToolBase* FindTool(FName InToolName) const;
	TArray<FName> GetToolNames() const;

	/** True while an operation, possibly still in flight, holds the asset's lock. */
	bool IsBusy() const;

	void MarkUsed();
	double GetLastUseTime() const;

private:
	TWeakObjectPtr<UObject> Asset;

	/** Kept separately from Asset so the session can still be matched after the asset has gone, e.g. on reload. */
	TWeakObjectPtr<const UPackage> AssetPackage;

	/** The registry each provider returned, which goes back to it when the session ends. */
	UPROPERTY()
	TMap<TObjectPtr<UCharacterEditToolProvider>, TObjectPtr<UCharacterEditToolRegistry>> ToolsByProvider;

	/**
	 * The tools scripts get, by name: the first tool a provider supplied under each name. Never shut down from here, since
	 * the providers' registries hold the same tools and only the providers release them.
	 */
	UPROPERTY()
	TMap<FName, TObjectPtr<UCharacterEditToolBase>> ToolsByName;

	TSharedPtr<FCharacterEditAssetLock> Lock;
	double LastUseTime = 0.0;
};
