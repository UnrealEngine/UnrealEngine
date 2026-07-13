// Copyright Epic Games, Inc. All Rights Reserved.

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
 * UGameInstanceSubsystem that owns the variant resolver hot path and LRU cache.
 *
 * Resolution is reached via FResolveUserWidgetClassDelegate, which dispatches to the subsystem for
 * the call-site World's GameInstance (see DispatchResolveClass). UMG itself does not know about
 * hotfixes, CVars, experiments, or any other selection signal -
 * game code calls Invalidate() whenever its resolver-backing data changes.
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

	/**
	 * Cached opt-in check used at CreateWidget call sites before consulting the delegate.
	 * Returns false for nullptr and for classes that do not implement IUserWidgetVariantResolver.
	 */
	static UMG_API bool IsVariantResolverClass(UClass* RequestedClass);

	/**
	 * Main entry point. Returns the class that should actually be NewObject'd in place of
	 * RequestedClass. Callers must gate on IsVariantResolverClass before reaching this.
	 *
	 * Builds the merged FUserWidgetVariantContext from the active FScopedUserWidgetVariantContext
	 * (if any) and the call-site World/LocalPlayer.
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
	 * Cached resolution plus the context discriminators that produced it. The key is only
	 * (Class, ContextHash), so a 32-bit hash collision between two contexts would otherwise return
	 * the wrong resolved class. A hit is confirmed by exactly comparing these fields against the
	 * live context before it is trusted; a genuine collision is treated as a miss and overwrites the
	 * slot. The fields mirror what FUserWidgetVariantContext::ComputeHash folds in (Payload and the
	 * outer widget's class); World/LocalPlayer are intentionally excluded from both.
	 *
	 * Class pointers are TObjectKey: ResolvedClass resolves to null once the class is unloaded, so a
	 * stale entry self-heals into a cache miss instead of returning a dead UClass, and OuterWidgetClass
	 * stays ABA-safe as a discriminator. This is what lets the subsystem drop the manual GC prune.
	 */
	struct FResolveCacheEntry
	{
		TObjectKey<UClass> ResolvedClass;
		TObjectKey<UClass> OuterWidgetClass;
		FInstancedStruct Payload;
	};

#if WITH_EDITOR
	void HandleHotReload(EReloadCompleteReason ReloadReason);
#endif

	TLruCache<FResolveCacheKey, FResolveCacheEntry> ResolveCache;

#if WITH_EDITOR
	FDelegateHandle HotReloadHandle;
#endif
};
