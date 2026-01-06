// Copyright Epic Games, Inc. All Rights Reserved.

using System.ComponentModel.DataAnnotations.Schema;

namespace EpicGames.Analytics
{
	/// <summary>
	/// Describes the base elements required for telemetry.
	/// </summary>
	public abstract record AbstractTelemetryRecord
	{
		/// <summary>
		/// The telemetry event name.
		/// </summary>
		[Column("event_name")]
		public string EventName { get; init; }

		/// <summary>
		/// The schema version of the telemetry.
		/// </summary>
		[Column("schema_version")]
		public int SchemaVersion { get; init; }

		/// <summary>
		/// Constructor.
		/// </summary>
		/// <param name="eventName">The event name.</param>
		/// <param name="schemaVersion">The schema version.</param>
		protected AbstractTelemetryRecord(string eventName, int schemaVersion)
		{
			EventName = eventName;
			SchemaVersion = schemaVersion;
		}
	}
}