// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/CoreRedirects/RedirectionSummary.h"

#if WITH_EDITOR

#include "Misc/Optional.h"
#include "Misc/ScopeRWLock.h"

FRedirectionSummary::FRedirectionSummary(const FRedirectionSummary& Other)
{
	*this = Other;
}

FRedirectionSummary::FRedirectionSummary(FRedirectionSummary&& Other)
{
	*this = MoveTemp(Other);
}

FRedirectionSummary& FRedirectionSummary::operator=(const FRedirectionSummary& Other)
{
	if (&Other == this)
	{
		return *this;
	}

	// Declared before the locks, so that the replaced redirects are freed after the locks are released.
	TMap<FName, FRedirectContainer> NewRedirectsForPackage;
	FRedirectContainer NewGlobalRedirects;
	TSortedMap<FCoreRedirect, bool, FDefaultAllocator, FCompareRedirect> NewPrefixedRedirects;
	TMap<FName, FRedirectContainer> NewObjectRedirectsForPackage;

	// Both locks are held, so no thread sees this summary changed and Other not yet read. They are taken in
	// address order, which is the same order for every pair of summaries whichever is assigned to the other.
	TOptional<UE::TReadScopeLock<FTransactionallySafeRWLock>> OtherLock;
	TOptional<UE::TWriteScopeLock<FTransactionallySafeRWLock>> ThisLock;
	if (&Other < this)
	{
		OtherLock.Emplace(Other.Lock);
		ThisLock.Emplace(Lock);
	}
	else
	{
		ThisLock.Emplace(Lock);
		OtherLock.Emplace(Other.Lock);
	}

	NewRedirectsForPackage = Other.RedirectsForPackage;
	NewGlobalRedirects = Other.GlobalRedirects;
	NewPrefixedRedirects = Other.PrefixedRedirects;
	NewObjectRedirectsForPackage = Other.ObjectRedirectsForPackage;

	Swap(RedirectsForPackage, NewRedirectsForPackage);
	Swap(GlobalRedirects, NewGlobalRedirects);
	Swap(PrefixedRedirects, NewPrefixedRedirects);
	Swap(ObjectRedirectsForPackage, NewObjectRedirectsForPackage);
	return *this;
}

FRedirectionSummary& FRedirectionSummary::operator=(FRedirectionSummary&& Other)
{
	if (&Other == this)
	{
		return *this;
	}

	// Declared before the locks, so that the replaced redirects are freed after the locks are released.
	TMap<FName, FRedirectContainer> OldRedirectsForPackage;
	FRedirectContainer OldGlobalRedirects;
	TSortedMap<FCoreRedirect, bool, FDefaultAllocator, FCompareRedirect> OldPrefixedRedirects;
	TMap<FName, FRedirectContainer> OldObjectRedirectsForPackage;

	// Both locks are held, so no thread sees the redirects in neither summary. They are taken in address order,
	// which is the same order for every pair of summaries whichever is assigned to the other.
	TOptional<UE::TWriteScopeLock<FTransactionallySafeRWLock>> FirstLock;
	TOptional<UE::TWriteScopeLock<FTransactionallySafeRWLock>> SecondLock;
	if (&Other < this)
	{
		FirstLock.Emplace(Other.Lock);
		SecondLock.Emplace(Lock);
	}
	else
	{
		FirstLock.Emplace(Lock);
		SecondLock.Emplace(Other.Lock);
	}

	OldRedirectsForPackage = MoveTemp(RedirectsForPackage);
	OldGlobalRedirects = MoveTemp(GlobalRedirects);
	OldPrefixedRedirects = MoveTemp(PrefixedRedirects);
	OldObjectRedirectsForPackage = MoveTemp(ObjectRedirectsForPackage);

	RedirectsForPackage = MoveTemp(Other.RedirectsForPackage);
	GlobalRedirects = MoveTemp(Other.GlobalRedirects);
	PrefixedRedirects = MoveTemp(Other.PrefixedRedirects);
	ObjectRedirectsForPackage = MoveTemp(Other.ObjectRedirectsForPackage);

	Other.RedirectsForPackage.Empty();
	Other.GlobalRedirects.Empty();
	Other.PrefixedRedirects.Empty();
	Other.ObjectRedirectsForPackage.Empty();
	return *this;
}

void FRedirectionSummary::Add(const FCoreRedirect& CoreRedirect)
{
	// A redirect created for a missing load records which loads this process attempted, so a hash that
	// included it would depend on whether it is calculated before or after such a load.
	if (EnumHasAnyFlags(CoreRedirect.RedirectFlags, ECoreRedirectFlags::Option_MissingLoad))
	{
		return;
	}

	bool bGlobalAdded = false;
	{
		UE::TWriteScopeLock ScopeLock(Lock);

		if (CoreRedirect.IsPrefixMatch() && !CoreRedirect.OldName.PackageName.IsNone())
		{
			PrefixedRedirects.Add(FCoreRedirect(CoreRedirect));
		}
		else if (CoreRedirect.IsWildcardMatch() || CoreRedirect.OldName.PackageName.IsNone())
		{
			GlobalRedirects.Add(FCoreRedirect(CoreRedirect));
			bGlobalAdded = true;
		}
		else
		{
			for (FName PackageName : GetAffectedPackages(CoreRedirect))
			{
				RedirectsForPackage.FindOrAdd(PackageName).Add(FCoreRedirect(CoreRedirect));
			}
		}
	}

	// Broadcast outside Lock, which is not recursive, so that a listener can read the hashes.
	if (bGlobalAdded)
	{
		OnGlobalCoreRedirectAdded.Broadcast(CoreRedirect);
	}
}

void FRedirectionSummary::Remove(const FCoreRedirect& CoreRedirect)
{
	// Never added, see Add.
	if (EnumHasAnyFlags(CoreRedirect.RedirectFlags, ECoreRedirectFlags::Option_MissingLoad))
	{
		return;
	}

	UE::TWriteScopeLock ScopeLock(Lock);

	if (CoreRedirect.IsPrefixMatch() && !CoreRedirect.OldName.PackageName.IsNone())
	{
		PrefixedRedirects.Remove(CoreRedirect);
	}
	else if (CoreRedirect.IsWildcardMatch() || CoreRedirect.OldName.PackageName.IsNone())
	{
		GlobalRedirects.Remove(CoreRedirect);
	}
	else
	{
		for (FName PackageName : GetAffectedPackages(CoreRedirect))
		{
			FRedirectContainer* Container = RedirectsForPackage.Find(PackageName);
			if (Container)
			{
				Container->Remove(CoreRedirect);
				if (Container->IsEmpty())
				{
					RedirectsForPackage.Remove(PackageName);
				}
			}
		}
	}
}

void FRedirectionSummary::AddObjectRedirector(const FCoreRedirect& ObjectRedirect)
{
	UE::TWriteScopeLock ScopeLock(Lock);
	ObjectRedirectsForPackage.FindOrAdd(ObjectRedirect.OldName.PackageName).Add(FCoreRedirect(ObjectRedirect));
}

void FRedirectionSummary::RemoveObjectRedirector(const FCoreRedirect& ObjectRedirect)
{
	UE::TWriteScopeLock ScopeLock(Lock);

	FRedirectContainer* Container = ObjectRedirectsForPackage.Find(ObjectRedirect.OldName.PackageName);
	if (!Container)
	{
		return;
	}

	Container->Remove(ObjectRedirect);
	if (Container->IsEmpty())
	{
		ObjectRedirectsForPackage.Remove(ObjectRedirect.OldName.PackageName);
	}
}

void FRedirectionSummary::GetObjectRedirectHashAffectingPackage(const FName& PackageName, FBlake3& Hasher)
{
	{
		UE::TReadScopeLock ScopeLock(Lock);

		const FRedirectContainer* Container = ObjectRedirectsForPackage.Find(PackageName);
		if (!Container)
		{
			return;
		}

		bool bSuccess = Container->TryAppendHashInReadLock(Hasher);
		if (bSuccess)
		{
			return;
		}
	}

	{
		UE::TWriteScopeLock WriteLock(Lock);
		if (FRedirectContainer* Container = ObjectRedirectsForPackage.Find(PackageName))
		{
			Container->AppendHashInWriteLock(Hasher);
		}
	}
}

void FRedirectionSummary::GetHashAffectingPackages(const TConstArrayView<FName>& PackageNames, TArray<FBlake3Hash>& Hashes)
{
	check(Hashes.Num() == PackageNames.Num());

	if (PackageNames.IsEmpty())
	{
		return;
	}

	int32 Index = 0;
	const FName* PackageNamesData = PackageNames.GetData();
	int32 PackageNamesNum = PackageNames.Num();
	bool bNeedWriteLock = false;

	{
		UE::TReadScopeLock ScopeLock(Lock);
		while (!bNeedWriteLock && Index < PackageNamesNum)
		{
			FBlake3 Hasher;
			FRedirectContainer* Container = RedirectsForPackage.Find(PackageNamesData[Index]);
			if (!Container)
			{
				++Index;
			}
			else if (Container->TryAppendHashInReadLock(Hasher))
			{
				Hashes[Index] = Hasher.Finalize();
				++Index;
			}
			else
			{
				bNeedWriteLock = true;
			}
		}

		if (!bNeedWriteLock)
		{
			AppendPrefixedHashesInLock(PackageNames, Hashes);
			return;
		}
	}

	UE::TWriteScopeLock WriteLock(Lock);
	while (Index < PackageNamesNum)
	{
		FRedirectContainer* Container = RedirectsForPackage.Find(PackageNamesData[Index]);
		if (Container)
		{
			FBlake3 Hasher;
			Container->AppendHashInWriteLock(Hasher);
			Hashes[Index] = Hasher.Finalize();
		}
		++Index;
	}
	AppendPrefixedHashesInLock(PackageNames, Hashes);
}

void FRedirectionSummary::AppendPrefixedHashesInLock(TConstArrayView<FName> PackageNames, TArray<FBlake3Hash>& Hashes) const
{
	if (PrefixedRedirects.IsEmpty())
	{
		return;
	}

	for (int32 PackageIndex = 0; PackageIndex < PackageNames.Num(); ++PackageIndex)
	{
		const FName& PackageName = PackageNames[PackageIndex];

		bool bPrefixedRedirectFound = false;
		FBlake3 Hasher;
		// Parsed once per package rather than once per prefixed redirect; the parse depends only on PackageName.
		FCoreRedirectObjectName ObjectName(NAME_None, NAME_None, PackageName);
		for (const TPair<FCoreRedirect, bool>& Pair : PrefixedRedirects)
		{
			const FCoreRedirect& Redirect = Pair.Key;
			bool bMatch = Redirect.Matches(ObjectName);
			if (bMatch)
			{
				Redirect.AppendHash(Hasher);
				bPrefixedRedirectFound = true;
			}
		}

		if (bPrefixedRedirectFound)
		{
			Hasher.Update(&Hashes[PackageIndex], sizeof(FBlake3Hash));
			Hashes[PackageIndex] = Hasher.Finalize();
		}
	}
}

void FRedirectionSummary::AppendHashGlobal(FBlake3& Hasher)
{
	{
		UE::TReadScopeLock ScopeLock(Lock);
		if (GlobalRedirects.TryAppendHashInReadLock(Hasher))
		{
			return;
		}
	}
	UE::TWriteScopeLock WriteLock(Lock);
	GlobalRedirects.AppendHashInWriteLock(Hasher);
}

FCoreRedirects::FGlobalCoreRedirectAddedEvent& FRedirectionSummary::GetOnGlobalCoreRedirectAdded()
{
	return OnGlobalCoreRedirectAdded;
}

void FRedirectionSummary::DebugPrintGlobalCoreRedirects() const
{
	UE::TReadScopeLock ScopeLock(Lock);
	GlobalRedirects.DebugPrint();
}

void FRedirectionSummary::FRedirectContainer::Add(FCoreRedirect&& Redirect)
{
	Redirects.Add(MoveTemp(Redirect));
	bHashDirty = true;
}

void FRedirectionSummary::FRedirectContainer::Remove(const FCoreRedirect& Redirect)
{
	Redirects.Remove(Redirect);
	bHashDirty = true;
}

bool FRedirectionSummary::FRedirectContainer::IsEmpty() const
{
	return Redirects.IsEmpty();
}

void FRedirectionSummary::FRedirectContainer::Empty()
{
	Redirects.Empty();
	Hash = FBlake3Hash();
	bHashDirty = false;
}

bool FRedirectionSummary::FRedirectContainer::TryAppendHashInReadLock(FBlake3& Hasher) const
{
	if (bHashDirty)
	{
		return false;
	}
	AppendHashWithoutDirtyCheck(Hasher);
	return true;
}

void FRedirectionSummary::FRedirectContainer::AppendHashInWriteLock(FBlake3& Hasher)
{
	if (bHashDirty)
	{
		CalculateHash();
		bHashDirty = false;
	}
	AppendHashWithoutDirtyCheck(Hasher);
}

void FRedirectionSummary::FRedirectContainer::DebugPrint() const
{
	for (const TPair<FCoreRedirect, bool>& Pair : Redirects)
	{
		const FCoreRedirect& Redirect = Pair.Key;
		UE_LOGF(LogCoreRedirects, Display, "%ls->%ls (%d)", *Redirect.OldName.ToString(), *Redirect.NewName.ToString(), EnumToUnderlyingType(Redirect.RedirectFlags));
	}
}

void FRedirectionSummary::FRedirectContainer::CalculateHash()
{
	// For hashing we need determinism across multiple runs, so since our hash is dirty
	// we have to sort the redirects on keys now to ensure we have a deterministic hash.
	Redirects.KeyStableSort(TLess<>());

	FBlake3 Hasher;
	for (const TPair<FCoreRedirect,bool>& Pair: Redirects)
	{
		const FCoreRedirect& Redirect = Pair.Key;
		Redirect.AppendHash(Hasher);
	}
	Hash = Hasher.Finalize();
}

void FRedirectionSummary::FRedirectContainer::AppendHashWithoutDirtyCheck(FBlake3& Hasher) const
{
	Hasher.Update(&Hash.GetBytes(), sizeof(Hash.GetBytes()));
}

TArray<FName, TInlineAllocator<2>> FRedirectionSummary::GetAffectedPackages(const FCoreRedirect& Redirect)
{
	// Note on why we need the redirects that redirect both from and to the package:
	// When a redirector from X to Y changes to redirect from X to Z, package A that references X will now need to
	// write Z instead of Y into its saved imports.
	// When a redirector from X to Y changes to redirect from W to Y, or is deleted, package A that references X will
	// now need to write X instead of Y into its saved imports.
	TArray<FName, TInlineAllocator<2>> Result;
	if (!Redirect.OldName.PackageName.IsNone())
	{
		Result.Add(Redirect.OldName.PackageName);
	}
	if (!Redirect.NewName.PackageName.IsNone() && Redirect.NewName.PackageName != Redirect.OldName.PackageName)
	{
		Result.Add(Redirect.NewName.PackageName);
	}
	return Result;
}

bool FRedirectionSummary::FCompareRedirect::operator()(const FCoreRedirect& A, const FCoreRedirect& B)
{
	return A.Compare(B) < 0;
}

#endif
