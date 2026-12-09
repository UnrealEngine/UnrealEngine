// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;

namespace UnrealBuildTool
{
	/// <summary>
	/// Cost controls of a UBA Cloud session: caps on helpers and cores, the session's estimated spend from
	/// instance-seconds, and a month-to-date ledger (JSON lines in
	/// %LOCALAPPDATA%/UnrealBuildAccelerator/Cloud/&lt;install&gt;/ledger.jsonl) checked against MonthlyBudgetUsd before a
	/// session asks for helpers. Each launch first adds its upper bound (a reserve line), and the session's close adds the
	/// difference to the actual estimate (a settle line), so a session that is killed or crashes still counts. The ledger
	/// is per user and machine. Azure setup also creates a budget alert in the cloud; on AWS and GCP set one up by hand.
	/// </summary>
	sealed class UbaCloudBudget
	{
		readonly UbaCloudConfig _config;
		readonly string? _ledgerPath;
		// Reserve lines this session wrote and its close has not settled yet, by helper id: when and how much
		readonly Dictionary<string, (DateTime Utc, double Usd)> _reserves = new(StringComparer.Ordinal);
		readonly System.Threading.Lock _reservesLock = new();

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
			// the ledger already holds what this session reserved this month, so only the estimate above it is added
			double spent = MonthToDateUsd(nowUtc) + Math.Max(0, sessionUsd - ReservedInMonth(nowUtc));
			return spent >= _config.MonthlyBudgetUsd
				? $"the estimated spend this month (${spent:F2}) has reached MonthlyBudgetUsd (${_config.MonthlyBudgetUsd:F2}); raise it in [{_config.Section}] or wait for next month"
				: null;
		}

		/// <summary>
		/// Append this session's helpers and estimate to the ledger and settle the reserves of those helpers
		/// (<see cref="Reserve"/>): a reserve made in an earlier month is released in that month, one made this month is
		/// taken off this line. Reserves of helpers not in `helpers` stay counted.
		/// </summary>
		/// <param name="helpers">The session's helpers</param>
		/// <param name="nowUtc">The current time</param>
		/// <param name="provider">Provider name, such as "Aws"</param>
		public void Record(IReadOnlyCollection<UbaCloudHelper> helpers, DateTime nowUtc, string provider)
		{
			List<(DateTime Utc, double Usd)> settled = [];
			lock (_reservesLock)
			{
				foreach (UbaCloudHelper helper in helpers)
				{
					if (_reserves.Remove(helper.Id, out (DateTime Utc, double Usd) reserve))
					{
						settled.Add(reserve);
					}
				}
			}
			if (helpers.Count == 0)
			{
				return;
			}
			foreach (IGrouping<(int Year, int Month), (DateTime Utc, double Usd)> month in settled.Where(r => !IsSameMonth(r.Utc, nowUtc)).GroupBy(r => (r.Utc.Year, r.Utc.Month)))
			{
				Append(new Dictionary<string, object>
				{
					["utc"] = month.Min(r => r.Utc).ToString("o", System.Globalization.CultureInfo.InvariantCulture),
					["provider"] = provider,
					["kind"] = "release",
					["usd"] = -Math.Round(month.Sum(r => r.Usd), 4),
				});
			}
			double reservedThisMonth = settled.Where(r => IsSameMonth(r.Utc, nowUtc)).Sum(r => r.Usd);
			double usd = EstimateUsd(helpers, nowUtc);
			Dictionary<string, object> entry = new()
			{
				["utc"] = nowUtc.ToString("o", System.Globalization.CultureInfo.InvariantCulture),
				["provider"] = provider,
				["helpers"] = helpers.Count,
				["core_hours"] = Math.Round(CoreHours(helpers, nowUtc), 3),
				["usd"] = Math.Round(usd - reservedThisMonth, 4),
			};
			if (settled.Count > 0)
			{
				entry["kind"] = "settle";
				entry["estimate_usd"] = Math.Round(usd, 4);
			}
			Append(entry);
		}

		/// <summary>
		/// Append the most the given just-launched helpers can cost (their cores for `maxLifetime`, after which they power
		/// off) to the ledger, before they run, so a session that never reaches its close still counts.
		/// </summary>
		/// <param name="helpers">The helpers just launched</param>
		/// <param name="maxLifetime">How long a helper can live at most</param>
		/// <param name="nowUtc">The current time</param>
		/// <param name="provider">Provider name, such as "Aws"</param>
		/// <returns>The amount reserved; <see cref="Record"/> settles it</returns>
		public double Reserve(IReadOnlyCollection<UbaCloudHelper> helpers, TimeSpan maxLifetime, DateTime nowUtc, string provider)
		{
			if (helpers.Count == 0 || _ledgerPath == null)
			{
				return 0;
			}
			double hours = Math.Max(0, maxLifetime.TotalHours);
			double coreHours = helpers.Sum(h => Math.Max(1, h.Cores)) * hours;
			double usd = Math.Round(coreHours * _config.PricePerCoreHourUsd, 4);
			Append(new Dictionary<string, object>
			{
				["utc"] = nowUtc.ToString("o", System.Globalization.CultureInfo.InvariantCulture),
				["provider"] = provider,
				["kind"] = "reserve",
				["helpers"] = helpers.Count,
				["core_hours"] = Math.Round(coreHours, 3),
				["usd"] = usd,
			});
			lock (_reservesLock)
			{
				foreach (UbaCloudHelper helper in helpers)
				{
					_reserves[helper.Id] = (nowUtc, Math.Max(1, helper.Cores) * hours * _config.PricePerCoreHourUsd);
				}
			}
			return usd;
		}

		/// <summary>What this session reserved in the calendar month (UTC) of `nowUtc` and has not settled.</summary>
		/// <param name="nowUtc">The current time</param>
		/// <returns>US dollars</returns>
		double ReservedInMonth(DateTime nowUtc)
		{
			lock (_reservesLock)
			{
				return _reserves.Values.Where(r => IsSameMonth(r.Utc, nowUtc)).Sum(r => r.Usd);
			}
		}

		/// <summary>Whether two times fall in the same calendar month (UTC).</summary>
		/// <param name="a">One time</param>
		/// <param name="b">The other time</param>
		/// <returns>True for the same year and month</returns>
		static bool IsSameMonth(DateTime a, DateTime b) => a.Year == b.Year && a.Month == b.Month;

		/// <summary>Append one JSON line to the ledger; nothing when there is no ledger path.</summary>
		/// <param name="entry">The line's fields</param>
		void Append(Dictionary<string, object> entry)
		{
			if (_ledgerPath == null)
			{
				return;
			}
			Directory.CreateDirectory(Path.GetDirectoryName(_ledgerPath)!);
			File.AppendAllText(_ledgerPath, JsonSerializer.Serialize(entry) + Environment.NewLine);
		}
	}
}
