// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/ObjectMacros.h"
#include "UObject/WeakObjectPtr.h"

#include "UserWidgetVariantTypes.generated.h"

class ULocalPlayer;
class UUserWidget;
class UWorld;

/**
 * Context payload supplied to IUserWidgetVariantResolver::ResolveVariantClass.
 *
 * Construction sites partially populate the context: callers attach a typed payload via
 * FScopedUserWidgetVariantContext, while World/LocalPlayer/OuterWidget are filled in from the
 * engine call site if not already set by the active scope.
 *
 * ComputeHash() includes Payload and OuterWidget's class identity but intentionally excludes
 * World/LocalPlayer; the resolver cache is partitioned by gameplay context, not by which
 * world/player triggered the spawn.
 */
USTRUCT(BlueprintType)
struct FUserWidgetVariantContext
{
	GENERATED_BODY()

	// Reflected (but not Blueprint-visible) so Blueprint's property-wise struct copies preserve
	// them when a resolver graph pipes the context into a helper call. Weak on purpose: contexts
	// can outlive a world transition and must not pin it.
	UPROPERTY(Transient)
	TWeakObjectPtr<UWorld> World;

	UPROPERTY(Transient)
	TWeakObjectPtr<ULocalPlayer> LocalPlayer;

	UPROPERTY(Transient)
	TWeakObjectPtr<UUserWidget> OuterWidget;

	UPROPERTY()
	FInstancedStruct Payload;

	UMG_API uint32 ComputeHash() const;

	static UMG_API uint32 EmptyHash();
};

/**
 * Stack-scoped TLS guard that attaches a FUserWidgetVariantContext to the current thread.
 *
 * Game-thread only. Nested scopes MERGE with their parent rather than replacing it:
 *   - Payload is replaced by the inner scope (typed payloads are not generically mergeable).
 *   - World / LocalPlayer / OuterWidget keep the inner scope's value if set, else fall back to the outer.
 * On destruction the previous full context and hash are restored atomically.
 *
 * The hash is computed once at construction and cached, so per-CreateWidget calls inside
 * the scope do not re-hash.
 *
 * Async callers (continuations that may run after the scope unwinds) should NOT rely on TLS.
 * Use UUserWidgetVariantStatics::CreateWidgetWithVariantContext or the C++ template helper to
 * pass context explicitly.
 */
class FScopedUserWidgetVariantContext
{
public:
	UE_NONCOPYABLE(FScopedUserWidgetVariantContext);

	UMG_API explicit FScopedUserWidgetVariantContext(FUserWidgetVariantContext NewContext);
	UMG_API ~FScopedUserWidgetVariantContext();

	/** Returns the merged active context. Asserts in DO_CHECK builds if not on the game thread. */
	static const FUserWidgetVariantContext& GetCurrent();

	/** Returns the cached merged hash. O(1). Asserts in DO_CHECK builds if not on the game thread. */
	static uint32 GetCurrentHash();

	/** Returns true if any scope is currently active on the calling thread. */
	static bool HasActive();

#if DO_CHECK
	/** Asserts the caller is on the game thread. The TLS state is game-thread only. */
	static void CheckThread();
#endif

private:
	FUserWidgetVariantContext PreviousContext;
	uint32 PreviousHash;
	bool bWasActive;
};
