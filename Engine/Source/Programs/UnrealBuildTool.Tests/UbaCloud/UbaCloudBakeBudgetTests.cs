// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

/// <summary>The UBA Cloud image bake under the monthly budget: refused when spent, recorded in the ledger. No network.</summary>
[TestClass]
public sealed class UbaCloudBakeBudgetTests
{
	/// <summary>A bake is refused once the ledger has reached MonthlyBudgetUsd.</summary>
	[TestMethod]
	public void BakeRefusedWhenBudgetSpent()
	{
		string dir = NewTempDir();
		try
		{
			UbaCloudConfig config = new() { MonthlyBudgetUsd = 1.0, PricePerCoreHourUsd = 0.5 };
			UbaCloudBudget budget = new(config, Path.Join(dir, "ledger.jsonl"));
			Assert.IsFalse(UbaCloudMode.IsBakeOverBudget(budget, NullLogger.Instance));

			// 2 cores for 1 hour at $0.50 per core-hour spends the whole $1 budget
			DateTime now = DateTime.UtcNow;
			UbaCloudHelper helper = new() { Id = "h", Cores = 2, LaunchedUtc = now.AddHours(-1), EndedUtc = now };
			budget.Record([helper], now, "Aws");
			Assert.IsTrue(UbaCloudMode.IsBakeOverBudget(budget, NullLogger.Instance));
		}
		finally
		{
			Directory.Delete(dir, true);
		}
	}

	/// <summary>A successful bake returns its image and adds one ledger line for its builder.</summary>
	[TestMethod]
	public async Task BakeRecordedWhenItSucceedsAsync()
	{
		string dir = NewTempDir();
		try
		{
			string ledger = Path.Join(dir, "ledger.jsonl");
			UbaCloudBudget budget = new(new UbaCloudConfig(), ledger);
			string image = await UbaCloudMode.RecordBakeAsync(budget, "Gcp", () => Task.FromResult("image-1"), NullLogger.Instance);
			Assert.AreEqual("image-1", image);
			string[] lines = await File.ReadAllLinesAsync(ledger);
			Assert.AreEqual(1, lines.Length);
			Assert.IsTrue(lines[0].Contains("\"provider\":\"Gcp\"", StringComparison.Ordinal));
			Assert.IsTrue(lines[0].Contains("\"helpers\":1", StringComparison.Ordinal));
		}
		finally
		{
			Directory.Delete(dir, true);
		}
	}

	/// <summary>A bake that fails still adds its builder's time to the ledger, and the failure reaches the caller.</summary>
	[TestMethod]
	public async Task BakeRecordedWhenItFailsAsync()
	{
		string dir = NewTempDir();
		try
		{
			string ledger = Path.Join(dir, "ledger.jsonl");
			UbaCloudBudget budget = new(new UbaCloudConfig(), ledger);
			await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => UbaCloudMode.RecordBakeAsync(budget, "Azure", () => throw new InvalidOperationException("bake failed"), NullLogger.Instance));
			Assert.AreEqual(1, (await File.ReadAllLinesAsync(ledger)).Length);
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
		string dir = Path.Join(Path.GetTempPath(), $"ubacloud-bake-test-{Guid.NewGuid():N}");
		Directory.CreateDirectory(dir);
		return dir;
	}
}
