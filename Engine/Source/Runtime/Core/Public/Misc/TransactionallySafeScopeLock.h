// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/ScopeLock.h"
#include "Misc/TransactionallySafeCriticalSection.h"

// A transactionally safe scope lock - that uses a transactionally safe critical section to back it.
class FTransactionallySafeScopeLock : public UE::TScopeLock<FTransactionallySafeCriticalSection>
{
public:
	UE_NODISCARD_CTOR FTransactionallySafeScopeLock(FTransactionallySafeCriticalSection* InSynchObject)
		: UE::TScopeLock<FTransactionallySafeCriticalSection>(*InSynchObject) {}
};
