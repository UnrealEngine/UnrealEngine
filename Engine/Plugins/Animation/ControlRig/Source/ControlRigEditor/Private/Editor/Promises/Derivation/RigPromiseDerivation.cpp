// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPromiseDerivation.h"

#include "Containers/Map.h"
#include "ControlRig.h"
#include "ModularRig.h"
#include "Promises/Derivation/RigPromiseByteCodeDerivation.h"
#include "Promises/Derivation/RigPromisePostConstructDerivation.h"
#include "RigVMCore/RigVM.h"
#include "Rigs/RigHierarchy.h"

namespace UE::ControlRigEditor::Promises
{
	namespace RigPromiseDerivationDetails
	{
		/** Files one promise as tenable or untenable. */
		static void FileDerivedPromise(
			const FRigPromise& InPromise,
			TArray<FRigPromise>& OutTenablePromises,
			TArray<FRigPromise>& OutUntenablePromises)
		{
			TArray<FRigPromise>& FiledSide = InPromise.IsConditional() ?
				OutUntenablePromises :
				OutTenablePromises;

			FiledSide.Add(InPromise);
		}

		/** Files every promise a spawn site produced. */
		static void FileSpawnedPromises(
			TConstArrayView<FRigPromise> InPromises,
			TArray<FRigPromise>& OutTenablePromises,
			TArray<FRigPromise>& OutUntenablePromises)
		{
			for (const FRigPromise& Promise : InPromises)
			{
				FileDerivedPromise(Promise, OutTenablePromises, OutUntenablePromises);
			}
		}

		/** Returns true where the derived promise guarantees less than the stored one did, weakening the promise. */
		[[nodiscard]] static bool IsPromiseWeakened(
			const FRigPromise& InStoredPromise,
			const FRigPromise& InDerivedPromise)
		{
			const bool bCoversTheSameThing = InDerivedPromise.ElementType == InStoredPromise.ElementType &&
				InDerivedPromise.Name == InStoredPromise.Name;

			if (!bCoversTheSameThing || InDerivedPromise.MinCount < InStoredPromise.MinCount)
			{
				return true;
			}

			// An unset ceiling is unbounded, so it holds whatever ceiling the stored promise carried.
			if (!InDerivedPromise.MaxCount.IsSet())
			{
				return false;
			}

			return !InStoredPromise.MaxCount.IsSet() ||
				InDerivedPromise.MaxCount.GetValue() < InStoredPromise.MaxCount.GetValue();
		}

		/** Returns the ID a promise takes on every derivation. Stable across sessions. */
		[[nodiscard]] static FGuid DeriveStablePromiseID(const FRigPromise& InPromise)
		{
			// ElementType seeds the hash, so two promises under one Name take different IDs.
			FGuid PromiseID = FGuid::NewDeterministicGuid(
				InPromise.Name.ToString(),
				static_cast<uint64>(InPromise.ElementType));

			if (InPromise.SpawnSite.IsSet())
			{
				// FGuid::Combine folds in node order, so two spawn sites reaching one node through
				// different outer nodes take different IDs.
				for (const FSoftObjectPath& SpawnNode : InPromise.SpawnSite->GetNodePath().GetNodes())
				{
					const FGuid SpawnNodeID = FGuid::NewDeterministicGuid(SpawnNode.ToString());

					PromiseID = FGuid::Combine(PromiseID, SpawnNodeID);
				}
			}

			return PromiseID;
		}

		/** 
		 * Derives what one module instance promises from its own byte code. 
		 * Static elements (e.g. curves) from the module are currently note considered.
		 */
		[[nodiscard]] static TArray<FRigPromise> DerivePromisesFromInstance(UControlRig& InModuleRig)
		{
			// The instance ran, so its own VM holds the byte code the construction executed.
			const URigVM* const ModuleVM = InModuleRig.GetVM();
			if (!ModuleVM)
			{
				return {};
			}

			TArray<FRigPromise> Promises = FRigPromiseByteCodeDerivation(ModuleVM->GetByteCode()).Compute().Promises;

			for (FRigPromise& Promise : Promises)
			{
				Promise.Key.ID = DeriveStablePromiseID(Promise);
			}

			return Promises;
		}

		/**
		 * Derives what the module instances of a modular rig promise, each promise carryies the instance which
		 * promises it. Note tenability is not deduced here, it is deduced from what is connected in the modular rig.
		 */
		[[nodiscard]] static TArray<FRigPromise> DeriveModulePromises(const UModularRig& InConstructedRig)
		{
			TArray<FRigPromise> Promises;

			InConstructedRig.ForEachModule([&Promises](const FRigModuleInstance* InModuleInstance) -> bool
				{
					UControlRig* const ModuleRig = InModuleInstance ? InModuleInstance->GetRig() : nullptr;
					if (!ModuleRig)
					{
						return true;
					}

					// An unresolved required connector stops the module before any event runs, so it promises nothing.
					if (!ModuleRig->AllConnectorsAreResolved())
					{
						return true;
					}

					// A module asset which was compiled already stored its promises, so those IDs are the ones the
					// asset owns and a derivation here would replace them.
					const FRigPromiseStore& InstanceStore = ModuleRig->HierarchySettings.PromiseStore;

					const bool bInstanceCarriesStore =
						!InstanceStore.GetTenablePromises().IsEmpty() || !InstanceStore.GetUntenablePromises().IsEmpty();

					TArray<FRigPromise> InstancePromises;
					if (bInstanceCarriesStore)
					{
						InstancePromises.Reserve(
							InstanceStore.GetTenablePromises().Num() + InstanceStore.GetUntenablePromises().Num());

						InstancePromises.Append(InstanceStore.GetTenablePromises());
						InstancePromises.Append(InstanceStore.GetUntenablePromises());
					}
					else
					{
						InstancePromises = DerivePromisesFromInstance(*ModuleRig);
					}

					for (FRigPromise& InstancePromise : InstancePromises)
					{
						InstancePromise.Key.ModuleName = InModuleInstance->Name;
					}

					Promises.Append(InstancePromises);

					return true;
				});

			return Promises;
		}
	}

	FRigPromiseDerivation::FRigPromiseDerivation(
		UControlRig& InConstructedRig,
		URigHierarchy& InAssetHierarchy,
		FRigPromiseStore& InOutPromiseStore)
		: ConstructedRig(InConstructedRig)
		, AssetHierarchy(InAssetHierarchy)
		, PromiseStore(InOutPromiseStore)
	{
	}

	FRigPromiseDerivationResult FRigPromiseDerivation::ComputeAfterConstruction()
	{
		using namespace UE::ControlRigEditor::Promises::RigPromiseDerivationDetails;

		const URigVM* const VM = ConstructedRig.GetVM();
		const URigHierarchy* const Hierarchy = ConstructedRig.GetHierarchy();
		if (!VM || !Hierarchy)
		{
			// Clear the store explicitly, if the rig was fully emptied.
			FRigPromiseStore ClearedStore;
			ClearedStore.SetPromises({}, {});

			return MergePromises(ClearedStore);
		}		

		// Derive promises for dynamic elements from byte code
		const FRigPromiseByteCodeDerivationResult ByteCodeDerivationResult =
			FRigPromiseByteCodeDerivation(ConstructedRig.GetVM()->GetByteCode()).Compute();

		const FRigPromisePostConstructDerivationResult PostConstructDerivationResult =
			FRigPromisePostConstructDerivation(ConstructedRig).Compute();

		TArray<FRigPromise> SpawnedPromises = ByteCodeDerivationResult.Promises;
		AssignSpawnedPromiseIdentities(SpawnedPromises);

		// Derive promises for static elements from the constructed rig
		TArray<FRigPromise> StaticPromises = PostConstructDerivationResult.Promises;
		AssignStaticPromiseIdentities(StaticPromises);

		TArray<FRigPromise> DerivedTenablePromises;
		TArray<FRigPromise> DerivedUntenablePromises;
		FileSpawnedPromises(SpawnedPromises, DerivedTenablePromises, DerivedUntenablePromises);

		for (const FRigPromise& StaticPromise : StaticPromises)
		{
			FileDerivedPromise(StaticPromise, DerivedTenablePromises, DerivedUntenablePromises);
		}

		// For Modular Rigs, derive its dynamic elements from its module instance
		if (const UModularRig* const ConstructedModularRig = Cast<UModularRig>(&ConstructedRig))
		{
			const TArray<FRigPromise> ModulePromises = DeriveModulePromises(*ConstructedModularRig);

			FileSpawnedPromises(ModulePromises, DerivedTenablePromises, DerivedUntenablePromises);
		}

		FRigPromiseStore DerivedStore;
		DerivedStore.SetPromises(DerivedTenablePromises, DerivedUntenablePromises);

		return MergePromises(DerivedStore);
	}

	FRigPromiseDerivationResult FRigPromiseDerivation::MergePromises(const FRigPromiseStore& InDerivedStore)
	{
		using namespace UE::ControlRigEditor::Promises::RigPromiseDerivationDetails;

		FRigPromiseDerivationResult Result;
		Result.bPromisesChanged = !InDerivedStore.ArePromisesEqual(PromiseStore);

		TSet<FRigPromiseKey> DerivedPromiseKeys;
		DerivedPromiseKeys.Reserve(
			InDerivedStore.GetTenablePromises().Num() + InDerivedStore.GetUntenablePromises().Num());

		TMap<FRigPromiseKey, const FRigPromise*> DerivedTenablePromises;
		DerivedTenablePromises.Reserve(InDerivedStore.GetTenablePromises().Num());

		for (const FRigPromise& DerivedPromise : InDerivedStore.GetTenablePromises())
		{
			DerivedPromiseKeys.Add(DerivedPromise.Key);
			DerivedTenablePromises.Add(DerivedPromise.Key, &DerivedPromise);
		}

		for (const FRigPromise& DerivedPromise : InDerivedStore.GetUntenablePromises())
		{
			DerivedPromiseKeys.Add(DerivedPromise.Key);
		}

		// Remember those promises that are in the old store but no longer derived as lost promises.
		for (const TArray<FRigPromise>* const StoredSide :
			{ &PromiseStore.GetTenablePromises(), &PromiseStore.GetUntenablePromises() })
		{
			for (const FRigPromise& StoredPromise : *StoredSide)
			{
				if (!DerivedPromiseKeys.Contains(StoredPromise.Key))
				{
					Result.LostPromises.Add(StoredPromise);
				}
			}
		}

		// Remember those promises that weakened their condition as weakened promises.
		for (const FRigPromise& StoredPromise : PromiseStore.GetTenablePromises())
		{
			if (!DerivedPromiseKeys.Contains(StoredPromise.Key))
			{
				continue;
			}

			const FRigPromise* const* const DerivedPromise = DerivedTenablePromises.Find(StoredPromise.Key);

			const bool bWeakened = !DerivedPromise ||
				IsPromiseWeakened(StoredPromise, **DerivedPromise);

			if (bWeakened)
			{
				Result.WeakenedPromises.Add(StoredPromise.Key);
			}
		}

		PromiseStore = InDerivedStore;

		return Result;
	}

	void FRigPromiseDerivation::AssignSpawnedPromiseIdentities(TArrayView<FRigPromise> InOutPromises) const
	{
		// The store still holds the last derivation here, so a promise covering the same nodes keeps its identity.
		TSet<FRigPromiseKey> TakenPromiseKeys;
		TakenPromiseKeys.Reserve(InOutPromises.Num());

		for (FRigPromise& DerivedPromise : InOutPromises)
		{
			const FRigPromise* const StoredPromise = FindStoredPromise(DerivedPromise, TakenPromiseKeys);
			DerivedPromise.Key.ID = StoredPromise ? StoredPromise->Key.ID : FGuid::NewGuid();

			TakenPromiseKeys.Add(DerivedPromise.Key);
		}
	}

	void FRigPromiseDerivation::AssignStaticPromiseIdentities(TArrayView<FRigPromise> InOutPromises)
	{
		// The store still holds the last derivation here, so a promise covering the same nodes keeps its identity.
		TSet<FGuid> TakenPromiseIDs;
		TakenPromiseIDs.Reserve(InOutPromises.Num());

		for (FRigPromise& StaticPromise : InOutPromises)
		{
			// Duplicating an element duplicates its metadata, so the first promise using an ID keeps it,
			// a second promise with same ID gets a new one.
			const bool bKeepsCarriedID =
				StaticPromise.Key.ID.IsValid() && !TakenPromiseIDs.Contains(StaticPromise.Key.ID);

			if (!bKeepsCarriedID)
			{
				StaticPromise.Key.ID = FGuid::NewGuid();

				const FRigElementKey StaticElementKey(StaticPromise.Name, StaticPromise.ElementType);
				const FName PromiseIDMetadataName = UE::ControlRig::Promises::GetPromiseIDMetadataName();

				// A compile copies the asset hierarchy over every other one, so only this write survives it.
				const bool bIDWritten = AssetHierarchy.SetNameMetadata(
					StaticElementKey,
					PromiseIDMetadataName,
					FName(*StaticPromise.Key.ID.ToString(EGuidFormats::Digits)));

				// The class default object's hierarchy listens to the asset's and each instance listens to
				// that, so the fresh ID reaches the elements this derivation just read.
				if (ensureMsgf(
					bIDWritten,
					TEXT("failed to set the promise ID metadata on %s"),
					*StaticElementKey.ToString()))
				{
					AssetHierarchy.PropagateMetadata(StaticElementKey, PromiseIDMetadataName);
				}
			}

			TakenPromiseIDs.Add(StaticPromise.Key.ID);
		}
	}

	const FRigPromise* FRigPromiseDerivation::FindStoredPromise(
		const FRigPromise& InDerived,
		const TSet<FRigPromiseKey>& InTakenPromiseKeys) const
	{
		if (!InDerived.SpawnSite.IsSet() || InDerived.SpawnSite->GetNodePath().IsEmpty())
		{
			return nullptr;
		}

		for (const TArray<FRigPromise>* const StoredSide :
			{ &PromiseStore.GetTenablePromises(), &PromiseStore.GetUntenablePromises() })
		{
			for (const FRigPromise& StoredPromise : *StoredSide)
			{
				const bool bCoversTheSameNodes = StoredPromise.SpawnSite.IsSet() &&
					StoredPromise.Key.ID.IsValid() &&
					StoredPromise.SpawnSite->GetNodePath() == InDerived.SpawnSite->GetNodePath() &&
					StoredPromise.ElementType == InDerived.ElementType &&
					StoredPromise.Key.ModuleName == InDerived.Key.ModuleName &&
					!InTakenPromiseKeys.Contains(StoredPromise.Key);

				if (bCoversTheSameNodes)
				{
					return &StoredPromise;
				}
			}
		}

		return nullptr;
	}
}
