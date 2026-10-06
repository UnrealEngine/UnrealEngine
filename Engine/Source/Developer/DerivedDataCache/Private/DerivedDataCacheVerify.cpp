// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataCacheVerify.h"

#include "Algo/Find.h"
#include "Async/UniqueLock.h"
#include "DerivedDataPrivate.h"
#include "HAL/FileManager.h"
#include "Logging/StructuredLog.h"
#include "Misc/PathViews.h"
#include "Misc/StringBuilder.h"

namespace UE::DerivedData
{

void FCacheVerifier::Configure(const FCacheKeyFilter& Filter, const ECacheVerifyPolicy InPolicy, const FStringView InDumpDirectory)
{
	TUniqueLock Lock(ConfigMutex);
	{
		TUniqueLock TestedLock(TestedMutex);
		TestedKeys.Reset();
	}

	KeyFilter = Filter;
	if (!Filter)
	{
		bHasKeyFilter.store(false, std::memory_order_relaxed);
		Policy.store(ECacheVerifyPolicy::None, std::memory_order_relaxed);
		DumpDirectory.Reset();
		return;
	}

	if (!InDumpDirectory.IsEmpty())
	{
		TStringBuilder<256> DumpDirectoryWithSeparator;
		FPathViews::Append(DumpDirectoryWithSeparator, InDumpDirectory, TEXTVIEW(""));
		DumpDirectory = DumpDirectoryWithSeparator;
	}

	Policy.store(InPolicy, std::memory_order_relaxed);
	bHasKeyFilter.store(true, std::memory_order_relaxed);

	UE_CLOGFMT(EnumHasAnyFlags(InPolicy, ECacheVerifyPolicy::OverwriteIfDiffers), LogDerivedDataCache, Display,
		"Verify: Any record or value that differs will be overwritten.");

	if (!DumpDirectory.IsEmpty() && !GetMultiprocessId())
	{
		IFileManager::Get().DeleteDirectory(*DumpDirectory, /*bRequireExists*/ false, /*bTree*/ true);
	}
}

void FCacheVerifier::GatherStats(FDerivedDataCacheVerificationStats& OutStats) const
{
	TUniqueLock StatsLock(StatsMutex);
	for (const TPair<FCacheBucket, FDerivedDataCacheVerificationStat>& Stat : Stats)
	{
		TStringBuilder<64> BucketName;
		Stat.Key.ToDisplayName(BucketName);
		FDerivedDataCacheVerificationStat* StatToRecord = Algo::FindBy(OutStats.Entries, BucketName.ToView(), &FDerivedDataCacheVerificationStat::BucketName);
		if (StatToRecord != nullptr)
		{
			*StatToRecord += Stat.Value;
		}
		else
		{
			FDerivedDataCacheVerificationStat& NewEntry = OutStats.Entries.Emplace_GetRef(Stat.Value);
			NewEntry.BucketName = BucketName;
		}
	}
}

} // UE::DerivedData
