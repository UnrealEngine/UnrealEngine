// Copyright Epic Games, Inc. All Rights Reserved.

#include "Blueprint/UserWidgetVariantSubsystem.h"

#include "Blueprint/ResolveUserWidgetClassDelegate.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/UserWidgetVariantResolver.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"
#include "Stats/Stats.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UserWidgetVariantSubsystem)

DEFINE_LOG_CATEGORY_STATIC(LogUMGVariant, Log, All);

DECLARE_STATS_GROUP(TEXT("UMG Variants"), STATGROUP_UMGVariants, STATCAT_Advanced);
DECLARE_DWORD_COUNTER_STAT(TEXT("Variant Cache Hits"), STAT_UMG_VariantCacheHits, STATGROUP_UMGVariants);
DECLARE_DWORD_COUNTER_STAT(TEXT("Variant Cache Misses"), STAT_UMG_VariantCacheMisses, STATGROUP_UMGVariants);
DECLARE_DWORD_COUNTER_STAT(TEXT("Variant Substitutions"), STAT_UMG_VariantSubstitutions, STATGROUP_UMGVariants);
DECLARE_DWORD_COUNTER_STAT(TEXT("Variant Resolver Invocations"), STAT_UMG_VariantResolverInvocations, STATGROUP_UMGVariants);

namespace UE::UMG::Variants::Private
{
	/**
	 * Process-wide: interface implementation is a per-class property, not per GameInstance. Keyed by
	 * TObjectKey so a recycled UClass address cannot mis-resolve; stale entries are harmless (they can
	 * never alias a live class) and the map is bounded in practice by the count of distinct classes.
	 */
	static TMap<TObjectKey<UClass>, bool> GClassImplementsResolverCache;

	static int32 GResolveCacheSize = 1024;

	template <typename TCallback>
	void ForEachInstance(TCallback Callback)
	{
		for (TObjectIterator<UUserWidgetVariantSubsystem> It; It; ++It)
		{
			if (UUserWidgetVariantSubsystem* Subsystem = *It)
			{
				if (IsValid(Subsystem))
				{
					Callback(Subsystem);
				}
			}
		}
	}

	static FAutoConsoleVariableRef CVarResolveCacheSize(
		TEXT("UMG.Variant.CacheSize"),
		GResolveCacheSize,
		TEXT("Maximum number of (Class, ContextHash) entries kept in the UMG variant resolve cache. "
		     "Default 1024. Changing at runtime clears and resizes every live cache."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
		{
			// Invalidate() re-reads GResolveCacheSize and rebuilds the LRU at the new capacity.
			ForEachInstance([](UUserWidgetVariantSubsystem* S) { S->Invalidate(); });
		}),
		ECVF_Default);
}

UUserWidgetVariantSubsystem::UUserWidgetVariantSubsystem()
	: ResolveCache(FMath::Max(UE::UMG::Variants::Private::GResolveCacheSize, 1))
{
}

void UUserWidgetVariantSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	static bool bDelegateBound = false;
	if (!bDelegateBound)
	{
		FResolveUserWidgetClassDelegate::Get().BindStatic(&UUserWidgetVariantSubsystem::DispatchResolveClass);
		bDelegateBound = true;
	}

	// Cache entries key on TObjectKey; stale UClass entries self-heal into misses on access.
#if WITH_EDITOR
	HotReloadHandle = FCoreUObjectDelegates::ReloadCompleteDelegate.AddUObject(
		this, &UUserWidgetVariantSubsystem::HandleHotReload);
#endif
}

void UUserWidgetVariantSubsystem::Deinitialize()
{
#if WITH_EDITOR
	if (HotReloadHandle.IsValid())
	{
		FCoreUObjectDelegates::ReloadCompleteDelegate.Remove(HotReloadHandle);
		HotReloadHandle.Reset();
	}
#endif

	ResolveCache.Empty(FMath::Max(UE::UMG::Variants::Private::GResolveCacheSize, 1));

	Super::Deinitialize();
}

bool UUserWidgetVariantSubsystem::IsVariantResolverClass(UClass* RequestedClass)
{
	if (!RequestedClass)
	{
		return false;
	}

	if (const bool* CachedImpl = UE::UMG::Variants::Private::GClassImplementsResolverCache.Find(RequestedClass))
	{
		return *CachedImpl;
	}

	const bool bImplementsResolver =
		RequestedClass->ImplementsInterface(UUserWidgetVariantResolver::StaticClass());
	UE::UMG::Variants::Private::GClassImplementsResolverCache.Add(RequestedClass, bImplementsResolver);
	return bImplementsResolver;
}

UClass* UUserWidgetVariantSubsystem::ResolveClass(UClass* RequestedClass, UWorld* World, ULocalPlayer* LocalPlayer)
{
	if (!RequestedClass)
	{
		return nullptr;
	}

	check(IsVariantResolverClass(RequestedClass));

	INC_DWORD_STAT(STAT_UMG_VariantResolverInvocations);
	FUserWidgetVariantContext Context;
	uint32 ContextHash;
	if (FScopedUserWidgetVariantContext::HasActive())
	{
		Context = FScopedUserWidgetVariantContext::GetCurrent();
		ContextHash = FScopedUserWidgetVariantContext::GetCurrentHash();
	}
	else
	{
		ContextHash = FUserWidgetVariantContext::EmptyHash();
	}
	if (!Context.World.IsValid())
	{
		Context.World = World;
	}
	if (!Context.LocalPlayer.IsValid())
	{
		Context.LocalPlayer = LocalPlayer;
	}

	UClass* const ContextOuterClass = Context.OuterWidget.IsValid() ? Context.OuterWidget->GetClass() : nullptr;
	const TObjectKey<UClass> ContextOuterKey(ContextOuterClass);

	const FResolveCacheKey Key{ RequestedClass, ContextHash };
	if (FResolveCacheEntry* Cached = ResolveCache.FindAndTouch(Key))
	{
		// Confirm the hit: the key is only a 32-bit hash, so a collision could otherwise return a
		// different context's result. A cached variant class can also be unloaded while the requested
		// base stays alive, so resolve it and treat a dead class as a miss. Either path falls through
		// to recompute and overwrite the slot.
		if (Cached->OuterWidgetClass == ContextOuterKey && Cached->Payload == Context.Payload)
		{
			if (UClass* CachedClass = Cached->ResolvedClass.ResolveObjectPtr())
			{
				INC_DWORD_STAT(STAT_UMG_VariantCacheHits);
				return CachedClass;
			}
		}
	}
	INC_DWORD_STAT(STAT_UMG_VariantCacheMisses);

	UClass* Resolved = RequestedClass;
	if (const UUserWidget* CDO = Cast<UUserWidget>(RequestedClass->GetDefaultObject()))
	{
		TSubclassOf<UUserWidget> Choice =
			IUserWidgetVariantResolver::Execute_ResolveVariantClass(CDO, Context);

		if (UClass* Candidate = Choice.Get())
		{
			// A variant may be a subclass of the requested class or a sibling that shares its
			// immediate base (the class holding the common contract). Test against that base so
			// both resolve; UUserWidget is not a valid contract base.
			UClass* const ContractBase = RequestedClass->GetSuperClass();
			if (Candidate->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
			{
				// NewObject on such a class asserts, and CreateInstanceInternal validates only the
				// originally requested class (and only in non-shipping). Reject here so the path falls
				// back to RequestedClass, which already passed that validation.
				UE_LOG(LogUMGVariant, Warning,
					TEXT("ResolveVariantClass on %s returned %s which is abstract, deprecated, or replaced; ignoring."),
					*RequestedClass->GetName(), *Candidate->GetName());
			}
			else if (ContractBase && ContractBase != UUserWidget::StaticClass() && Candidate->IsChildOf(ContractBase))
			{
				Resolved = Candidate;
				if (Resolved != RequestedClass)
				{
					INC_DWORD_STAT(STAT_UMG_VariantSubstitutions);
				}
			}
			else
			{
				UE_LOG(LogUMGVariant, Warning,
					TEXT("ResolveVariantClass on %s returned %s which does not share a valid immediate base; ignoring."),
					*RequestedClass->GetName(), *Candidate->GetName());
			}
		}
	}

	FResolveCacheEntry NewEntry;
	NewEntry.ResolvedClass = Resolved;
	NewEntry.OuterWidgetClass = ContextOuterKey;
	NewEntry.Payload = Context.Payload;
	ResolveCache.Add(Key, NewEntry);
	return Resolved;
}

void UUserWidgetVariantSubsystem::Invalidate()
{
	ResolveCache.Empty(FMath::Max(UE::UMG::Variants::Private::GResolveCacheSize, 1));
}

UClass* UUserWidgetVariantSubsystem::DispatchResolveClass(UClass* RequestedClass, UWorld* World, ULocalPlayer* LocalPlayer)
{
	if (!IsVariantResolverClass(RequestedClass))
	{
		return RequestedClass;
	}

	if (World)
	{
		if (UGameInstance* GameInstance = World->GetGameInstance())
		{
			if (UUserWidgetVariantSubsystem* Subsystem = GameInstance->GetSubsystem<UUserWidgetVariantSubsystem>())
			{
				return Subsystem->ResolveClass(RequestedClass, World, LocalPlayer);
			}
		}
	}

	UE_LOG(LogUMGVariant, Verbose,
		TEXT("DispatchResolveClass: no World for %s; skipping variant resolution."),
		*GetNameSafe(RequestedClass));

	return RequestedClass;
}

#if WITH_EDITOR
void UUserWidgetVariantSubsystem::HandleHotReload(EReloadCompleteReason /*ReloadReason*/)
{
	// Live Coding / hot reload may have replaced C++ resolver implementations. Invalidate fully.
	Invalidate();
	UE::UMG::Variants::Private::GClassImplementsResolverCache.Reset();
}
#endif

//
// Console commands
//
namespace UE::UMG::Variants::Private
{
	static FAutoConsoleCommand CmdInvalidate(
		TEXT("UMG.Variant.Invalidate"),
		TEXT("Invalidates every UMG variant subsystem's resolve cache."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			ForEachInstance([](UUserWidgetVariantSubsystem* S) { S->Invalidate(); });
		}));
}
