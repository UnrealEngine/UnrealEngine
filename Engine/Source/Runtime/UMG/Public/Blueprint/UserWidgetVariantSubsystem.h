// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Blueprint/UserWidgetVariantTypes.h"
#include "Containers/LruCache.h"
#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "UObject/ObjectKey.h"
#include "UObject/UObjectGlobals.h"

#include "UserWidgetVariantSubsystem.generated.h"

class FSubsystemCollectionBase;
class ULocalPlayer;
class UUserWidget;
class UWorld;

/**
 * Owns the variant resolve hot path and its LRU cache, reached via FResolveUserWidgetClassDelegate.
 * UMG knows nothing about selection signals; game code calls Invalidate() when its resolver data changes.
 */
UCLASS(MinimalAPI)
class UUserWidgetVariantSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	UMG_API UUserWidgetVariantSubsystem();

	//~ Begin USubsystem
	UMG_API void Initialize(FSubsystemCollectionBase& Collection) override;
	UMG_API void Deinitialize() override;
	//~ End USubsystem

	/** Opt-in gate used at widget creation sites before consulting the resolve delegate. */
	static UMG_API bool IsVariantResolverClass(UClass* RequestedClass);

	/**
	 * Returns the class to create in place of RequestedClass, resolved under the active scoped
	 * variant context merged with the call-site World/LocalPlayer. Gate on IsVariantResolverClass first.
	 */
	UMG_API UClass* ResolveClass(UClass* RequestedClass, UWorld* World, ULocalPlayer* LocalPlayer);

	/** Clear the resolve cache. */
	UMG_API void Invalidate();

	/**
	 * Routes resolution to the UUserWidgetVariantSubsystem for World's GameInstance. Bound once on
	 * the first subsystem Initialize so multi-PIE does not clobber delegate ownership.
	 */
	static UMG_API UClass* DispatchResolveClass(UClass* RequestedClass, UWorld* World, ULocalPlayer* LocalPlayer);

private:
	struct FResolveCacheKey
	{
		// TObjectKey stores object index + serial, so a recycled UClass address (e.g. after a Game
		// Feature Plugin unmounts a widget Blueprint class) cannot alias a different live class.
		TObjectKey<UClass> Class;
		uint32 ContextHash = 0;

		friend bool operator==(const FResolveCacheKey& A, const FResolveCacheKey& B)
		{
			return A.Class == B.Class && A.ContextHash == B.ContextHash;
		}
		friend uint32 GetTypeHash(const FResolveCacheKey& K)
		{
			return HashCombineFast(GetTypeHash(K.Class), K.ContextHash);
		}
	};

	/**
	 * Cached resolution plus the context fields that produced it, compared exactly on a hit because
	 * the key is only a 32-bit hash. TObjectKey turns an unloaded class into a plain cache miss.
	 */
	struct FResolveCacheEntry
	{
		TObjectKey<UClass> ResolvedClass;
		TObjectKey<UClass> OuterWidgetClass;
		FInstancedStruct Payload;
	};

#if WITH_EDITOR
	void HandleHotReload(EReloadCompleteReason ReloadReason);
	void HandleObjectsReinstanced(const FCoreUObjectDelegates::FReplacementObjectMap& ObjectMap);
#endif

	TLruCache<FResolveCacheKey, FResolveCacheEntry> ResolveCache;

#if WITH_EDITOR
	FDelegateHandle HotReloadHandle;
	FDelegateHandle ObjectsReinstancedHandle;
#endif
};
