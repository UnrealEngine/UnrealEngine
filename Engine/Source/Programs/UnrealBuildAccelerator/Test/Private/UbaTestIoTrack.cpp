// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaTest.h"
#include "UbaLogger.h"
#include "UbaPlatform.h"
#include "UbaStringBuffer.h"
#include "UbaThread.h"
#include "UbaTimer.h"
#include "UbaVector.h"

UBA_DEFINE_TEST_GROUP(IoTrack, 15)

// The IoTrack table is process global. Tests run sequentially, so each test assumes the table is empty when it starts and releases everything it claims.
// Fixed start/now values far below GetTime() keep entries claimed with real timestamps out of the results.

namespace uba
{
	constexpr u32 IoTrackForeignClaimRetryCount = 1000;
	constexpr u32 IoTrackForeignClaimRetrySleepMs = 1;

	// Tests that use real timestamps can see claims from other threads in the process. Those are transient, so retry instead of failing on the first look
	static bool IoTrackWaitForClaim(StringBufferBase& outDesc, u64 windowStart, u64 windowEnd, const tchar* expectedDesc)
	{
		for (u32 i = 0; i != IoTrackForeignClaimRetryCount; ++i)
		{
			u64 oldest = IoTrackGetOldest(outDesc, windowEnd, 0);
			if (oldest >= windowStart && oldest <= windowEnd && outDesc.Equals(expectedDesc, false))
			{
				return true;
			}
			Sleep(IoTrackForeignClaimRetrySleepMs);
		}
		return false;
	}

	static bool IoTrackWaitForNoClaim(StringBufferBase& outDesc, u64 windowEnd)
	{
		for (u32 i = 0; i != IoTrackForeignClaimRetryCount; ++i)
		{
			if (!IoTrackGetOldest(outDesc, windowEnd, 0))
			{
				return true;
			}
			Sleep(IoTrackForeignClaimRetrySleepMs);
		}
		return false;
	}

	UBA_TEST(IoTrack, DescribeMinAge)
	{
		IoTrackEntry* entry = IoTrackClaim(TC("ReadFile"), TC("Foo.txt"), 1000);
		CHECK_TRUE(entry);

		StringBuffer<512> desc;
		bool success = IoTrackGetOldest(desc, 1600, 601) == 1000 && desc.count == 0;
		success = success && IoTrackGetOldest(desc, 1600, 600) == 1000 && desc.Equals(TC("ReadFile(Foo.txt)"), false);
		success = success && IoTrackGetOldest(desc, 1600, 0) == 1000 && desc.Equals(TC("ReadFile(Foo.txt)"), false);
		success = success && IoTrackGetOldest(desc, 1600, ~0ull) == 1000 && desc.count == 0;

		IoTrackRelease(entry);
		CHECK_TRUE(success);
		return true;
	}

	UBA_TEST(IoTrack, IgnoresStartAfterNow)
	{
		IoTrackEntry* newer = IoTrackClaim(TC("WriteFile"), TC("Newer.txt"), 2001);
		CHECK_TRUE(newer);

		StringBuffer<512> desc;
		bool success = IoTrackGetOldest(desc, 2000, 0) == 0 && desc.count == 0;
		success = success && IoTrackGetOldest(desc, 2001, 0) == 2001 && desc.Equals(TC("WriteFile(Newer.txt)"), false);

		IoTrackEntry* older = IoTrackClaim(TC("ReadFile"), TC("Older.txt"), 1500);
		success = success && older;
		success = success && IoTrackGetOldest(desc, 2000, 0) == 1500 && desc.Equals(TC("ReadFile(Older.txt)"), false);

		if (older)
		{
			IoTrackRelease(older);
		}
		IoTrackRelease(newer);
		CHECK_TRUE(success);
		return true;
	}

	UBA_TEST(IoTrack, OldestWins)
	{
		StringBuffer<512> desc;
		CHECK_TRUE(IoTrackGetOldest(desc, 10000, 0) == 0 && desc.count == 0);

		IoTrackEntry* entry1 = IoTrackClaim(TC("Op1"), TC("Name1"), 3000);
		IoTrackEntry* entry2 = IoTrackClaim(TC("Op2"), TC("Name2"), 1000);
		IoTrackEntry* entry3 = IoTrackClaim(TC("Op3"), TC("Name3"), 2000);

		bool success = entry1 && entry2 && entry3 && entry1 != entry2 && entry2 != entry3 && entry1 != entry3;
		success = success && IoTrackGetOldest(desc, 10000, 0) == 1000 && desc.Equals(TC("Op2(Name2)"), false);

		if (entry2)
		{
			IoTrackRelease(entry2);
		}
		success = success && IoTrackGetOldest(desc, 10000, 0) == 2000 && desc.Equals(TC("Op3(Name3)"), false);

		if (entry3)
		{
			IoTrackRelease(entry3);
		}
		success = success && IoTrackGetOldest(desc, 10000, 0) == 3000 && desc.Equals(TC("Op1(Name1)"), false);

		if (entry1)
		{
			IoTrackRelease(entry1);
		}
		success = success && IoTrackGetOldest(desc, 10000, 0) == 0 && desc.count == 0;

		CHECK_TRUE(success);
		return true;
	}

	UBA_TEST(IoTrack, Description)
	{
		StringBuffer<> longName;
		for (u32 i = 0; i != 500; ++i)
		{
			longName.Append(tchar('a' + i % 26));
		}

		StringBuffer<512> expected;
		expected.Append(TC("CreateFile(")).Append(longName.data, IoTrackMaxDescribedNameLen).Append(')');

		StringBuffer<512> desc;
		IoTrackEntry* entry = IoTrackClaim(TC("CreateFile"), longName.data, 1000);
		CHECK_TRUE(entry);
		bool success = IoTrackGetOldest(desc, 2000, 0) == 1000 && desc.Equals(expected.data, false);
		IoTrackRelease(entry);
		CHECK_TRUE(success);

		entry = IoTrackClaim(TC("CloseFile"), nullptr, 1000);
		CHECK_TRUE(entry);
		success = IoTrackGetOldest(desc, 2000, 0) == 1000 && desc.Equals(TC("CloseFile"), false);
		IoTrackRelease(entry);
		CHECK_TRUE(success);

		entry = IoTrackClaim(nullptr, TC("Foo.txt"), 1000);
		CHECK_TRUE(entry);
		success = IoTrackGetOldest(desc, 2000, 0) == 1000 && desc.Equals(TC("<unknown>(Foo.txt)"), false);
		IoTrackRelease(entry);
		CHECK_TRUE(success);
		return true;
	}

	UBA_TEST(IoTrack, TableFull)
	{
		constexpr u32 ExpectedEntryCount = IoTrackEntryCount;
		constexpr u32 MaxClaims = 10000;

		Vector<IoTrackEntry*> entries;
		entries.reserve(ExpectedEntryCount);
		for (u32 i = 0; i != MaxClaims; ++i)
		{
			IoTrackEntry* entry = IoTrackClaim(TC("ReadFile"), TC("Full.txt"), 1000 + i);
			if (!entry)
			{
				break;
			}
			entries.push_back(entry);
		}

		bool success = entries.size() == ExpectedEntryCount;
		for (u64 i = 0; i < entries.size() && success; ++i)
		{
			for (u64 j = i + 1; j < entries.size() && success; ++j)
			{
				success = entries[i] != entries[j];
			}
		}

		StringBuffer<512> desc;
		success = success && IoTrackGetOldest(desc, 100000, 0) == 1000;

		for (IoTrackEntry* entry : entries)
		{
			IoTrackRelease(entry);
		}
		CHECK_TRUEF(success, TC("Expected %u distinct claims before the table is full, got %llu"), ExpectedEntryCount, u64(entries.size()));

		IoTrackEntry* entry = IoTrackClaim(TC("ReadFile"), TC("AfterFull.txt"), 1000);
		CHECK_TRUE(entry);
		IoTrackRelease(entry);
		CHECK_TRUE(IoTrackGetOldest(desc, 100000, 0) == 0);
		return true;
	}

	UBA_TEST(IoTrack, ClaimFromTwoThreads)
	{
		IoTrackEntry* entry1 = nullptr;
		IoTrackEntry* entry2 = nullptr;
		{
			Thread thread1([&entry1]() { entry1 = IoTrackClaim(TC("Thread1"), TC("A.txt"), 1000); return 0u; });
			Thread thread2([&entry2]() { entry2 = IoTrackClaim(TC("Thread2"), TC("B.txt"), 2000); return 0u; });
			thread1.Wait();
			thread2.Wait();
		}

		StringBuffer<512> desc;
		bool success = entry1 && entry2 && entry1 != entry2;
		success = success && IoTrackGetOldest(desc, 10000, 0) == 1000 && desc.Equals(TC("Thread1(A.txt)"), false);

		if (entry1)
		{
			IoTrackRelease(entry1);
		}
		success = success && IoTrackGetOldest(desc, 10000, 0) == 2000 && desc.Equals(TC("Thread2(B.txt)"), false);

		if (entry2)
		{
			IoTrackRelease(entry2);
		}
		success = success && IoTrackGetOldest(desc, 10000, 0) == 0;

		CHECK_TRUE(success);
		return true;
	}

	UBA_TEST(IoTrack, Scopes)
	{
		StringBuffer<512> desc;
		{
			IoTrackScope scope(TC("CreateFileMapping"), TC("Disabled"), false);
			CHECK_TRUE(!scope.entry);
			CHECK_TRUE(IoTrackWaitForNoClaim(desc, GetTime()));
		}

		u64 before = GetTime();
		u64 after;
		{
			IoTrackScope scope(TC("CreateFileMapping"), TC("Enabled"));
			CHECK_TRUE(scope.entry);
			after = GetTime();
			CHECK_TRUE(IoTrackWaitForClaim(desc, before, after, TC("CreateFileMapping(Enabled)")));
		}
		CHECK_TRUE(IoTrackWaitForNoClaim(desc, after));

		ExtendedTimer timer;
		{
			ExtendedTimerScope scope(timer);
			CHECK_TRUE(!scope.ioTrack);
			CHECK_TRUE(IoTrackWaitForNoClaim(desc, GetTime()));
		}

		u64 scopeStart;
		{
			ExtendedTimerScope scope(timer, TC("GetFileInfo"), TC("Foo.txt"));
			CHECK_TRUE(scope.ioTrack);
			scopeStart = scope.start;
			CHECK_TRUE(IoTrackWaitForClaim(desc, scopeStart, scopeStart, TC("GetFileInfo(Foo.txt)"))); // now equal to the claim's own start leaves out claims started later
		}
		CHECK_TRUE(IoTrackWaitForNoClaim(desc, scopeStart));
		CHECK_TRUE(timer.count == 2);
		return true;
	}

	// The name buffer is overwritten right after each release, so a description copied after the release would contain the overwrite marker
	UBA_TEST(IoTrack, ReleaseWaitsForDescribe)
	{
		constexpr u32 NameLen = u32(IoTrackMaxDescribedNameLen);
		constexpr u64 TargetDescribedCount = 20000;
		constexpr u64 EarlyExitDescribedCount = 1000; // Enough to stop before TargetDescribedCount once EarlyExitDurationMs has passed; MaxDurationMs ends the run regardless
		constexpr u64 EarlyExitDurationMs = 500;
		constexpr u64 MaxDurationMs = 5000;
		constexpr u64 WatcherStartTimeoutMs = 10000;

		StringBuffer<512> expected;
		expected.Append(TC("Stress("));
		for (u32 i = 0; i != NameLen; ++i)
		{
			expected.Append(TC('a'));
		}
		expected.Append(')');

		tchar name[NameLen + 1];
		name[NameLen] = 0;

		Atomic<bool> started = false;
		Atomic<bool> done = false;
		Atomic<u64> describedCount = 0;
		u64 mismatchCount = 0;
		StringBuffer<512> mismatch;
		Thread watcher([&started, &done, &describedCount, &mismatchCount, &mismatch, &expected]()
			{
				StringBuffer<512> desc;
				started.store(true);
				while (!done.load())
				{
					if (IoTrackGetOldest(desc, 10000, 0) != 1000 || !desc.count)
					{
						continue;
					}
					++describedCount;
					if (!desc.Equals(expected.data, false))
					{
						if (!mismatchCount++)
						{
							mismatch.Append(desc);
						}
					}
				}
				return 0u;
			});

		u64 waitStartTime = GetTime();
		while (!started.load())
		{
			u64 now = GetTime();
			if (now > waitStartTime && TimeToMs(now - waitStartTime) >= WatcherStartTimeoutMs)
			{
				break;
			}
			YieldInSpinWait();
		}
		if (!started.load())
		{
			done.store(true);
			watcher.Wait();
			CHECK_TRUEF(false, TC("Watcher thread did not start within %llu ms"), WatcherStartTimeoutMs);
		}

		// Elapsed time only advances forward: on Linux GetTime() reads CLOCK_REALTIME, which can step backwards
		u64 previousTime = GetTime();
		u64 elapsedTime = 0;
		u64 iterationCount = 0;
		bool claimFailed = false;
		for (;; ++iterationCount)
		{
			u64 now = GetTime();
			if (now > previousTime)
			{
				elapsedTime += now - previousTime;
			}
			previousTime = now;
			u64 described = describedCount.load();
			u64 elapsedMs = TimeToMs(elapsedTime);
			if (described >= TargetDescribedCount || elapsedMs >= MaxDurationMs || (elapsedMs >= EarlyExitDurationMs && described >= EarlyExitDescribedCount))
			{
				break;
			}
			for (u32 i = 0; i != NameLen; ++i)
			{
				name[i] = TC('a');
			}
			IoTrackEntry* entry = IoTrackClaim(TC("Stress"), name, 1000);
			if (!entry)
			{
				claimFailed = true;
				break;
			}
			for (u64 i = 0, e = iterationCount % 64; i != e; ++i) // Varying hold time so releases land at different points of the watcher's copy
			{
				YieldInSpinWait();
			}
			IoTrackRelease(entry);
			for (u32 i = 0; i != NameLen; ++i)
			{
				name[i] = TC('z');
			}
		}

		done.store(true);
		watcher.Wait();

		CHECK_TRUE(!claimFailed);
		CHECK_TRUEF(!mismatchCount, TC("%llu of %llu descriptions did not match the claimed name, first: %s"), mismatchCount, describedCount.load(), mismatch.data);
		CHECK_TRUEF(describedCount.load(), TC("Watcher never described the entry in %llu iterations"), iterationCount);
		return true;
	}
}
