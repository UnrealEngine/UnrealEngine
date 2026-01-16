// Copyright Epic Games, Inc. All Rights Reserved.

using System.ComponentModel.DataAnnotations.Schema;
using EpicGames.Analytics.PerformanceTrends;
using EpicGames.Analytics.Telemetry;

namespace EpicGames.Analytics
{
	/// <summary>
	/// Telemetry record that describes key stats for performance tests.
	/// </summary>
	[AnalyticsTableGen]
	[Table("personal_schema.jgamble.state_performance_key_stat")]
	public record KeyStatTelemetryRecord : PerformanceTrendTelemetry
	{
		/// <summary>
		///Dynamic resolution max percentage.
		/// </summary>
		[Column("dynamic_resolution_percentage_max")]
		public int DynamicResolutionPercentageMax { get; init; }

		/// <summary>
		/// Csv id used to create this record.
		/// </summary>
		[Column("csvid")]
		public string? CsvId { get; init; }

		/// <summary>
		/// Average GPU time.
		/// </summary>
		[Column("gpu_time_avg")]
		public float GpuTimeAvg { get; init; }

		/// <summary>
		/// Max physical memory used.
		/// </summary>
		[Column("physical_used_mb_max")]
		public float PhysicalUsedMbMax { get; init; }

		/// <summary>
		/// Dynamic resolution through Nanite.
		/// </summary>
		[Column("dynamic_resolution_vsm_nanite")]
		public int DynamicResolutionVsmNanite { get; init; }

		/// <summary>
		/// Render thread time on critical path.
		/// </summary>
		[Column("render_thread_time_critical_path")]
		public float RenderThreadTimeCriticalPath { get; init; }

		/// <summary>
		/// MVP.
		/// </summary>
		[Column("mvp")]
		public float MVP { get; init; }

		/// <summary>
		/// Hitches per minute.
		/// </summary>
		[Column("hitches_min")]
		public float HitchesMin { get; init; }

		/// <summary>
		/// Hitch time percent.
		/// </summary>
		[Column("hitch_time_percent")]
		public float HitchTimePercent { get; init; }

		/// <summary>
		/// Game thread time average.
		/// </summary>
		[Column("game_threadtime_avg")]
		public float GameThreadtimeAvg { get; init; }

		/// <summary>
		/// Render thread time average.
		/// </summary>
		[Column("render_threadtime_avg")]
		public float RenderThreadtimeAvg { get; init; }

		/// <summary>
		/// Game thead time on critical path.
		/// </summary>
		[Column("game_thread_time_critical_path")]
		public float GameThreadTimeCriticalPath { get; init; }

		/// <summary>
		/// Dynamic reoslution percentage average.
		/// </summary>
		[Column("dynamic_resolution_percentage_avg")]
		public float DynamicResolutionPercentageAvg { get; init; }

		/// <summary>
		/// No arg constructor for ORM construction.
		/// </summary>
		/// <remarks>Used for ORM instantiation.</remarks>
		public KeyStatTelemetryRecord() : base() { }
	}
}