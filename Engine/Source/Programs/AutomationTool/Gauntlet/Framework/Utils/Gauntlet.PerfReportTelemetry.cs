// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Net.Http;
using System.Text.Json;
using System.Threading;
using AutomationTool;
using EpicGames.Analytics;
using EpicGames.Analytics.PerformanceTrends;
using EpicGames.Horde;
using EpicGames.Horde.Telemetry;
using Microsoft.Extensions.DependencyInjection;

#nullable enable

namespace Gauntlet
{
	/// <summary>
	/// Posts PerfReportTool summary tables (written with -summaryTableOutputFormats json) to Horde telemetry, one event per row.
	/// Each instance is one telemetry session.
	/// </summary>
	public class PerfReportTelemetry
	{
		// Horde's ingest tables (eg. horde.state_performance_key_stats) key off the app identity, event names and schema version, so keep these stable.
		private const string AppId = "Horde";
		private const int AppVersion = 1;
		private const string AppEnvironment = "Dev";
		private const string EventNamePrefix = "State.Performance";
		private const int SchemaVersion = 2;
		private static readonly TimeSpan PostTimeout = TimeSpan.FromSeconds(15);

		/// <summary>
		/// Columns that must be in the summary table for events to carry the standard metadata. Pass to PerfReportTool via -summaryTableXmlAppend (or add to -customTable).
		/// csvid is listed explicitly because PerfReportTool otherwise only adds it as a hidden column, which the JSON output omits.
		/// </summary>
		public static IReadOnlyList<string> RequiredSummaryTableColumns { get; } = [.. StandardTelemetryMetadata.StandardMetadataKeys, "csvid"];

		private readonly string SessionId = Guid.NewGuid().ToString("N");
		private readonly string? TestIdentity;
		private readonly string? SessionLabel;
		private readonly IReadOnlyDictionary<string, string>? PayloadMetadata;

		/// <param name="TestIdentity">Identity used to group events. Only applied to rows without a TestIdentity column.</param>
		/// <param name="SessionLabel">Label used to correlate events across sessions.</param>
		/// <param name="PayloadMetadata">Values applied to every event, overriding any existing keys.</param>
		public PerfReportTelemetry(string? TestIdentity = null, string? SessionLabel = null, IReadOnlyDictionary<string, string>? PayloadMetadata = null)
		{
			this.TestIdentity = string.IsNullOrEmpty(TestIdentity) ? null : TestIdentity;
			this.SessionLabel = string.IsNullOrEmpty(SessionLabel) ? null : SessionLabel;
			this.PayloadMetadata = PayloadMetadata;
		}

		/// <summary>
		/// Parses "key=value" pairs separated by ',' or ';'.
		/// </summary>
		public static Dictionary<string, string> ParsePayloadMetadata(string? Metadata)
		{
			Dictionary<string, string> Result = new Dictionary<string, string>();
			if (string.IsNullOrEmpty(Metadata))
			{
				return Result;
			}

			foreach (string Entry in Metadata.Split(',', ';'))
			{
				string[] Pair = Entry.Split('=', 2);
				if (Pair.Length == 2 && Pair[0].Length > 0)
				{
					Result[Pair[0]] = Pair[1];
				}
			}
			return Result;
		}

		/// <summary>
		/// Posts every row of a summary table JSON file as a telemetry event. Failures are logged rather than thrown.
		/// </summary>
		/// <param name="JsonPath">Summary table JSON written by PerfReportTool.</param>
		/// <param name="SummaryTableName">The -summaryTable name the file was generated with.</param>
		/// <param name="bCollated">Whether the file holds the collated table.</param>
		/// <returns>True if Horde accepted the events.</returns>
		public bool UploadSummaryTable(string JsonPath, string? SummaryTableName, bool bCollated)
		{
			if (string.IsNullOrEmpty(SummaryTableName))
			{
				SummaryTableName = "default";
			}
			string EventName = $"{EventNamePrefix}.{SummaryTableName}" + (bCollated ? ".Collated" : string.Empty);

			List<Hashtable> Payloads;
			try
			{
				Payloads = CreatePayloads(JsonPath, SummaryTableName, EventName, bCollated);
			}
			catch (Exception Ex) when (Ex is IOException || Ex is UnauthorizedAccessException || Ex is JsonException || Ex is InvalidOperationException)
			{
				Log.Info("[Telemetry] Unable to read summary table {0}: {1}", JsonPath, Ex.Message);
				return false;
			}

			if (Payloads.Count == 0)
			{
				Log.Info("[Telemetry] Summary table {0} has no rows; nothing to post.", JsonPath);
				return false;
			}

			// Telemetry is best-effort, so report failures without warnings that would affect the job outcome.
			try
			{
				IHordeClient HordeClient = CommandUtils.ServiceProvider.GetRequiredService<IHordeClient>();
				using HordeHttpClient HttpClient = HordeClient.CreateHttpClient();
				using CancellationTokenSource Cancellation = new CancellationTokenSource(PostTimeout);
				using HttpResponseMessage Response = HttpClient.PostTelemetryAsync(AppId, AppVersion, AppEnvironment, Payloads.ToArray(), SessionId, Cancellation.Token).GetAwaiter().GetResult();

				if (!Response.IsSuccessStatusCode)
				{
					Log.Info("[Telemetry] Posting {0} {1} events failed with status {2}.", Payloads.Count, EventName, Response.StatusCode);
					return false;
				}
			}
			catch (Exception Ex)
			{
				Log.Info("[Telemetry] Posting {0} {1} events failed: {2}", Payloads.Count, EventName, Ex.Message);
				return false;
			}

			Log.Info("[Telemetry] Posted {0} {1} events.", Payloads.Count, EventName);
			return true;
		}

		private List<Hashtable> CreatePayloads(string JsonPath, string SummaryTableName, string EventName, bool bCollated)
		{
			Hashtable Context = new HordeContextTelemetryRecord(EventName, SchemaVersion, SessionId, SessionLabel).ToHashtable();

			using JsonDocument Document = JsonDocument.Parse(File.ReadAllText(JsonPath));

			// The file maps each row key to an object of column values.
			List<Hashtable> Payloads = new List<Hashtable>();
			foreach (JsonProperty Row in Document.RootElement.EnumerateObject())
			{
				Hashtable Payload = new Hashtable();
				foreach (JsonProperty Column in Row.Value.EnumerateObject())
				{
					Payload[Column.Name] = Column.Value.ValueKind switch
					{
						JsonValueKind.Number => (object)Column.Value.GetDouble(),
						JsonValueKind.String => Column.Value.GetString(),
						_ => Column.Value.Clone()
					};
				}

				Payload["SummaryName"] = SummaryTableName;
				if (!Payload.ContainsKey("TestIdentity") && !string.IsNullOrEmpty(TestIdentity))
				{
					Payload["TestIdentity"] = TestIdentity;
				}
				Payload["Collated"] = bCollated;

				Payload = StandardTelemetryMetadata.SanitizeHashtable(Payload)!;
				AnalyticsTelemetryHelpers.MergeLeft(Payload, Context);

				if (PayloadMetadata != null)
				{
					foreach (KeyValuePair<string, string> Pair in PayloadMetadata)
					{
						Payload[Pair.Key] = Pair.Value;
					}
				}

				Payloads.Add(Payload);
			}
			return Payloads;
		}
	}
}
