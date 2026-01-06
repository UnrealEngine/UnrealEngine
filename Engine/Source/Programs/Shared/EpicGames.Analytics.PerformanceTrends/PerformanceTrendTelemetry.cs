// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections;
using System.ComponentModel.DataAnnotations.Schema;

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
				if (entry.Key is string key)
				{
					string sanitizedKey = key.Replace("<", "_lt_", StringComparison.Ordinal).Replace(">", "_gt_", StringComparison.Ordinal);
					sanitized[sanitizedKey] = entry.Value;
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
	public abstract record PerformanceTrendTelemetry : AbstractTelemetryRecord
	{
		#region -- Public Members --

		/// <summary>
		/// The engine version of the telemetry.
		/// </summary>
		[Column("engine_version")]
		public string? EngineVersion { get; init; }

		/// <summary>
		/// The engine release version of the telemetry.
		/// </summary>
		[Column("engine_release_version")]
		public string? EngineReleaseVersion { get; init; }

		/// <summary>
		/// The build version of the telemetry.
		/// </summary>
		[Column("build_version")]
		public string? BuildVersion { get; init; }

		/// <summary>
		/// The platform of the telemetry.
		/// </summary>
		[Column("platform")]
		public string? Platform { get; init; }

		/// <summary>
		/// The test id for the telemetry, if applicable.
		/// </summary>
		[Column("test_id")]
		public string? TestId { get; init; }

		/// <summary>
		/// The test name for the telemetry, if applicable.
		/// </summary>
		[Column("test_name")]
		public string? TestName { get; init; }

		/// <summary>
		/// The test config name for the telemetry, if applicable.
		/// </summary>
		[Column("test_config_name")]
		public string? TestConfigName { get; init; }

		/// <summary>
		/// The test type, if applicable.
		/// </summary>
		[Column("gauntlet_test_type")]
		public string? GauntletTestType { get; init; }

		/// <summary>
		/// The sub test type, if applicable.
		/// </summary>
		[Column("gauntlet_sub_test")]
		public string? GauntletSubTest { get; init; }

		#endregion -- Public Members --

		/// <summary>
		/// Constructor.
		/// </summary>
		/// <param name="source">The source table to construct the telemetry record from.</param>
		/// <param name="eventName">The event name.</param>
		/// <param name="schemaVersion">The schema version of the telemetry.</param>
		protected PerformanceTrendTelemetry(Hashtable source, string eventName, int schemaVersion) : base(eventName, schemaVersion)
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