// Copyright Epic Games, Inc. All Rights Reserved.

#include "Promises/RigPromiseResolution.h"

#include "ControlRig.h"
#include "Misc/AssertionMacros.h"
#include "Promises/RigPromise.h"
#include "Promises/RigPromiseStore.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyElements.h"
#include "Rigs/RigSpawnKey.h"

namespace UE::ControlRig::Promises
{
	namespace RigPromiseResolutionDetails
	{
		/**
		 * Maps each spawn key and element type to its related elements in the constructed hierarchy.
		 *
		 * Mind a promise covers exactly one element type but the import skeleton node creates elements of various types.
		 */
		[[nodiscard]] static TMap<TPair<FRigSpawnKey, uint8>, TArray<FRigElementKey>> CreateSpawnKeyToElementKeysMap(
			const URigHierarchy& InConstructedHierarchy)
		{
			TMap<TPair<FRigSpawnKey, uint8>, TArray<FRigElementKey>> SpawnedElements;

			for (const FRigBaseElement* const Element : InConstructedHierarchy.GetElements())
			{
				if (!Element || !IsPromisableElementType(Element->GetType()))
				{
					continue;
				}

				const FRigSpawnKey* const SpawnKey = InConstructedHierarchy.FindSpawnKey(Element);
				if (!SpawnKey)
				{
					continue;
				}

				const TPair<FRigSpawnKey, uint8> SpawnKeyAndType(*SpawnKey, static_cast<uint8>(Element->GetType()));

				SpawnedElements.FindOrAdd(SpawnKeyAndType).Add(Element->GetKey());
			}

			return SpawnedElements;
		}
	}

	FRigPromiseResolution::FRigPromiseResolution(
		const UControlRig& InConstructedRig,
		const FRigPromiseStore& InPromiseStore)
	{
		using namespace UE::ControlRig::Promises::RigPromiseResolutionDetails;

		const URigHierarchy* const ConstructedHierarchy = InConstructedRig.GetHierarchy();
		if (!ConstructedHierarchy)
		{
			return;
		}

		const TMap<TPair<FRigSpawnKey, uint8>, TArray<FRigElementKey>> SpawnedElements =
			CreateSpawnKeyToElementKeysMap(*ConstructedHierarchy);

		// A construction drops the prefix's trailing suffix character before it stamps the name.
		const FString& ModulePrefix = InConstructedRig.GetRigModulePrefix();
		const FName RunningModuleName = ModulePrefix.IsEmpty() ? NAME_None : FName(*ModulePrefix.LeftChop(1));

		const int32 NumPromises = InPromiseStore.TenablePromises.Num() + InPromiseStore.UntenablePromises.Num();
		PromiseKeyToResolutionMap.Reserve(NumPromises);

		const auto ResolvePromise =
			[&SpawnedElements, &RunningModuleName, this](
				const FRigPromise& InPromise,
				const bool bInTenable)
			{
				const FRigPromiseKey& PromiseKey = InPromise.Key;

				// A second promise under one key would replace what the first resolved to, so keep the first.
				const bool bKeyAlreadyResolved = PromiseKeyToResolutionMap.Contains(PromiseKey);
				if (!ensureMsgf(!bKeyAlreadyResolved,
					TEXT("Two promises of module '%s' carry the ID %s, so only the first one resolves."),
					*PromiseKey.ModuleName.ToString(),
					*PromiseKey.ID.ToString()))
				{
					return;
				}

				FRigResolvedPromise& Resolved = PromiseKeyToResolutionMap.Add(PromiseKey);
				Resolved.Key = PromiseKey;
				Resolved.bTenable = bInTenable;

				if (!InPromise.SpawnSite.IsSet())
				{
					return;
				}

				const FName SpawnModuleName = PromiseKey.ModuleName.IsNone() ?
					RunningModuleName :
					PromiseKey.ModuleName;

				const FRigSpawnKey SpawnKey{ SpawnModuleName, InPromise.SpawnSite->GetCallPath() };
				const TPair<FRigSpawnKey, uint8> SpawnKeyAndType(
					SpawnKey,
					static_cast<uint8>(InPromise.ElementType));

				if (const TArray<FRigElementKey>* const SpawnedKeys = SpawnedElements.Find(SpawnKeyAndType))
				{
					Resolved.Elements = *SpawnedKeys;
				}
			};

		for (const FRigPromise& TenablePromise : InPromiseStore.TenablePromises)
		{
			constexpr bool bTenable = true;
			ResolvePromise(TenablePromise, bTenable);
		}

		for (const FRigPromise& UntenablePromise : InPromiseStore.UntenablePromises)
		{
			constexpr bool bTenable = false;
			ResolvePromise(UntenablePromise, bTenable);
		}
	}

	const FRigResolvedPromise* FRigPromiseResolution::FindResolution(const FRigPromise& InPromise) const
	{
		return PromiseKeyToResolutionMap.Find(InPromise.Key);
	}
}
