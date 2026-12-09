// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

/// <summary>The UBA Cloud ledger's reserve and settle lines. No network.</summary>
[TestClass]
public sealed class UbaCloudLedgerReserveTests
{
	/// <summary>A launch counts its upper bound at once, so a session that never closes is still counted.</summary>
	[TestMethod]
	public void ReserveCountsBeforeTheSessionCloses()
	{
		string dir = NewTempDir();
		try
		{
			// $0.50 per core-hour: two 2-core helpers for up to 1 hour reserve $2
			UbaCloudBudget budget = new(new UbaCloudConfig { PricePerCoreHourUsd = 0.5 }, Path.Join(dir, "ledger.jsonl"));
			DateTime now = new(2026, 11, 5, 12, 0, 0, DateTimeKind.Utc);
			UbaCloudHelper[] helpers = [new() { Id = "a", Cores = 2, LaunchedUtc = now }, new() { Id = "b", Cores = 2, LaunchedUtc = now }];
			double reserved = budget.Reserve(helpers, TimeSpan.FromHours(1), now, "Aws");
			Assert.AreEqual(2.0, reserved, 1e-6);
			Assert.AreEqual(2.0, budget.MonthToDateUsd(now), 1e-6);
		}
		finally
		{
			Directory.Delete(dir, true);
		}
	}

	/// <summary>The close settles the reserve, so the month's total is the session's actual estimate.</summary>
	[TestMethod]
	public void SettleLeavesTheActualEstimate()
	{
		string dir = NewTempDir();
		try
		{
			UbaCloudBudget budget = new(new UbaCloudConfig { PricePerCoreHourUsd = 0.5, MonthlyBudgetUsd = 2.5 }, Path.Join(dir, "ledger.jsonl"));
			DateTime start = new(2026, 11, 5, 12, 0, 0, DateTimeKind.Utc);
			UbaCloudHelper helper = new() { Id = "a", Cores = 2, LaunchedUtc = start };
			budget.Reserve([helper], TimeSpan.FromHours(2), start, "Gcp");
			Assert.IsNull(budget.BudgetRefusal(start, 0.75)); // the running estimate is inside the reserve: not counted twice

			// the helper ran for 30 minutes: 1 core-hour, $0.50
			DateTime end = start.AddMinutes(30);
			helper.EndedUtc = end;
			budget.Record([helper], end, "Gcp");
			Assert.AreEqual(0.5, budget.MonthToDateUsd(end), 1e-6);
		}
		finally
		{
			Directory.Delete(dir, true);
		}
	}

	/// <summary>A reserve made in one month is released in that month, so the next month counts only the estimate.</summary>
	[TestMethod]
	public void SettleAcrossAMonthReleasesTheReserveInItsMonth()
	{
		string dir = NewTempDir();
		try
		{
			UbaCloudBudget budget = new(new UbaCloudConfig { PricePerCoreHourUsd = 0.5 }, Path.Join(dir, "ledger.jsonl"));
			DateTime start = new(2026, 11, 30, 23, 30, 0, DateTimeKind.Utc);
			UbaCloudHelper helper = new() { Id = "a", Cores = 2, LaunchedUtc = start };
			budget.Reserve([helper], TimeSpan.FromHours(2), start, "Azure");

			// 1 hour at 2 cores: $1.00, closed in the next month
			DateTime end = start.AddHours(1);
			helper.EndedUtc = end;
			budget.Record([helper], end, "Azure");
			Assert.AreEqual(0.0, budget.MonthToDateUsd(start), 1e-6);
			Assert.AreEqual(1.0, budget.MonthToDateUsd(end), 1e-6);
		}
		finally
		{
			Directory.Delete(dir, true);
		}
	}

	/// <summary>A helper missing from the close's list (launched while the session closed) keeps its reserve.</summary>
	[TestMethod]
	public void HelpersNotSettledKeepTheirReserve()
	{
		string dir = NewTempDir();
		try
		{
			UbaCloudBudget budget = new(new UbaCloudConfig { PricePerCoreHourUsd = 0.5 }, Path.Join(dir, "ledger.jsonl"));
			DateTime start = new(2026, 11, 5, 12, 0, 0, DateTimeKind.Utc);
			UbaCloudHelper settled = new() { Id = "a", Cores = 2, LaunchedUtc = start };
			UbaCloudHelper late = new() { Id = "b", Cores = 2, LaunchedUtc = start };
			budget.Reserve([settled, late], TimeSpan.FromHours(1), start, "Aws");

			// "a" ran 30 minutes ($0.50); "b" is not in the close's list, so its $1.00 reserve stays
			DateTime end = start.AddMinutes(30);
			settled.EndedUtc = end;
			budget.Record([settled], end, "Aws");
			Assert.AreEqual(1.5, budget.MonthToDateUsd(end), 1e-6);
		}
		finally
		{
			Directory.Delete(dir, true);
		}
	}

	/// <summary>Creates an empty folder for one test's ledger.</summary>
	/// <returns>The folder's path</returns>
	static string NewTempDir()
	{
		string dir = Path.Join(Path.GetTempPath(), $"ubacloud-ledger-test-{Guid.NewGuid():N}");
		Directory.CreateDirectory(dir);
		return dir;
	}
}
