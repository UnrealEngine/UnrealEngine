// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections;
using System.ComponentModel.DataAnnotations.Schema;
using EpicGames.Horde.Telemetry;

namespace EpicGames.Analytics.PerformanceTrends
{
	/// <summary>
	/// Utility class to handle standard telemetry operations, and metadata processing.
	/// </summary>
	public static class StandardTelemetryMetadata
	{
		#region -- Internal Constants --

		internal const string EngineVersion = "engineversion";
		internal const string EngineReleaseVersion = "enginereleaseversion";
		internal const string BuildVersion = "buildversion";
		internal const string Platform = "platform";
		internal const string TestId = "testid";
		internal const string TestName = "testname";
		internal const string TestConfigName = "testconfigname";
		internal const string GauntletTestType = "gauntlettesttype";
		internal const string GauntletSubTest = "gauntletsubtest";

		#endregion -- Internal Constants --

		#region -- Public Members --

		/// <summary>
		/// Sanitizes keys of the provided source hashtable.
		/// </summary>
		/// <param name="source">The source hashtable to sanitize.</param>
		/// <returns>A copy of the hashtable with all keys sanitized.</returns>
		public static Hashtable? SanitizeHashtable(Hashtable source)
		{
			if (source == null)
			{
				return null;
			}

			Hashtable sanitized = new Hashtable(source.Count);

			foreach (DictionaryEntry entry in source)
			{
				if (entry.Key is string sourceKey)
				{
					string sanitizedKey = sourceKey.Trim().Replace("/", "_", StringComparison.Ordinal)
							.Replace(" ", "_", StringComparison.Ordinal)
							.Replace("<", "_lt_", StringComparison.Ordinal)
							.Replace(">", "_gt_", StringComparison.Ordinal);

					// Verify that after sanitization we don't already have this sourceKey, otherwise suffix the sourceKey.
					string finalKey = sanitizedKey;
					bool wasSanitized = sourceKey != finalKey;
					int suffix = 1;

					// If we have actually sanitized, it means we are at risk of flattening an existing sourceKey.
					// Check to see whether the final sourceKey already exists within our source; if so it means we created a sanitized sourceKey that overwrites something existing (because we know we've sanitized).
					// Check to see that we also haven't generated a sanitized sourceKey that overlaps with another sanitized sourceKey.
					while (wasSanitized && (source.ContainsKey(finalKey) || sanitized.ContainsKey(finalKey)))
					{
						suffix++;
						finalKey = $"{sanitizedKey}_{suffix}";
					}

					sanitized[finalKey] = entry.Value;
				}
				else
				{
					sanitized[entry.Key] = entry.Value;
				}
			}

			return sanitized;
		}

		/// <summary>
		/// The standard metadata keys.
		/// </summary>
		public static readonly string[] StandardMetadataKeys = new string[]
		{
				EngineVersion,
				EngineReleaseVersion,
				BuildVersion,
				Platform,
				TestId,
				TestName,
				TestConfigName,
				GauntletTestType,
				GauntletSubTest
		};

		/// <summary>
		/// Creates a new hashtable only with the required metadata entries retained (if they exist).
		/// </summary>
		/// <param name="sourceTable">The source table.</param>
		/// <returns>Hashtable with the required metadata entries.</returns>
		public static Hashtable CreateFilteredHashtable(Hashtable sourceTable)
		{
			Hashtable returnTable = new Hashtable();

			for (int i = 0; i < StandardMetadataKeys.Length; i++)
			{
				string key = StandardMetadataKeys[i];
				if (sourceTable.ContainsKey(key))
				{
					returnTable[key] = sourceTable[key];
				}
			}

			return returnTable;
		}

		#endregion -- Public Members --
	}

	/// <summary>
	/// Abstract record that describes the shared metadata for performance trend telemetry.
	/// </summary>
	public abstract record PerformanceTrendTelemetry : HordeContextTelemetryRecord
	{
		#region -- Public Members --

		/// <summary>
		/// The engine version of the telemetry.
		/// </summary>
		[Column("engineversion")]
		public string? EngineVersion { get; init; }

		/// <summary>
		/// The engine release version of the telemetry.
		/// </summary>
		[Column("enginereleaseversion")]
		public string? EngineReleaseVersion { get; init; }

		/// <summary>
		/// The build version of the telemetry.
		/// </summary>
		[Column("buildversion")]
		public string? BuildVersion { get; init; }

		/// <summary>
		/// The platform of the telemetry.
		/// </summary>
		[Column("platform")]
		public string? Platform { get; init; }

		/// <summary>
		/// The test id for the telemetry, if applicable.
		/// </summary>
		[Column("testid")]
		public string? TestId { get; init; }

		/// <summary>
		/// The test name for the telemetry, if applicable.
		/// </summary>
		[Column("testname")]
		public string? TestName { get; init; }

		/// <summary>
		/// The test config name for the telemetry, if applicable.
		/// </summary>
		[Column("testconfigname")]
		public string? TestConfigName { get; init; }

		/// <summary>
		/// The test type, if applicable.
		/// </summary>
		[Column("gauntlettesttype")]
		public string? GauntletTestType { get; init; }

		/// <summary>
		/// The sub test type, if applicable.
		/// </summary>
		[Column("gauntletsubtest")]
		public string? GauntletSubTest { get; init; }

		/// <summary>
		/// Thether this represents collated data, or not.
		/// </summary>
		[Column("collated")]
		public bool Collated { get; init; }

		/// <summary>
		/// Summary table name.
		/// </summary>
		[Column("summary_name")]
		public string? SummaryName { get; init; }

		#endregion -- Public Members --

		/// <summary>
		/// No arg constructor for ORM construction.
		/// </summary>
		/// <remarks>Used for ORM instantiation.</remarks>
		protected PerformanceTrendTelemetry() : base() { }

		/// <summary>
		/// Constructor.
		/// </summary>
		/// <param name="source">The source table to construct the telemetry record from.</param>
		/// <param name="eventName">The event name.</param>
		/// <param name="schemaVersion">The schema version of the telemetry.</param>
		/// <param name="sessionId">The id used to correlate telemetry emitted in the same session.</param>
		/// <param name="sessionLabel">The label used to correlate telemetry emitted across multiple sessions.</param>
		/// <param name="isBuildMachine">True whether this is a build machine context, false otherwise.</param>
		/// <param name="hordeUrlStr">The horde url.</param>
		/// <param name="streamId">The stream id.</param>
		/// <param name="templateId">The template id.</param>
		/// <param name="jobId">The Horde job id.</param>
		/// <param name="stepId">The Horde step id.</param>
		/// <param name="commitIdOrdered">The ordered commitId.</param>
		/// <param name="commitId">The commitId.</param>
		/// <param name="summaryName">The summary name.</param>
		/// <param name="collated">Whether this record represents pre-aggregation.</param>
#pragma warning disable CA1054 // URI-like parameters should not be strings
		protected PerformanceTrendTelemetry(Hashtable source, string eventName, int schemaVersion, string? sessionId, string? sessionLabel, bool isBuildMachine, string? hordeUrlStr, string? streamId, string? templateId, string? jobId, string? stepId, int? commitIdOrdered, string? commitId, string summaryName, bool collated) : base(eventName, schemaVersion, sessionId, sessionLabel, isBuildMachine, hordeUrlStr, streamId, templateId, jobId, stepId, commitIdOrdered, commitId)
#pragma warning restore CA1054 // URI-like parameters should not be strings
		{
			if (source == null)
			{
				return;
			}

			EngineVersion = GetString(source, StandardTelemetryMetadata.EngineVersion);
			EngineReleaseVersion = GetString(source, StandardTelemetryMetadata.EngineReleaseVersion);
			BuildVersion = GetString(source, StandardTelemetryMetadata.BuildVersion);
			Platform = GetString(source, StandardTelemetryMetadata.Platform);
			TestId = GetString(source, StandardTelemetryMetadata.TestId);
			TestName = GetString(source, StandardTelemetryMetadata.TestName);
			TestConfigName = GetString(source, StandardTelemetryMetadata.TestConfigName);
			GauntletTestType = GetString(source, StandardTelemetryMetadata.GauntletTestType);
			GauntletSubTest = GetString(source, StandardTelemetryMetadata.GauntletSubTest);
			SummaryName = summaryName;
			Collated = collated;
		}

		#region -- Private API --

		private static string? GetString(Hashtable table, string key)
		{
			if (!table.ContainsKey(key))
			{
				return null;
			}

			return table[key] as string;
		}

		#endregion -- Private API --
	}
}