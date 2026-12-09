// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NasSHKScanProgress.h"

#include "Misc/ScopeLock.h"

void FNasScanProgress::AddEntry(FNasSHKEntry&& Entry, const FFileStatData& StatData)
{
	FScopeLock Lock(&Mutex);
	FNasScanEntry& PendingEntry = Pending.AddDefaulted_GetRef();
	PendingEntry.Entry = MoveTemp(Entry);
	PendingEntry.StatData = StatData;
}

void FNasScanProgress::TakePending(TArray<FNasScanEntry>& OutEntries, bool& OutDone, FString& OutError)
{
	FScopeLock Lock(&Mutex);
	OutEntries = MoveTemp(Pending);
	OutDone = bDone;
	OutError = Error;
}

void FNasScanProgress::Complete(FString&& InError)
{
	FScopeLock Lock(&Mutex);
	Error = MoveTemp(InError);
	bDone = true;
}

void FNasScanProgress::Cancel()
{
	bCanceled.store(true, std::memory_order_relaxed);
}

bool FNasScanProgress::IsCanceled() const
{
	return bCanceled.load(std::memory_order_relaxed);
}
