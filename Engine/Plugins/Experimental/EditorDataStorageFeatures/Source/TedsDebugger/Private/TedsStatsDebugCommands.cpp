// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/Ticker.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/StatColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HAL/IConsoleManager.h"

#define LOCTEXT_NAMESPACE "TedsStatsDebugCommands"

namespace UE::Editor::DataStorage::Debug::Private
{
	static const FName TestStatGroup("TestStats");
	// Never added, so statistics below it stay unattached and carry the missing group alert.
	static const FName MissingTestStatGroup("TestStatsMissing");
	static constexpr float TestStatUpdateInterval = 0.25f;
	// Number of updates between the blinking statistic being added and removed.
	static constexpr int32 BlinkingStatUpdates = 8;

	struct FTestStats
	{
		FTSTicker::FDelegateHandle Ticker;
		RowHandle Updates = InvalidRowHandle;
		RowHandle Load = InvalidRowHandle;
		RowHandle Blinking = InvalidRowHandle;
		RowHandle Unattached = InvalidRowHandle;
		int32 UpdateCount = 0;
	};
	static FTestStats TestStats;

	static void AddBlinkingTestStat(ICoreProvider& Storage)
	{
		TestStats.Blinking = Storage.AddStat(TestStatGroup, FName("Blinking"),
			LOCTEXT("Blinking", "Added and removed every few seconds, to show statistics coming and going."),
			FStatCountColumn{ .Count = TestStats.UpdateCount });
	}

	static bool UpdateTestStats(float DeltaTime)
	{
		if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			++TestStats.UpdateCount;
			if (FStatCountColumn* Updates = Storage->GetColumn<FStatCountColumn>(TestStats.Updates))
			{
				Updates->Count = TestStats.UpdateCount;
			}
			if (FStatPercentageColumn* Load = Storage->GetColumn<FStatPercentageColumn>(TestStats.Load))
			{
				Load->Percentage = FMath::FRandRange(0.0f, 100.0f);
			}
			if (TestStats.UpdateCount % BlinkingStatUpdates == 0)
			{
				if (TestStats.Blinking == InvalidRowHandle)
				{
					AddBlinkingTestStat(*Storage);
				}
				else
				{
					Storage->RemoveStat(TestStats.Blinking);
					TestStats.Blinking = InvalidRowHandle;
				}
			}
		}
		return true;
	}

	static void PublishTestStats(ICoreProvider& Storage)
	{
		const RowHandle Group = Storage.FindOrAddStatGroup(TestStatGroup,
			LOCTEXT("TestStatsGroup", "Test statistics published by TEDS.Debug.Stats.PublishTestStats."));

		Storage.AddStat(Group, FName("Rows"), FText::GetEmpty(), FStatCountColumn{ .Count = 123456 });
		Storage.AddStat(Group, FName("Tiny share"), LOCTEXT("TinyShare", "A share small enough to need the decimal."),
			FStatPercentageColumn{ .Percentage = 0.4f });
		Storage.AddStat(Group, FName("Cache"), LOCTEXT("Cache", "Two values on one statistic."),
			FStatCountColumn{ .Count = 2048 }, FStatPercentageColumn{ .Percentage = 87.5f });
		TestStats.Updates = Storage.AddStat(Group, FName("Updates"),
			LOCTEXT("Updates", "Counts up while the test statistics are published."), FStatCountColumn{ .Count = 0 });
		TestStats.Load = Storage.AddStat(Group, FName("Load"), LOCTEXT("Load", "Changes to a random value on every update."),
			FStatPercentageColumn{ .Percentage = 0.0f });

		const RowHandle Memory = Storage.AddStat(Group, FName("Memory"), LOCTEXT("Memory", "Breaks down over two levels."),
			FStatMemoryColumn{ .Bytes = 96ull << 20 });
		Storage.AddStat(Memory, FName("Tables"), FText::GetEmpty(), FStatMemoryColumn{ .Bytes = 32ull << 20 });
		const RowHandle Columns = Storage.AddStat(Memory, FName("Columns"), FText::GetEmpty(), FStatMemoryColumn{ .Bytes = 64ull << 20 });
		Storage.AddStat(Columns, FName("Fixed"), FText::GetEmpty(), FStatMemoryColumn{ .Bytes = 48ull << 20 });
		Storage.AddStat(Columns, FName("Dynamic"), FText::GetEmpty(), FStatMemoryColumn{ .Bytes = 16ull << 20 });

		Storage.AddStat(Group, FName("No value"), LOCTEXT("NoValue", "Carries no value column, so only its name shows."));

		TestStats.Unattached = Storage.AddStat(MissingTestStatGroup, FName("Unattached"),
			LOCTEXT("Unattached", "Added to a group that never exists, so it stays at the root with an alert."),
			FStatCountColumn{ .Count = 1 });

		TestStats.UpdateCount = 0;
		AddBlinkingTestStat(Storage);
		TestStats.Ticker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateStatic(&UpdateTestStats), TestStatUpdateInterval);
	}

	static void RemoveTestStats(ICoreProvider& Storage)
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TestStats.Ticker);
		Storage.RemoveStatGroup(TestStatGroup);
		Storage.RemoveStat(TestStats.Unattached);
		TestStats = FTestStats();
	}

	static TAutoConsoleVariable<bool> CVarPublishTestStats(
		TEXT("TEDS.Debug.Stats.PublishTestStats"),
		false,
		TEXT("Publishes a group of test statistics covering counts, percentages, memory, nesting, several values, no value, ")
		TEXT("statistics that come and go, changing values and a statistic whose group is missing."),
		FConsoleVariableDelegate::CreateLambda(
			[](IConsoleVariable* Variable)
			{
				if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
				{
					const bool bPublished = TestStats.Ticker.IsValid();
					if (Variable->GetBool() && !bPublished)
					{
						PublishTestStats(*Storage);
					}
					else if (!Variable->GetBool() && bPublished)
					{
						RemoveTestStats(*Storage);
					}
				}
			}));
} // namespace UE::Editor::DataStorage::Debug::Private

#undef LOCTEXT_NAMESPACE
