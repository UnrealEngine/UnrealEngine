// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/SortedMap.h"
#include "HAL/CriticalSection.h"
#include "Hash/Blake3.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "UObject/CoreRedirects.h"
#include "UObject/NameTypes.h"

/**
 * Container for FCoreRedirects that can affect a package. Used by class FCoreRedirects to implement
 * GetHashAffectingPackages.
 */
class FRedirectionSummary
{
public:
	FRedirectionSummary() = default;
	/**
	 * Copying or moving transfers the redirects and their calculated hashes; a moved-from summary is empty. Both
	 * summaries can be in use by other threads: an assignment holds the locks of both, so the redirects are
	 * never seen in neither or half transferred. Listeners of OnGlobalCoreRedirectAdded stay with the summary
	 * they were added to and are not notified of the redirects an assignment brings.
	 *
	 * The summary of a FCoreRedirectsContext mirrors the redirect maps of that context, which these operations
	 * do not transfer. A caller that fills the summary of one context from another holds the locks of both
	 * contexts, taken in a fixed order.
	 */
	FRedirectionSummary(const FRedirectionSummary& Other);
	FRedirectionSummary(FRedirectionSummary&& Other);
	FRedirectionSummary& operator=(const FRedirectionSummary& Other);
	FRedirectionSummary& operator=(FRedirectionSummary&& Other);

	void Add(const FCoreRedirect& CoreRedirect);
	void Remove(const FCoreRedirect& CoreRedirect);

	void AddObjectRedirector(const FCoreRedirect& ObjectRedirect);
	void RemoveObjectRedirector(const FCoreRedirect& ObjectRedirect);

	void GetObjectRedirectHashAffectingPackage(const FName& PackageName, FBlake3& Hasher);
	void GetHashAffectingPackages(const TConstArrayView<FName>& PackageNames, TArray<FBlake3Hash>& HashArray);
	void AppendHashGlobal(FBlake3& Hasher);

	FCoreRedirects::FGlobalCoreRedirectAddedEvent& GetOnGlobalCoreRedirectAdded();

	void DebugPrintGlobalCoreRedirects() const;

private:
	struct FCompareRedirect
	{
		bool operator()(const FCoreRedirect& A, const FCoreRedirect& B);
	};
	struct FRedirectContainer
	{
	public:
		void Add(FCoreRedirect&& Redirect);
		void Remove(const FCoreRedirect& Redirect);
		bool IsEmpty() const;
		void Empty();
		bool TryAppendHashInReadLock(FBlake3& Hasher) const;
		void AppendHashInWriteLock(FBlake3& Hasher);
		void DebugPrint() const;
	private:
		void CalculateHash();
		void AppendHashWithoutDirtyCheck(FBlake3& Hasher) const;
	private:
		TMap<FCoreRedirect, bool> Redirects;
		FBlake3Hash Hash;
		bool bHashDirty = false;
	};

private:
	static TArray<FName, TInlineAllocator<2>> GetAffectedPackages(const FCoreRedirect& Redirect);

	/** Folds the prefixed redirects matching each package into its hash. The caller must hold Lock, shared or exclusive. */
	void AppendPrefixedHashesInLock(TConstArrayView<FName> PackageNames, TArray<FBlake3Hash>& Hashes) const;

private:
	/** Core Redirects specific to a package.*/
	TMap<FName, FRedirectContainer> RedirectsForPackage;

	/** Global core redirects. Those can affect any package.*/
	FRedirectContainer GlobalRedirects;

	/** Prefixed core redirects that can affect multiple packages.*/
	TSortedMap<FCoreRedirect, bool, FDefaultAllocator, FCompareRedirect> PrefixedRedirects;
	
	/** Object redirectors. The key is the source package name. Redirectors in this map are not in RedirectsForPackage. */
	TMap<FName, FRedirectContainer> ObjectRedirectsForPackage;

	/**
	 * Guards the four containers. Redirects can be added and hashes requested from several threads, and a
	 * container's hash is calculated on the first request that finds it dirty. OnGlobalCoreRedirectAdded is
	 * broadcast outside this lock.
	 */
	mutable FTransactionallySafeRWLock Lock;

	FCoreRedirects::FGlobalCoreRedirectAddedEvent OnGlobalCoreRedirectAdded;
};

#endif
