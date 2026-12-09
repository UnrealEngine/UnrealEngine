// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "NasSHKScanner.h"
#include <atomic>

struct FNasScanEntry
{
	FNasSHKEntry Entry;
	FFileStatData StatData;
};

class FNasScanProgress
{
public:
	void AddEntry(FNasSHKEntry&& Entry, const FFileStatData& StatData);
	void TakePending(TArray<FNasScanEntry>& OutEntries, bool& OutDone, FString& OutError);
	void Complete(FString&& Error);
	void Cancel();
	bool IsCanceled() const;

private:
	std::atomic<bool> bCanceled = false;
	FCriticalSection Mutex;
	TArray<FNasScanEntry> Pending;
	bool bDone = false;
	FString Error;
};
