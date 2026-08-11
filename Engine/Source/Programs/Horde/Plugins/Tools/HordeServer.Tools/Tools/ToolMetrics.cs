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
	/// Result of trying to build a precomputed archive for a deployment
	/// </summary>
	public enum ToolArchiveOutcome
	{
		/// <summary>
		/// The archive was built, anchored, and recorded on the deployment
		/// </summary>
		Created,

		/// <summary>
		/// There was nothing to do; the deployment already had an archive, or is no longer eligible for one
		/// </summary>
		Skipped,

		/// <summary>
		/// The archive could not be built or recorded. Downloads keep using the on-demand fallback until the
		/// next attempt succeeds.
		/// </summary>
		Failed,

		/// <summary>
		/// The deployment disappeared while its archive was being built, so the archive was discarded
		/// </summary>
		Abandoned,
	}

	/// <summary>
	/// Counters for tool downloads and archive creation. Registered as a singleton, since controllers are
	/// created per request and instruments should outlive them.
	/// </summary>
	public sealed class ToolMetrics
	{
		const string OutcomeTag = "outcome";
		const string FormatTag = "format";

		readonly Counter<int> _downloadCounter;
		readonly Counter<int> _archiveCounter;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="meter">Meter to create instruments from</param>
		public ToolMetrics(Meter meter)
		{
			ArgumentNullException.ThrowIfNull(meter);
			_downloadCounter = meter.CreateCounter<int>("horde.tools.download");
			_archiveCounter = meter.CreateCounter<int>("horde.tools.archive");
		}

		/// <summary>
		/// Records a tool download
		/// </summary>
		/// <param name="format">Archive format that was served</param>
		/// <param name="outcome">How the request was satisfied</param>
		public void RecordDownload(string format, ToolDownloadOutcome outcome)
			=> _downloadCounter.Add(1, new KeyValuePair<string, object?>(FormatTag, format), new KeyValuePair<string, object?>(OutcomeTag, outcome.ToString()));

		/// <summary>
		/// Records an attempt to build a precomputed archive for a deployment
		/// </summary>
		/// <param name="outcome">Result of the attempt</param>
		public void RecordArchive(ToolArchiveOutcome outcome)
			=> _archiveCounter.Add(1, new KeyValuePair<string, object?>(OutcomeTag, outcome.ToString()));
	}
}
