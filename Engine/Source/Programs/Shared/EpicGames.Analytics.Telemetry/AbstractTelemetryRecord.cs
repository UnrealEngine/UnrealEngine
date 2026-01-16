// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections;
using System.ComponentModel.DataAnnotations.Schema;

namespace EpicGames.Analytics
{
	/// <summary>
	/// Describes the base elements required for telemetry.
	/// </summary>
	public abstract record AbstractTelemetryRecord
	{
		#region -- Public Properties --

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

		#endregion -- Public Properties --

		#region -- Public Api --

		/// <summary>
		/// Produces a hashtable representation of the telemetry record.
		/// </summary>
		/// <returns>Hashtable representing the underyling telemetry record.</returns>
		/// <remarks>
		///		This is used primarily for interop in <see cref="Hashtable"/> oriented systems.
		///		For more compositional telemetry structs, utilize <see cref="System.Text.Json.Serialization.JsonConverter"/>.
		/// </remarks>
		public Hashtable ToHashtable()
		{
			Hashtable result = new Hashtable();
			WriteProperties(result);
			return result;
		}

		#endregion -- Public Api --

		#region -- Protected Api --

		/// <summary>
		/// No arg constructor for ORM construction.
		/// </summary>
		/// <remarks>used for ORM instantiation.</remarks>
		protected AbstractTelemetryRecord()
		{
			EventName = System.String.Empty;
			SchemaVersion = -1;
		}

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

		/// <summary>
		/// Template pattern method that appends serializable properties to the in hashtable.
		/// </summary>
		/// <param name="hashtable">The input hashtable to apply properties to.</param>
		/// <remarks>When overriding, a call to the base should be made.</remarks>
		protected virtual void WriteProperties(Hashtable hashtable)
		{
			hashtable[nameof(EventName)] = EventName;
			hashtable[nameof(SchemaVersion)] = SchemaVersion;
		}

		#endregion -- Protected Api --
	}
}