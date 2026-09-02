// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPromiseDerivation.h"

#include "ControlRig.h"
#include "ModularRig.h"
#include "Promises/Derivation/RigPromiseByteCodeDerivation.h"
#include "RigVMCore/RigVM.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyElements.h"
#include "Rigs/RigSpawnKey.h"

namespace UE::ControlRigEditor::Promises
{
	namespace RigPromiseDerivationDetails
	{
		using FSpawnKeyAndType = TPair<FRigSpawnKey, uint8>;

		/** Returns the spawn key and element type of every element the construction created. */
		[[nodiscard]] static TSet<FSpawnKeyAndType> CollectSpawnedElements(const URigHierarchy& InConstructedHierarchy)
		{
			TSet<FSpawnKeyAndType> SpawnedElements;

			for (const FRigBaseElement* const Element : InConstructedHierarchy.GetElements())
			{
				if (!Element || !UE::ControlRig::Promises::IsPromisableElementType(Element->GetType()))
				{
					continue;
				}

				const FRigSpawnKey* const SpawnKey = InConstructedHierarchy.FindSpawnKey(Element);
				if (!SpawnKey)
				{
					continue;
				}

				SpawnedElements.Add(FSpawnKeyAndType(*SpawnKey, static_cast<uint8>(Element->GetType())));
			}

			return SpawnedElements;
		}

		/**
		 * Files each byte-code promise as tenable or untenable.
		 * A promise is tenable where its elements are present and nothing makes it conditional.
		 */
		[[nodiscard]] static FRigPromiseStore FileSpawnedPromises(
			const UControlRig& InRig,
			const FRigPromiseByteCodeDerivationResult& InByteCodeDerived,
			const TSet<FSpawnKeyAndType>& InSpawnedElements)
		{
			// A stamped name holds the prefix without its last character, so drop that character here too.
			const FString& ModulePrefix = InRig.GetRigModulePrefix();
			const FName RunningModuleName = ModulePrefix.IsEmpty() ? NAME_None : FName(*ModulePrefix.LeftChop(1));

			FRigPromiseStore FiledStore;

			for (const FRigByteCodeDerivedPromise& DerivedPromise : InByteCodeDerived.Promises)
			{
				FRigPromise Promise = DerivedPromise.Promise;

				const bool bElementsPresent = Promise.SpawnSite.IsSet() &&
					InSpawnedElements.Contains(FSpawnKeyAndType(
						FRigSpawnKey{ RunningModuleName, Promise.SpawnSite->GetCallPath() },
						static_cast<uint8>(Promise.ElementType)));

				const bool bTenable = bElementsPresent && !Promise.IsConditional();

				TArray<FRigPromise>& FiledSide = bTenable ? FiledStore.TenablePromises : FiledStore.UntenablePromises;

				FiledSide.Add(MoveTemp(Promise));
			}

			return FiledStore;
		}

		/** Returns an ID the same graph yields on every derivation, so it survives a recompile. */
		[[nodiscard]] static FGuid DeriveStablePromiseID(const FRigPromise& InPromise)
		{
			static const FRigPromiseNodePath NoNodePath;

			const FRigPromiseNodePath& NodePath = InPromise.SpawnSite.IsSet() ?
				InPromise.SpawnSite->GetNodePath() :
				NoNodePath;

			const uint64 Hash = HashCombine(
				HashCombine(GetTypeHash(NodePath), GetTypeHash(InPromise.Name)),
				GetTypeHash(InPromise.ElementType));

			return FGuid::NewDeterministicGuid(NodePath.GetSpawnNode().ToString(), Hash);
		}

		/**
		 * Derives what the module instance promises, replacing whatever store it carried.
		 *
		 * Writes onto the instance and never onto the asset. Returns false where the instance offers no byte
		 * code, leaving the store it carried untouched.
		 */
		[[nodiscard]] static bool DeriveStoreFromInstance(
			UControlRig& InModuleRig,
			const TSet<FSpawnKeyAndType>& InSpawnedElements)
		{
			// The instance ran, so its own VM holds the byte code the construction executed.
			const URigVM* const ModuleVM = InModuleRig.GetVM();
			if (!ModuleVM)
			{
				return false;
			}

			const FRigPromiseByteCodeDerivationResult ByteCodeDerived =
				FRigPromiseByteCodeDerivation(ModuleVM->GetByteCode()).Compute();

			FRigPromiseStore DerivedStore = FileSpawnedPromises(InModuleRig, ByteCodeDerived, InSpawnedElements);

			for (TArray<FRigPromise>* const FiledSide : { &DerivedStore.TenablePromises, &DerivedStore.UntenablePromises })
			{
				for (FRigPromise& DerivedPromise : *FiledSide)
				{
					DerivedPromise.Key.ID = DeriveStablePromiseID(DerivedPromise);
				}
			}

			InModuleRig.HierarchySettings.PromiseStore = MoveTemp(DerivedStore);

			return true;
		}

		/**
		 * Adds what each module instance promises to the modular rig's store, in module then promise order.
		 *
		 * A modular rig runs no graph, so its modules take the byte-code level's place.
		 * Stamps each promise with the instance which promises it.
		 */
		static void CollectModulePromises(
			const UModularRig& InConstructedRig,
			const TSet<FSpawnKeyAndType>& InSpawnedElements,
			FRigPromiseStore& OutStore)
		{
			InConstructedRig.ForEachModule([&InSpawnedElements, &OutStore](const FRigModuleInstance* InModuleInstance) -> bool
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

					// When a rig module already stores promises, use its promises rather than deriving here.
					const FRigPromiseStore& InstanceStore = ModuleRig->HierarchySettings.PromiseStore;

					const bool bInstanceCarriesNoStore =
						InstanceStore.TenablePromises.IsEmpty() && InstanceStore.UntenablePromises.IsEmpty();

					if (bInstanceCarriesNoStore && !DeriveStoreFromInstance(*ModuleRig, InSpawnedElements))
					{
						return true;
					}

					for (const TArray<FRigPromise>* const ModuleSide :
						{ &InstanceStore.TenablePromises, &InstanceStore.UntenablePromises })
					{
						// The module filed on what its own run produced, so each promise keeps the side it sits on.
						TArray<FRigPromise>& FiledSide = ModuleSide == &InstanceStore.TenablePromises ?
							OutStore.TenablePromises :
							OutStore.UntenablePromises;

						for (const FRigPromise& ModulePromise : *ModuleSide)
						{
							FRigPromise TakenOnPromise = ModulePromise;
							TakenOnPromise.Key.ModuleName = InModuleInstance->Name;

							FiledSide.Add(MoveTemp(TakenOnPromise));
						}
					}

					return true;
				});
		}
	}

	FRigPromiseDerivation::FRigPromiseDerivation(
		const UControlRig& InConstructedRig,
		const FRigPromiseByteCodeDerivationResult& InByteCodeDerived,
		FRigPromiseStore& InOutPromiseStore)
		: ConstructedRig(InConstructedRig)
		, ByteCodeDerived(InByteCodeDerived)
		, PromiseStore(InOutPromiseStore)
	{
	}

	FRigPromiseDerivationResult FRigPromiseDerivation::ComputeAfterConstruction()
	{
		using namespace UE::ControlRigEditor::Promises::RigPromiseDerivationDetails;

		FRigPromiseDerivationResult Result;

		const URigHierarchy* const ConstructedHierarchy = ConstructedRig.GetHierarchy();
		if (!ConstructedHierarchy)
		{
			return Result;
		}

		const TSet<FSpawnKeyAndType> SpawnedElements = CollectSpawnedElements(*ConstructedHierarchy);

		FRigPromiseStore DerivedStore = FileSpawnedPromises(ConstructedRig, ByteCodeDerived, SpawnedElements);

		// The store still holds the last derivation here, so a promise covering the same nodes keeps its identity.
		TSet<FRigPromiseKey> TakenPromiseKeys;
		TakenPromiseKeys.Reserve(ByteCodeDerived.Promises.Num());

		for (TArray<FRigPromise>* const FiledSide : { &DerivedStore.TenablePromises, &DerivedStore.UntenablePromises })
		{
			for (FRigPromise& DerivedPromise : *FiledSide)
			{
				const FRigPromise* const StoredPromise = FindStoredPromise(DerivedPromise, TakenPromiseKeys);
				DerivedPromise.Key.ID = StoredPromise ? StoredPromise->Key.ID : FGuid::NewGuid();

				TakenPromiseKeys.Add(DerivedPromise.Key);
			}
		}

		// A modular rig runs no graph, so its modules supply the promises.
		if (const UModularRig* const ConstructedModularRig = Cast<UModularRig>(&ConstructedRig))
		{
			CollectModulePromises(*ConstructedModularRig, SpawnedElements, DerivedStore);
		}

		Result.bPromisesChanged = !(DerivedStore == PromiseStore);

		PromiseStore = MoveTemp(DerivedStore);

		return Result;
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
			{ &PromiseStore.TenablePromises, &PromiseStore.UntenablePromises })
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
