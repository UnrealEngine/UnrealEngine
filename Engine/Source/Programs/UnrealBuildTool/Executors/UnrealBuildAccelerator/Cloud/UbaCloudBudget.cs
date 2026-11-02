// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;

namespace UnrealBuildTool
{
	/// <summary>
	/// Cost controls of a UBA Cloud session (UBA-6): caps on helpers and cores, the session's estimated spend from
	/// instance-seconds, and a month-to-date ledger (one JSON line per session in
	/// %LOCALAPPDATA%/UnrealBuildAccelerator/Cloud/&lt;install&gt;/ledger.jsonl) checked against MonthlyBudgetUsd before a
	/// session asks for helpers. The cloud's own budget alert (created by setup) is the second line of defence.
	/// </summary>
	sealed class UbaCloudBudget
	{
		readonly UbaCloudConfig _config;
		readonly string? _ledgerPath;

		public UbaCloudBudget(UbaCloudConfig config, string? ledgerPath = null)
		{
			_config = config;
			_ledgerPath = ledgerPath ?? DefaultLedgerPath(config.InstallId);
		}

		/// <summary>The default ledger file of an install.</summary>
		public static string? DefaultLedgerPath(string installId)
		{
			string root = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
			return String.IsNullOrEmpty(root) ? null : Path.Combine(root, "UnrealBuildAccelerator", "Cloud", installId, "ledger.jsonl");
		}

		/// <summary>How many more helpers of `coresEach` may start now, given the live ones.</summary>
		public int HelpersAllowed(IReadOnlyCollection<UbaCloudHelper> live, int coresEach)
		{
			int liveHelpers = live.Count(h => h.State != UbaCloudHelperState.Terminated);
			int liveCores = live.Where(h => h.State != UbaCloudHelperState.Terminated).Sum(h => Math.Max(h.Cores, coresEach));
			int byHelpers = _config.MaxHelpers - liveHelpers;
			int byCores = coresEach <= 0 ? byHelpers : (_config.MaxCores - liveCores) / coresEach;
			return Math.Max(0, Math.Min(byHelpers, byCores));
		}

		/// <summary>Core-hours of the given helpers up to now (or their end).</summary>
		public static double CoreHours(IEnumerable<UbaCloudHelper> helpers, DateTime nowUtc)
			=> helpers.Sum(h => Math.Max(0, ((h.EndedUtc ?? nowUtc) - h.LaunchedUtc).TotalHours) * Math.Max(1, h.Cores));

		/// <summary>Estimated US dollars for the given helpers.</summary>
		public double EstimateUsd(IEnumerable<UbaCloudHelper> helpers, DateTime nowUtc) => CoreHours(helpers, nowUtc) * _config.PricePerCoreHourUsd;

		/// <summary>Estimated spend of this calendar month (UTC) from the ledger.</summary>
		public double MonthToDateUsd(DateTime nowUtc)
		{
			if (_ledgerPath == null || !File.Exists(_ledgerPath))
			{
				return 0;
			}
			double total = 0;
			foreach (string line in File.ReadLines(_ledgerPath))
			{
				try
				{
					using JsonDocument doc = JsonDocument.Parse(line);
					JsonElement root = doc.RootElement;
					if (root.TryGetProperty("utc", out JsonElement utc) && DateTime.TryParse(utc.GetString(), null, System.Globalization.DateTimeStyles.AdjustToUniversal | System.Globalization.DateTimeStyles.AssumeUniversal, out DateTime when)
						&& when.Year == nowUtc.Year && when.Month == nowUtc.Month && root.TryGetProperty("usd", out JsonElement usd)
						&& usd.ValueKind == JsonValueKind.Number && usd.TryGetDouble(out double value))
					{
						total += value; // R5: a line whose usd is not a number is skipped (GetDouble threw and refused every session)
					}
				}
				catch (Exception ex) when (ex is JsonException || ex is InvalidOperationException || ex is FormatException)
				{
				}
			}
			return total;
		}

		/// <summary>
		/// Null when the month's budget still allows a session (or more helpers), else why not. R5: `sessionUsd` is the
		/// running estimate of the session in progress; the coordinator checks it every tick, so one long session can no
		/// longer overspend a budget that was checked only at its start.
		/// </summary>
		public string? BudgetRefusal(DateTime nowUtc, double sessionUsd = 0)
		{
			if (_config.MonthlyBudgetUsd <= 0)
			{
				return null;
			}
			double spent = MonthToDateUsd(nowUtc) + Math.Max(0, sessionUsd);
			return spent >= _config.MonthlyBudgetUsd
				? $"the estimated spend this month (${spent:F2}) has reached MonthlyBudgetUsd (${_config.MonthlyBudgetUsd:F2}); raise it in [{_config.Section}] or wait for next month"
				: null;
		}

		/// <summary>Append this session's helpers and estimate to the ledger.</summary>
		public void Record(IReadOnlyCollection<UbaCloudHelper> helpers, DateTime nowUtc, string provider)
		{
			if (_ledgerPath == null || helpers.Count == 0)
			{
				return;
			}
			Directory.CreateDirectory(Path.GetDirectoryName(_ledgerPath)!);
			string line = JsonSerializer.Serialize(new Dictionary<string, object>
			{
				["utc"] = nowUtc.ToString("o", System.Globalization.CultureInfo.InvariantCulture),
				["provider"] = provider,
				["helpers"] = helpers.Count,
				["core_hours"] = Math.Round(CoreHours(helpers, nowUtc), 3),
				["usd"] = Math.Round(EstimateUsd(helpers, nowUtc), 4),
			});
			File.AppendAllText(_ledgerPath, line + Environment.NewLine);
		}
	}
}
