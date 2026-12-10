// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
// TMap<FPackageId, ...> below needs the complete type; the IO headers only
// forward-declare it. Relying on another header to have pulled it in is what makes a
// file like this compile in unity and fail non-unity.
#include "IO/PackageId.h"
#include "IO/IoChunkId.h"
#include "IO/IoDispatcher.h"
#include "IO/IoContainerHeader.h"
#include "AssetDependency.h"

struct FIoStoreAssetInfo;
enum class EContainerVariantPreference : uint8;

/**
 * RAII lock that may be no lock at all.
 *
 * An immutable implementation returns nullptr from IAssetGraph::GetReadLock() and pays a
 * predictable branch; a mutable one returns its critical section. Callers never see this type --
 * it exists so the base class can honour whatever the derived class asks for, without the base
 * needing to know which it got.
 */
class FAssetGraphReadLock
{
public:
	explicit FAssetGraphReadLock(FCriticalSection* InLock)
		: Lock(InLock)
	{
		if (Lock)
		{
			Lock->Lock();
		}
	}

	~FAssetGraphReadLock()
	{
		if (Lock)
		{
			Lock->Unlock();
		}
	}

	FAssetGraphReadLock(FAssetGraphReadLock&& Other)
		: Lock(Other.Lock)
	{
		Other.Lock = nullptr;
	}

	FAssetGraphReadLock(const FAssetGraphReadLock&) = delete;
	FAssetGraphReadLock& operator=(const FAssetGraphReadLock&) = delete;
	FAssetGraphReadLock& operator=(FAssetGraphReadLock&&) = delete;

private:
	FCriticalSection* Lock = nullptr;
};

/**
 * Read access to an asset graph, in a form that cannot be used unsafely.
 *
 * Two phases implement it and they differ only in whether reads need a lock:
 *  - FAssetCollection is the LOADING phase -- worker tasks write it, Canonicalize() empties and
 *    rebuilds its maps.
 *  - FLoadedAssetView is the LOADED phase -- built once by moving a finished collection in, never
 *    written again.
 *
 * Two rules make that difference safe to live with, and both are enforced here rather than
 * remembered by callers:
 *
 * 1. Every public operation takes whatever lock the implementation needs, does its work, and
 *    releases before returning. A caller cannot forget to lock, because it never had the option.
 *    The previous shape -- accessors returning const& with "caller must hold DataLock" in a
 *    comment -- is what produced this program's threading bugs: a reference handed out under a
 *    lock is worthless the moment the lock drops, and nothing failed when the lock was omitted.
 *
 * 2. Nothing public hands out a reference into a container that can change. Results come back by
 *    value, or are visited through a callback that runs while the lock is held.
 *
 * What this does NOT give you is a deeply immutable graph. The results are
 * TSharedPtr<FIoStoreAssetInfo>, so an asset's own fields stay writable through them. That is
 * deliberate -- the load pipeline fills in dependency names and inclusive sizes in place -- and
 * it is safe only because of where those writes happen: inside FAssetCollection, while it is
 * still private to the loader. Nothing mutates an asset once its graph has been published.
 * Making the pointees const here would enforce it, at the cost of touching every consumer that
 * holds a TSharedPtr<FIoStoreAssetInfo>; worth doing, not worth doing in the same change as
 * the locking itself.
 *
 * Which lock, or none, is the derived class's single decision: override GetReadLock(). It cannot
 * forget to lock a particular method, because it does not implement the methods.
 *
 * On cost. By-value is cheap for the per-item lookups below -- a TSharedPtr copy is one refcount
 * bump. It is NOT cheap for bulk work: copying the 4.5M-entry asset array would mean that many
 * atomic increments per call. Bulk access is therefore ForEachAsset(), which holds the lock
 * across the whole walk instead of per item. That is a deliberately broader lock: far cheaper
 * than copying, and on the view -- where every bulk consumer actually runs, since exports and
 * graph builds happen after loading -- it is no lock at all.
 */
class IAssetGraph
{
public:
	virtual ~IAssetGraph() = default;

	/** @return how many assets the graph holds. */
	int32 GetAssetCount() const;

	/** @return the asset for this package id, or null. */
	TSharedPtr<FIoStoreAssetInfo> FindAssetByPackageId(const FPackageId& PackageId) const;

	/** FindAssetByPackageId with the container-variant preference applied to the result. */
	TSharedPtr<FIoStoreAssetInfo> FindAssetByPackageId(
		const FPackageId& PackageId,
		EContainerVariantPreference Preference) const;

	/** @return the asset for this chunk id, or null. */
	TSharedPtr<FIoStoreAssetInfo> FindAssetByChunkId(const FIoChunkId& ChunkId) const;

	/**
	 * The container-variant tie-breaker: given an asset, the twin from the preferred container
	 * variant if there is one.
	 *
	 * A .uondemandtoc container has no directory index, so its chunks carry placeholder names
	 * while the .utoc twin -- same base name, other extension, same chunk id -- carries the real
	 * one.
	 *
	 * @return the twin from the preferred variant; otherwise InAsset unchanged, including when it
	 *         is invalid or already the preferred variant.
	 */
	TSharedPtr<FIoStoreAssetInfo> ResolvePreferredVariant(
		const TSharedPtr<FIoStoreAssetInfo>& InAsset,
		EContainerVariantPreference Preference) const;

	/** @return a copy of this package's referencers. Per-package, so the copy is small. */
	TArray<FAssetDependency> GetReferencersFor(const FPackageId& PackageId) const;

	/**
	 * @return the first asset with this package name, or null.
	 *
	 * A linear scan, because nothing indexes by name -- but it belongs here rather than in each
	 * caller: written as a loop outside the graph it would need a break, and a break cannot be
	 * expressed through ForEachAsset. Callers that wrote that loop themselves were also walking
	 * the asset array directly, which is the access this class exists to prevent.
	 */
	TSharedPtr<FIoStoreAssetInfo> FindAssetByPackageName(const FString& PackageName) const;

	/**
	 * Visit every asset, with the lock held for the whole walk.
	 *
	 * Use this rather than asking for the array: it avoids copying millions of shared pointers,
	 * and the visitor cannot outlive the lock the way a returned reference could. Keep the body
	 * short on a mutable graph -- on the view there is no lock, so length does not matter.
	 *
	 * Invalid entries are visited rather than skipped, so a visitor that dereferences must check.
	 */
	void ForEachAsset(TFunctionRef<void(const TSharedPtr<FIoStoreAssetInfo>&)> Visitor) const;

protected:
	/**
	 * The derived class's one threading decision.
	 *
	 * @return the critical section guarding reads, or nullptr when the data is immutable and
	 *         reads need no lock. The base takes and releases whatever is returned.
	 *
	 * Must be recursive. A visitor passed to ForEachAsset is free to call back into the graph,
	 * and the loader does exactly that, so an FRWLock here would self-deadlock where
	 * FCriticalSection does not.
	 */
	virtual FCriticalSection* GetReadLock() const = 0;

	/**
	 * Raw containers. Protected, and named Unlocked, because reaching them safely is the base
	 * class's job -- these are only called from the operations above, with the lock already held.
	 */
	virtual const TArray<TSharedPtr<FIoStoreAssetInfo>>& GetAllAssetsUnlocked() const = 0;
	virtual const TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>>& GetChunkIdToAssetUnlocked() const = 0;
	virtual const TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>>& GetPackageIdToAssetUnlocked() const = 0;
	virtual const TMap<FPackageId, TArray<FAssetDependency>>& GetPackageIdToReferencersUnlocked() const = 0;
	virtual const TMap<FString, TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>>>& GetContainerChunkMapsUnlocked() const = 0;

	/** Takes this graph's read lock, if it has one. */
	FAssetGraphReadLock AcquireReadLock() const { return FAssetGraphReadLock(GetReadLock()); }

	/** ResolvePreferredVariant's body, for the operations above that already hold the lock. */
	TSharedPtr<FIoStoreAssetInfo> ResolvePreferredVariantUnlocked(
		const TSharedPtr<FIoStoreAssetInfo>& InAsset,
		EContainerVariantPreference Preference) const;
};
