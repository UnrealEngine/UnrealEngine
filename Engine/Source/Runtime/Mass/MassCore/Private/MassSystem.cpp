// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassSystem.h"
#include "Containers/Array.h"
#include "Mass/ModuleElementLedger.h"
#include "ModuleElementLedgerImpl.h"
#include "Mass/TestableEnsures.h"
#include "HAL/CriticalSection.h"
#include "MassLogging.h"
#include "Misc/ScopeLock.h"
#include "UObject/Package.h"

DEFINE_TYPEBITSET(FMassSystemBitSet);

namespace UE::Mass
{
	namespace Private
	{
		/** A wrapper registration as captured at static-init time, before the module's UObjects exist. */
		struct FPendingSubsystemWrapperRegistration
		{
			UClass* (*GetSubsystemClass)() = nullptr;
			UScriptStruct* (*GetWrapperStruct)() = nullptr;
			bool bGameThreadOnly = true;
			bool bThreadSafeWrite = false;
		};

		/**
		 * Wrapper registrations awaiting resolution, appended by UE_DEFINE_MASS_SUBSYSTEM_WRAPPER's static
		 * initializer during the defining module's load and drained by ResolvePendingStaticSubsystemWrappers.
		 * Not synchronized: every producer and consumer runs on the main/game thread.
		 */
		static TArray<FPendingSubsystemWrapperRegistration>& GetPendingSubsystemWrapperRegistry()
		{
			static TArray<FPendingSubsystemWrapperRegistration> Registry;
			return Registry;
		}

		/**
		 * Process-wide list of resolved static subsystem wrappers, drained into each FTypeManager during
		 * RegisterBuiltInTypes(). Entries hold TObjectKeys, never code pointers, so a module unload can at worst
		 * leave a key that resolves null. Same game-thread-only access as the pending registry.
		 */
		static TArray<FStaticSubsystemWrapperEntry>& GetResolvedSubsystemWrapperRegistry()
		{
			static TArray<FStaticSubsystemWrapperEntry> Registry;
			return Registry;
		}
	} // namespace Private

	void RegisterStaticSubsystemWrapper(UClass* (*GetSubsystemClass)(), UScriptStruct* (*GetWrapperStruct)()
		, const bool bGameThreadOnly, const bool bThreadSafeWrite)
	{
		if (GetSubsystemClass == nullptr || GetWrapperStruct == nullptr)
		{
			return;
		}

		// This runs under the loader lock, so it must not call the accessors (the module's UObjects are not
		// registered yet) nor touch the ledger (creating it here fails the DLL load). Dedup by thunk address only
		// guards a same-image double registration; a remount produces a new image with new addresses and is deduped
		// against the resolved registry at resolution time instead.
		TArray<Private::FPendingSubsystemWrapperRegistration>& Registry = Private::GetPendingSubsystemWrapperRegistry();
		const bool bAlreadyPending = Registry.ContainsByPredicate(
			[GetSubsystemClass](const Private::FPendingSubsystemWrapperRegistration& Entry)
			{
				return Entry.GetSubsystemClass == GetSubsystemClass;
			});
		if (bAlreadyPending == false)
		{
			Registry.Add(Private::FPendingSubsystemWrapperRegistration{ GetSubsystemClass, GetWrapperStruct, bGameThreadOnly, bThreadSafeWrite });
		}
	}

	void ResolvePendingStaticSubsystemWrappers()
	{
		TArray<Private::FPendingSubsystemWrapperRegistration>& Pending = Private::GetPendingSubsystemWrapperRegistry();
		if (Pending.IsEmpty())
		{
			return;
		}
		// Recoverable, matching the ledger's own entry points: the entries stay pending and the next game-thread
		// resolution point (registration broadcast, drain, unload sweep) picks them up.
		if (!testableEnsureMsgf(IsInGameThread(), "Static subsystem wrappers have to be resolved on the game thread. Keeping them pending."))
		{
			return;
		}

		TArray<FStaticSubsystemWrapperEntry>& Resolved = Private::GetResolvedSubsystemWrapperRegistry();
		for (const Private::FPendingSubsystemWrapperRegistration& Entry : Pending)
		{
			const UClass* SubsystemClass = Entry.GetSubsystemClass();
			const UScriptStruct* WrapperStruct = Entry.GetWrapperStruct();
			if (!testableEnsureMsgf(SubsystemClass && WrapperStruct
				, "Static subsystem wrapper registration resolved to a null class or wrapper struct; discarding the"
				  " entry - a thunk that returns null cannot resolve better later."))
			{
				continue;
			}

			const TObjectKey<const UClass> SubsystemClassKey(SubsystemClass);
			FStaticSubsystemWrapperEntry* Existing = Resolved.FindByPredicate(
				[&SubsystemClassKey](const FStaticSubsystemWrapperEntry& ResolvedEntry)
				{
					return ResolvedEntry.SubsystemClassKey == SubsystemClassKey;
				});
			if (Existing)
			{
				// same class re-registered (a second DEFINE in another translation unit of the same module);
				// refresh in place so the latest traits win
				Existing->WrapperStructKey = TObjectKey<const UScriptStruct>(WrapperStruct);
				Existing->bGameThreadOnly = Entry.bGameThreadOnly;
				Existing->bThreadSafeWrite = Entry.bThreadSafeWrite;
			}
			else
			{
				Resolved.Add(FStaticSubsystemWrapperEntry{ SubsystemClassKey, TObjectKey<const UScriptStruct>(WrapperStruct)
					, Entry.bGameThreadOnly, Entry.bThreadSafeWrite });
			}
		}
		Pending.Reset();

		// something got resolved, so from here on an unload of its module has to be swept
		EnsureSystemTypeUnloadParticipant();
	}

	TConstArrayView<FStaticSubsystemWrapperEntry> GetStaticSubsystemWrappers()
	{
		// backstop for modules that loaded before the ledger existed to observe their registration broadcast
		ResolvePendingStaticSubsystemWrappers();
		return Private::GetResolvedSubsystemWrapperRegistry();
	}

	void EnsureSystemTypeUnloadParticipant()
	{
		// One process-wide registration; not from the wrapper macro's static initializer, where creating the
		// ledger under the loader lock fails the DLL load. Re-attempted on every call because the ledger can
		// reject a registration (retiring, off-game-thread); the lock keeps the retry exactly-once.
		static FCriticalSection LatchCS;
		static FModuleUnloadParticipantHandle Handle;
		UE::TScopeLock ScopeLock(LatchCS);
		// generation-checked, not just IsValid: a handle stranded by a ledger retire/revive cycle stops passing
		// the currency check, and the re-registration below is what brings the participant back after a revival
		if (ModuleElementLedger::IsParticipantRegistrationCurrent(Handle))
		{
			return;
		}
		// once the OnPreExit retirement has landed there is nothing to re-register with: the attempt would only
		// revive-and-ensure a husk, on every call
		if (FModuleElementLedger::IsRetiredAtExit())
		{
			return;
		}
		Handle.Reset();
		Handle = ModuleElementLedger::RegisterUnloadParticipant(
			[](const EModuleUnloadStage Stage, const FModuleUnloadContext& Context)
			{
				if (Stage != EModuleUnloadStage::TypeInvalidation)
				{
					return;
				}

				// The dying objects are still valid during the sweep (the unload broadcast precedes the engine-side
				// removal), so pending thunks are still callable - resolve them now, since an entry left pending
				// would hold dangling code pointers the moment this unload completes.
				ResolvePendingStaticSubsystemWrappers();

				TArray<FStaticSubsystemWrapperEntry>& Registry = Private::GetResolvedSubsystemWrapperRegistry();
				const int32 NumRemoved = Registry.RemoveAllSwap([&Context](const FStaticSubsystemWrapperEntry& Entry)
					{
						// the wrapper struct is conventionally declared in the subsystem's own header, but nothing
						// enforces a shared module, so both sides get checked
						const UClass* SubsystemClass = Entry.SubsystemClassKey.ResolveObjectPtr();
						const UScriptStruct* WrapperStruct = Entry.WrapperStructKey.ResolveObjectPtr();
						return SubsystemClass == nullptr || WrapperStruct == nullptr
							|| Context.IsUnloading(SubsystemClass->GetPackage()->GetFName())
							|| Context.IsUnloading(WrapperStruct->GetPackage()->GetFName());
					}, EAllowShrinking::No);
				if (NumRemoved > 0)
				{
					UE_LOGF(LogMass, Log, "%s: removed %d static subsystem wrapper registration(s) of unloading packages"
						, __FUNCTION__, NumRemoved);
				}

				// Quarantines the FMassSystemBitSet index of every wrapper struct defined by an unloading package:
				// the tracker's primary entry is keyed on the struct's pointer hash, and a later UScriptStruct on
				// the recycled address would inherit the dead wrapper's index, resolving to the wrong subsystem.
				// Matching by package name keeps this correct on the conservative path, where the precomputed sets
				// are empty. TypeInvalidation runs last: the earlier stages still need these indices resolvable.
				FStructTracker& SystemTracker = FMassSystemBitSetStructTrackerWrapper::StructTracker;
				const int32 NumTypes = SystemTracker.Num();
				for (int32 TypeIndex = 0; TypeIndex < NumTypes; ++TypeIndex)
				{
					const UStruct* Type = SystemTracker.GetStructType(TypeIndex);
					// runtime-fabricated FGenericSystemWrapper subclasses live in the transient package, which never
					// appears in an unload event, so they need no explicit exclusion here
					if (Type && Context.IsUnloading(Type->GetPackage()->GetFName()))
					{
						SystemTracker.MarkStructTypeDead(Type);
						UE_LOGF(LogMass, Log, "%s: dead-marked system type %ls of unloading package %ls"
							, __FUNCTION__, *Type->GetName(), *Type->GetPackage()->GetName());
					}
				}
			}
			, TEXT("MassSystemTypeTracker"));
	}
} // namespace UE::Mass
