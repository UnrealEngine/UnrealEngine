// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigPromiseDerivation.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "ControlRig.h"
#include "ModularRig.h"
#include "Promises/Derivation/RigPromiseByteCodeDerivation.h"
#include "Promises/Derivation/RigPromisePostConstructDerivation.h"
#include "RigVMCore/RigVM.h"
#include "Rigs/RigHierarchy.h"
#include "Templates/Function.h"
#include "UObject/Class.h"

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
			// Not the label: the caller matched these two on Key already, and qualification moves a label
			// when an unrelated promise starts or stops colliding with it, which weakens nothing.
			const bool bCoversTheSameThing = InDerivedPromise.ElementType == InStoredPromise.ElementType;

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

		/**
		 * Returns the node's own name out of its soft object path, for use as a label qualifier.
		 *
		 * Not GetAssetName: every node in one rig shares the asset name, so it separates nothing.
		 */
		[[nodiscard]] static FString FindNodeNameSegment(const FSoftObjectPath& InNodePath)
		{
			const FString SubPath(InNodePath.GetSubPathUtf8String());
			if (SubPath.IsEmpty())
			{
				return FString();
			}

			FString NodeName = SubPath;

			int32 LastSeparator = INDEX_NONE;
			if (SubPath.FindLastChar(TEXT('.'), LastSeparator) && LastSeparator + 1 < SubPath.Len())
			{
				NodeName = SubPath.RightChop(LastSeparator + 1);
			}

			return NodeName;
		}

		/**
		 * Qualifies the labels of promises sharing one, so every label in the set addresses exactly one.
		 *
		 * Qualifies only what collides, rather than qualifying everything and shortening back: a label
		 * nothing else carries is already its own shortest unique form.
		 *
		 * Prepends context and never touches the leaf, so the Name pin's authored string survives verbatim
		 * as the last segment. Identity hashes DerivedName, which this leaves alone.
		 */
		static void QualifyCollidingLabels(TArrayView<FRigPromise> InOutPromises)
		{
			// By label alone, not label and type: the address grammar carries no type, so two promises of
			// different types under one label still collide.
			TMap<FName, TArray<int32>> ByLabel;
			for (int32 PromiseIndex = 0; PromiseIndex < InOutPromises.Num(); PromiseIndex++)
			{
				ByLabel.FindOrAdd(InOutPromises[PromiseIndex].Label).Add(PromiseIndex);
			}

			const UEnum* const ElementTypeEnum = StaticEnum<ERigElementType>();

			for (const TPair<FName, TArray<int32>>& Group : ByLabel)
			{
				if (Group.Value.Num() < 2)
				{
					continue;
				}

				// A group whose members share every segment stays colliding, and its address is refused as
				// it is today rather than made wrong.
				const TArray<TFunction<FString(const FRigPromise&)>> Candidates =
				{
					[ElementTypeEnum](const FRigPromise& InPromise)
					{
						return ElementTypeEnum ?
							ElementTypeEnum->GetNameStringByValue(static_cast<int64>(InPromise.ElementType)) :
							FString();
					},
					[](const FRigPromise& InPromise)
					{
						if (InPromise.SpawnSites.IsEmpty())
						{
							return FString();
						}

						const TConstArrayView<FSoftObjectPath> Nodes =
							InPromise.SpawnSites[0].GetNodePath().GetNodes();

						return Nodes.Num() >= 2 ?
							FindNodeNameSegment(Nodes[Nodes.Num() - 2]) :
							FString();
					},
					[](const FRigPromise& InPromise)
					{
						if (InPromise.SpawnSites.IsEmpty())
						{
							return FString();
						}

						// Last because it names a node rather than anything an author would recognise. Not a
						// fallback that always works: two call sites into one function share a spawn node,
						// so a group the candidates cannot separate stays colliding.
						return FindNodeNameSegment(InPromise.SpawnSites[0].GetSpawnNode());
					},
				};

				TArray<FString> Qualifiers;
				Qualifiers.SetNum(Group.Value.Num());

				for (const TFunction<FString(const FRigPromise&)>& Candidate : Candidates)
				{
					TSet<FString> Distinct;
					bool bEverySegmentPresent = true;

					for (int32 GroupIndex = 0; GroupIndex < Group.Value.Num(); GroupIndex++)
					{
						const FString Segment = Candidate(InOutPromises[Group.Value[GroupIndex]]);
						if (Segment.IsEmpty())
						{
							bEverySegmentPresent = false;
							break;
						}

						Qualifiers[GroupIndex] = Segment;
						Distinct.Add(Segment);
					}

					if (bEverySegmentPresent && Distinct.Num() == Group.Value.Num())
					{
						for (int32 GroupIndex = 0; GroupIndex < Group.Value.Num(); GroupIndex++)
						{
							FRigPromise& Promise = InOutPromises[Group.Value[GroupIndex]];

							Promise.Label = FName(*FString::Printf(
								TEXT("%s/%s"), *Qualifiers[GroupIndex], *Promise.Label.ToString()));
						}

						break;
					}
				}
			}
		}

		/** Returns the ID a promise takes on every derivation. Stable across sessions. */
		[[nodiscard]] static FGuid DeriveStablePromiseID(const FRigPromise& InPromise)
		{
			// A merged promise is keyed from the branch instead: none of the spawns it absorbed is the one
			// it stood for, so folding its first site in would tie it to whichever arm happened to be first.
			if (const FGuid MergedID = InPromise.GetMergedIdentity(); MergedID.IsValid())
			{
				return MergedID;
			}

			FGuid PromiseID = InPromise.GetIdentityBase();

			if (!InPromise.SpawnSites.IsEmpty())
			{
				// FGuid::Combine folds in node order, so two spawn sites reaching one node through
				// different outer nodes take different IDs.
				for (const FSoftObjectPath& SpawnNode : InPromise.SpawnSites[0].GetNodePath().GetNodes())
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

			const FRigPromiseByteCodeDerivationResult ModuleResult =
				FRigPromiseByteCodeDerivation(ModuleVM->GetByteCode()).Compute();

			TArray<FRigPromise> Promises = ModuleResult.Promises;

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

		// Over every promise at once, because a label is ambiguous against the whole contract rather than
		// within one of its parts. Last, so a moved label cannot disturb an assigned identity.
		SpawnedPromises.Append(StaticPromises);
		QualifyCollidingLabels(SpawnedPromises);

		TArray<FRigPromise> DerivedTenablePromises;
		TArray<FRigPromise> DerivedUntenablePromises;
		FileSpawnedPromises(SpawnedPromises, DerivedTenablePromises, DerivedUntenablePromises);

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
			// A merged promise is keyed from its branch, which the store cannot answer for: it stands for
			// alternatives rather than for any one spawn, so no stored single-site promise matches it.
			if (const FGuid MergedID = DerivedPromise.GetMergedIdentity(); MergedID.IsValid())
			{
				DerivedPromise.Key.ID = MergedID;
			}
			else
			{
				const FRigPromise* const StoredPromise = FindStoredPromise(DerivedPromise, TakenPromiseKeys);
				DerivedPromise.Key.ID = StoredPromise ? StoredPromise->Key.ID : FGuid::NewGuid();
			}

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

				const FRigElementKey StaticElementKey(StaticPromise.Label, StaticPromise.ElementType);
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
		// Only unmerged promises reach here, so the derived one holds a single site. A stored one may hold
		// several, from a merge on an earlier derivation, so its first site is what they match on.
		if (InDerived.SpawnSites.IsEmpty() || InDerived.SpawnSites[0].GetNodePath().IsEmpty())
		{
			return nullptr;
		}

		for (const TArray<FRigPromise>* const StoredSide :
			{ &PromiseStore.GetTenablePromises(), &PromiseStore.GetUntenablePromises() })
		{
			for (const FRigPromise& StoredPromise : *StoredSide)
			{
				const bool bCoversTheSameNodes = !StoredPromise.SpawnSites.IsEmpty() &&
					StoredPromise.Key.ID.IsValid() &&
					StoredPromise.SpawnSites[0].GetNodePath() == InDerived.SpawnSites[0].GetNodePath() &&
					StoredPromise.ElementType == InDerived.ElementType &&
					StoredPromise.ControlType == InDerived.ControlType &&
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
