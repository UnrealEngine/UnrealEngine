// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Features/IModularFeatures.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/Optional.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "RuntimeEditCore/RuntimeEditAuthority.h"
#include "RuntimeEditCore/RuntimeEditLocks.h"
#include "RuntimeEditCore/RuntimeEditResult.h"
#include "Templates/Function.h"
#include "UObject/UObjectGlobals.h"

namespace UE::RuntimeEdit::Test
{
	/** A running product registers its own provider, which could answer instead of a fake; this sets every one aside while it lives. */
	class FScopedNoOtherProviders
	{
	public:
		FScopedNoOtherProviders()
		{
			IModularFeatures& Features = IModularFeatures::Get();
			{
				// Other threads may register unrelated features meanwhile.
				IModularFeatures::FScopedLockModularFeatureList LockFeatureList;
				Displaced = Features.GetModularFeatureImplementations<IModularFeature>(IAuthorityProvider::ModularFeatureName);
			}

			for (IModularFeature* Feature : Displaced)
			{
				Features.UnregisterModularFeature(IAuthorityProvider::ModularFeatureName, Feature);
			}
		}

		~FScopedNoOtherProviders()
		{
			// The list comes newest first and each registration goes in front: restoring in reverse leaves the product's order as it was.
			IModularFeatures& Features = IModularFeatures::Get();
			for (int32 Index = Displaced.Num() - 1; Index >= 0; --Index)
			{
				Features.RegisterModularFeature(IAuthorityProvider::ModularFeatureName, Displaced[Index]);
			}
		}

		FScopedNoOtherProviders(const FScopedNoOtherProviders&) = delete;
		FScopedNoOtherProviders& operator=(const FScopedNoOtherProviders&) = delete;

	private:
		TArray<IModularFeature*> Displaced;
	};

	/** The reasons of Refusals in order, as "reason, reason". */
	inline FString JoinReasons(const TArray<FRuntimeEditRefusal>& Refusals)
	{
		TArray<FString> Names;
		for (const FRuntimeEditRefusal& Refusal : Refusals)
		{
			Names.Add(Refusal.Reason.ToString());
		}
		return FString::Join(Names, TEXT(", "));
	}

	inline FString JoinReasons(const FRuntimeEditResult& Result)
	{
		return JoinReasons(Result.Refusals);
	}

	/**
	 * Keeps every line logged in one category while it lives. Expected messages cannot match a Log-level line, so a spec that checks
	 * one reads it here.
	 */
	class FScopedLogCapture final : public FOutputDevice
	{
	public:
		explicit FScopedLogCapture(FName InCapturedCategory)
			: CapturedCategory(InCapturedCategory)
		{
			GLog->AddOutputDevice(this);
		}

		virtual ~FScopedLogCapture() override
		{
			GLog->RemoveOutputDevice(this);
		}

		FScopedLogCapture(const FScopedLogCapture&) = delete;
		FScopedLogCapture& operator=(const FScopedLogCapture&) = delete;

		/** Whether a line logged so far contains Text, once every line still on its way arrived. Game thread only. */
		bool HasLineContaining(const TCHAR* Text)
		{
			GLog->Flush();
			UE::TUniqueLock Lock(LinesMutex);
			return Lines.ContainsByPredicate([Text](const FString& Line)
			{
				return Line.Contains(Text);
			});
		}

		/** Called on the log's own thread when it has one. */
		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			if (Category == CapturedCategory)
			{
				UE::TUniqueLock Lock(LinesMutex);
				Lines.Add(Message);
			}
		}

	private:
		FName CapturedCategory;
		UE::FMutex LinesMutex;
		TArray<FString> Lines;
	};

	/** A visible level of InWorld for test objects to live in; OwningWorld is what makes it InWorld's, wherever it sits. */
	inline ULevel* MakeLevel(UObject& Outer, UWorld& InWorld)
	{
		ULevel* Level = NewObject<ULevel>(&Outer);
		Level->OwningWorld = &InWorld;
		Level->bIsVisible = true;
		return Level;
	}

	/** A player in a level of InWorld, with a player state: never spawned, since the checks only ask which world it is in. */
	inline APlayerController* MakePlayer(UWorld& InWorld)
	{
		ULevel* Level = MakeLevel(InWorld, InWorld);
		APlayerController* PlayerController = NewObject<APlayerController>(Level);
		PlayerController->PlayerState = NewObject<APlayerState>(Level);
		return PlayerController;
	}

	/** Locks the spec sets by hand, in every world, registered while it lives. */
	class FScopedFakeLockSource final : public ILockSource
	{
	public:
		FScopedFakeLockSource()
			: Registration(*this)
		{
		}

		TMap<const UObject*, FLockHolder> Locks;

		/** How many times this source was asked about one object. */
		mutable int32 FindHolderCalls = 0;

		virtual FLockHolder FindHolder(UWorld& World, const UObject& Object) const override
		{
			++FindHolderCalls;
			const FLockHolder* Found = Locks.Find(&Object);
			return Found ? *Found : FLockHolder();
		}

		virtual void ForEachLock(UWorld& World, TFunctionRef<void(const UObject& Object, const FLockHolder& Holder)> Visit) const override
		{
			for (const TPair<const UObject*, FLockHolder>& Lock : Locks)
			{
				Visit(*Lock.Key, Lock.Value);
			}
		}

	private:
		FLockSourceRegistration Registration;
	};

	/**
	 * Edit parents the spec sets by hand, asked before core's rule while it lives: Parents from child to parent, and Roots, objects it
	 * knows to have no parent.
	 */
	class FScopedFakeParents
	{
	public:
		FScopedFakeParents()
			: Registration([this](const UObject& Object) -> TOptional<const UObject*>
			{
				if (Roots.Contains(&Object))
				{
					return TOptional<const UObject*>(InPlace, nullptr);
				}
				if (const UObject* const* Parent = Parents.Find(&Object))
				{
					return *Parent;
				}
				return {};
			})
		{
		}

		TMap<const UObject*, const UObject*> Parents;
		TSet<const UObject*> Roots;

	private:
		FParentResolverRegistration Registration;
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
