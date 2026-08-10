// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics.Metrics;

namespace HordeServer.Tools
{
	/// <summary>
	/// How a tool download request was satisfied
	/// </summary>
	public enum ToolDownloadOutcome
	{
		/// <summary>
		/// The client was redirected to the storage backend, so the server transferred no data at all
		/// </summary>
		Redirected,

		/// <summary>
		/// Existing content was streamed through the server without assembling an archive
		/// </summary>
		Streamed,

		/// <summary>
		/// No precomputed archive was available, so one was built for this request
		/// </summary>
		Assembled,
	}

	/// <summary>
	/// Counters for tool downloads. Registered as a singleton, since controllers are created per request and
	/// instruments should outlive them.
	/// </summary>
	public sealed class ToolMetrics
	{
		const string OutcomeTag = "outcome";
		const string FormatTag = "format";

		readonly Counter<int> _downloadCounter;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="meter">Meter to create instruments from</param>
		public ToolMetrics(Meter meter)
		{
			ArgumentNullException.ThrowIfNull(meter);
			_downloadCounter = meter.CreateCounter<int>("horde.tools.download");
		}

		/// <summary>
		/// Records a tool download
		/// </summary>
		/// <param name="format">Archive format that was served</param>
		/// <param name="outcome">How the request was satisfied</param>
		public void RecordDownload(string format, ToolDownloadOutcome outcome)
			=> _downloadCounter.Add(1, new KeyValuePair<string, object?>(FormatTag, format), new KeyValuePair<string, object?>(OutcomeTag, outcome.ToString()));
	}
}
