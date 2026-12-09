// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFNativeTestIndex.h"

#include "Misc/ScopeLock.h"

namespace UE::MTF
{
	FNativeTestIndex& FNativeTestIndex::Get()
	{
		// MTF_ registrations run during other modules' static initialization, in no defined order, so the index cannot be a plain global.
		static FNativeTestIndex Instance;
		return Instance;
	}

	void FNativeTestIndex::Add(FAutomationTestBase& Test, FName OwningModule)
	{
		UE::TScopeLock Lock(EntriesLock);

		const bool bAlreadyIndexed = Entries.ContainsByPredicate([&Test](const FNativeTestEntry& Entry)
		{
			return Entry.Test == &Test;
		});

		if (!bAlreadyIndexed)
		{
			Entries.Add({ &Test, OwningModule });
		}
	}

	void FNativeTestIndex::Remove(const FAutomationTestBase& Test)
	{
		int32 RemovedCount = 0;

		{
			UE::TScopeLock Lock(EntriesLock);

			RemovedCount = Entries.RemoveAll([&Test](const FNativeTestEntry& Entry)
			{
				return Entry.Test == &Test;
			});
		}

		if (RemovedCount > 0)
		{
			TestRemovedEvent.Broadcast();
		}
	}

	bool FNativeTestIndex::Contains(const FAutomationTestBase& Test) const
	{
		UE::TScopeLock Lock(EntriesLock);

		return Entries.ContainsByPredicate([&Test](const FNativeTestEntry& Entry)
		{
			return Entry.Test == &Test;
		});
	}

	TArray<FNativeTestEntry> FNativeTestIndex::GetEntriesForModules(const TSet<FName>& Modules) const
	{
		UE::TScopeLock Lock(EntriesLock);

		TArray<FNativeTestEntry> Matching;
		for (const FNativeTestEntry& Entry : Entries)
		{
			if (Modules.Contains(Entry.OwningModule))
			{
				Matching.Add(Entry);
			}
		}

		return Matching;
	}

	FSimpleMulticastDelegate& FNativeTestIndex::OnTestRemoved()
	{
		return TestRemovedEvent;
	}

	FNativeTestRegistration::FNativeTestRegistration(FAutomationTestBase& InTest, const TCHAR* InOwningModule)
		: Test(InTest)
	{
		FNativeTestIndex::Get().Add(Test, FName(InOwningModule));
	}

	FNativeTestRegistration::~FNativeTestRegistration()
	{
		FNativeTestIndex::Get().Remove(Test);
	}
}
