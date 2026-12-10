// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

#if WITH_EDITOR
	HotReloadHandle = FCoreUObjectDelegates::ReloadCompleteDelegate.AddUObject(this, &UUserWidgetVariantSubsystem::HandleHotReload);
	ObjectsReinstancedHandle = FCoreUObjectDelegates::OnObjectsReinstanced.AddUObject(this, &UUserWidgetVariantSubsystem::HandleObjectsReinstanced);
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
	if (ObjectsReinstancedHandle.IsValid())
	{
		FCoreUObjectDelegates::OnObjectsReinstanced.Remove(ObjectsReinstancedHandle);
		ObjectsReinstancedHandle.Reset();
	}
#endif

	ResolveCache.Empty(FMath::Max(UE::UMG::Variants::Private::GResolveCacheSize, 1));

	Super::Deinitialize();
}

bool UUserWidgetVariantSubsystem::IsVariantResolverClass(UClass* RequestedClass)
{
	return RequestedClass && RequestedClass->ImplementsInterface(UUserWidgetVariantResolver::StaticClass());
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
		// The key is only a 32-bit hash, so confirm the hit against the real context fields.
		// A hash collision or an unloaded cached class falls through as a miss.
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
			// A variant may subclass the requested class or be a sibling under its immediate base,
			// so validate against that base. UUserWidget itself is not a valid contract base.
			UClass* const ContractBase = RequestedClass->GetSuperClass();
			if (Candidate->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
			{
				// NewObject would assert on such a class, and widget creation only validates the
				// originally requested class. Fall back to RequestedClass, which already passed.
				UE_LOGF(LogUMGVariant, Warning,
					"ResolveVariantClass on %ls returned %ls which is abstract, deprecated, or replaced; ignoring.",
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
				UE_LOGF(LogUMGVariant, Warning,
					"ResolveVariantClass on %ls returned %ls which does not share a valid immediate base; ignoring.",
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

	UE_LOGF(LogUMGVariant, Verbose,
		"DispatchResolveClass: no World for %ls; skipping variant resolution.",
		*GetNameSafe(RequestedClass));

	return RequestedClass;
}

#if WITH_EDITOR
void UUserWidgetVariantSubsystem::HandleHotReload(EReloadCompleteReason /*ReloadReason*/)
{
	// Live Coding / hot reload may have replaced C++ resolver implementations. Invalidate fully.
	Invalidate();
}

void UUserWidgetVariantSubsystem::HandleObjectsReinstanced(const FCoreUObjectDelegates::FReplacementObjectMap& /*ObjectMap*/)
{
	// Blueprint recompiles regenerate classes in place, so cached resolutions can go stale without their keys changing.
	Invalidate();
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
