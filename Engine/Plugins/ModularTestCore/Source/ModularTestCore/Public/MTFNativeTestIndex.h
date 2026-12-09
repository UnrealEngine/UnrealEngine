// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Delegates/Delegate.h"
#include "Misc/TransactionallySafeCriticalSection.h"
#include "UObject/NameTypes.h"

class FAutomationTestBase;

namespace UE::MTF
{
	/** An engine automation test declared with an MTF_ registration macro, and the module that declared it. */
	struct FNativeTestEntry
	{
		FAutomationTestBase* Test = nullptr;
		FName OwningModule;
	};

	/** Which engine automation tests opted into MTF, and the module that owns each; the tests themselves stay in the engine's list. */
	class FNativeTestIndex
	{
	public:
		MODULARTESTCORE_API static FNativeTestIndex& Get();

		MODULARTESTCORE_API void Add(FAutomationTestBase& Test, FName OwningModule);

		MODULARTESTCORE_API void Remove(const FAutomationTestBase& Test);

		MODULARTESTCORE_API bool Contains(const FAutomationTestBase& Test) const;

		MODULARTESTCORE_API TArray<FNativeTestEntry> GetEntriesForModules(const TSet<FName>& Modules) const;

		/** Broadcast after a test leaves the index, outside the index's lock. */
		MODULARTESTCORE_API FSimpleMulticastDelegate& OnTestRemoved();

	private:
		mutable FTransactionallySafeCriticalSection EntriesLock;
		TArray<FNativeTestEntry> Entries;
		FSimpleMulticastDelegate TestRemovedEvent;
	};

	/** Keeps one test in the index for its own lifetime; each MTF_ macro declares one beside the test instance. */
	class FNativeTestRegistration
	{
	public:
		MODULARTESTCORE_API FNativeTestRegistration(FAutomationTestBase& InTest, const TCHAR* InOwningModule);

		MODULARTESTCORE_API ~FNativeTestRegistration();

		FNativeTestRegistration(const FNativeTestRegistration&) = delete;
		FNativeTestRegistration& operator=(const FNativeTestRegistration&) = delete;

	private:
		FAutomationTestBase& Test;
	};
}
