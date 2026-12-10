// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Buffers.Binary;
using System.Buffers.Text;
using System.Collections.Concurrent;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Runtime.CompilerServices;
using EpicGames.Horde.Streams;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;

namespace HordeServer.VersionControl.Perforce
{
	/// <summary>
	/// OpenTelemetry instruments for Perforce commands, connections and commit ingestion
	/// </summary>
	sealed class PerforceMetrics : IDisposable
	{
		/// <summary>
		/// Tag value used for an empty server or command name. Names are otherwise used as-is: commands come from code, and
		/// servers are their configured address (before DNS resolution) or, for edge servers, the address in their server
		/// spec, so they are bounded and tagged identically on every instance.
		/// </summary>
		public const string OtherTagValue = "other";

		/// <summary>
		/// Command tag value used for opening a connection. Perforce has no command of this name.
		/// </summary>
		public const string ConnectCommand = "connect";

		// Text written to the output by the process-based client when it cannot reach the server, in place of any records
		static ReadOnlySpan<byte> ConnectionErrorPrefix => "Perforce client error:"u8;

		// Checks whether output starts with the connection error text. The text can arrive over several reads, and the record
		// readers throw as soon as the output does not start with a record, without reading the rest, so a partial match counts.
		static bool StartsWithConnectionError(ReadOnlySpan<byte> data)
			=> data.Length > 0 && (data.StartsWith(ConnectionErrorPrefix) || ConnectionErrorPrefix.StartsWith(data));

		/// <summary>
		/// Number of pooled connections to a server
		/// </summary>
		readonly record struct ConnectionCounts(int InUse, int Idle);

		/// <summary>
		/// Instruments registered on a meter. Instruments cannot be removed from a meter, so they are created once per meter
		/// and shared by every <see cref="PerforceMetrics"/> created for it. The gauges report the live instances only.
		/// </summary>
		sealed class Instruments
		{
			public readonly Histogram<double> CommandDuration;
			public readonly Counter<long> CommandErrors;
			public readonly Counter<long> ClusterUnavailable;
			public readonly Counter<long> CommitsIngested;
			public readonly Counter<long> CommitsSkipped;
			public readonly Histogram<double> CommitIngestDelay;
			public readonly Counter<long> CacheResets;

			readonly Lock _lockObject = new Lock();
			readonly List<PerforceMetrics> _instances = new List<PerforceMetrics>();

			public Instruments(Meter meter)
			{
				CommandDuration = meter.CreateHistogram<double>("horde.perforce.command.duration", unit: "s", description: "Duration of Perforce commands issued on the server's pooled connections, from issuing the command until its output is disposed, by command, server and outcome (success, error, failure, cancelled). command=connect is the time taken to open a connection, so a server which cannot be reached is reported even when no command gets as far as running. Once the load balancer has marked every server of a cluster unhealthy, no connection is attempted: see horde.perforce.cluster.unavailable. The process-based client, used where the native client is not supported, does not contact the server to open a connection: its connect always succeeds, and a server it cannot reach fails the first command instead. Connections opened outside the pool (load balancer health checks, config reads, replication) are not recorded.");
				CommandErrors = meter.CreateCounter<long>("horde.perforce.command.errors", description: "Number of Perforce commands issued on the server's pooled connections which returned an error record with failed or fatal severity (error_type=server_error), or which failed to connect, run or read their output, including output which ends with an incomplete record (error_type=exception), by command and server. Failures to connect are counted as command=connect, or with the process-based client, as the command which failed to connect. Connections which are not attempted because no server of the cluster is healthy are counted by horde.perforce.cluster.unavailable instead. Errors found while parsing complete records (eg. a record missing a field) are not counted.");
				ClusterUnavailable = meter.CreateCounter<long>("horde.perforce.cluster.unavailable", description: "Number of connections which were not opened because the load balancer found no healthy server in the cluster, by cluster. The load balancer marks a server unhealthy when it fails the health check run every minute, after which no connection to it is attempted, so during an outage this is what keeps reporting it. Pooled connections opened before are still used until they expire, and their failures are counted by horde.perforce.command.errors.");
				CommitsIngested = meter.CreateCounter<long>("horde.commits.ingested", description: "Number of newly submitted changes added to the commit cache, by cluster and stream. Changes which are added again after being modified (eg. their description was edited) are not counted, nor are those added by the initial sync of a cluster, which were submitted before it was polled.");
				CommitsSkipped = meter.CreateCounter<long>("horde.commits.ingest.skipped", description: "Number of newly submitted changes which could not be added to the commit cache and will not be retried, by cluster and reason (describe_failed, commit_failed). commit_failed is counted once per stream the change could not be added to, and is also tagged with the stream; describe_failed is counted once per change. Also counted for the changes fetched by the initial sync of a cluster, which are lost all the same.");
				CommitIngestDelay = meter.CreateHistogram<double>("horde.commits.ingest.delay", unit: "s", description: "Time between a change being submitted and it being added to the commit cache, by cluster and stream. Not recorded for the initial sync of a cluster, whose changes were submitted before it was polled.");
				CacheResets = meter.CreateCounter<long>("horde.commits.ingest.resets", description: "Number of times the commit cache of a cluster was reset because more changes were submitted since the previous poll than one poll fetches, by cluster. Only the newest of those changes are added to the cache; the older ones are counted neither as ingested nor as skipped. Not counted for the initial sync of a cluster, which always fetches only the newest changes.");

				meter.CreateObservableGauge("horde.perforce.connections.in_use", () => GetConnectionMeasurements(x => x.InUse), description: "Number of Perforce connections currently checked out of the server's connection pool, by server. Reported for servers with pooled connections in use or idle.");
				meter.CreateObservableGauge("horde.perforce.connections.idle", () => GetConnectionMeasurements(x => x.Idle), description: "Number of idle Perforce connections in the server's connection pool, by server. Reported for servers with pooled connections in use or idle.");
				meter.CreateObservableGauge("horde.commits.last_poll_timestamp", GetLastPollTimeMeasurements, unit: "s", description: "Unix time of the last completed commit cache poll for each cluster, on this instance. While the cluster's server cannot be reached, the last value is still reported. Not reported once this instance stops polling the cluster (when another instance takes over polling, or the cluster is removed from the configuration). A poll can complete while individual changes are skipped; see horde.commits.ingest.skipped. The poll time also stops advancing while a downtime is active, because polling is paused then.");
			}

			public void Add(PerforceMetrics instance)
			{
				lock (_lockObject)
				{
					_instances.Add(instance);
				}
			}

			public void Remove(PerforceMetrics instance)
			{
				lock (_lockObject)
				{
					_instances.Remove(instance);
				}
			}

			PerforceMetrics[] GetInstances()
			{
				lock (_lockObject)
				{
					return _instances.ToArray();
				}
			}

			List<Measurement<int>> GetConnectionMeasurements(Func<ConnectionCounts, int> selectCount)
			{
				Dictionary<string, ConnectionCounts> totals = new Dictionary<string, ConnectionCounts>(StringComparer.OrdinalIgnoreCase);
				foreach (PerforceMetrics instance in GetInstances())
				{
					instance.AddConnectionCounts(totals);
				}
				return totals.Select(x => new Measurement<int>(selectCount(x.Value), new KeyValuePair<string, object?>("server", x.Key))).ToList();
			}

			List<Measurement<long>> GetLastPollTimeMeasurements()
			{
				Dictionary<string, long> lastPollTimes = new Dictionary<string, long>(StringComparer.OrdinalIgnoreCase);
				foreach (PerforceMetrics instance in GetInstances())
				{
					instance.AddLastPollTimes(lastPollTimes);
				}
				return lastPollTimes.Select(x => new Measurement<long>(x.Value, new KeyValuePair<string, object?>("cluster", x.Key))).ToList();
			}
		}

		// GetValue may run its factory more than once under a race and keep one result. Creating instruments registers them on
		// the meter for good, so the factory only creates a Lazy, and the instruments are created by the Lazy which is kept.
		static readonly ConditionalWeakTable<Meter, Lazy<Instruments>> s_instruments = new ConditionalWeakTable<Meter, Lazy<Instruments>>();

		readonly Instruments _instruments;
		readonly Lock _lockObject = new Lock();
		readonly Dictionary<string, int> _connectionsInUse = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
		readonly ConcurrentDictionary<string, long> _lastClusterPollTimes = new ConcurrentDictionary<string, long>(StringComparer.OrdinalIgnoreCase);
		readonly Func<IEnumerable<KeyValuePair<string, int>>> _getIdleConnections;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="meter">Meter to create instruments on</param>
		/// <param name="getIdleConnections">Callback returning the number of idle pooled connections per server</param>
		public PerforceMetrics(Meter meter, Func<IEnumerable<KeyValuePair<string, int>>> getIdleConnections)
		{
			_instruments = s_instruments.GetValue(meter, x => new Lazy<Instruments>(() => new Instruments(x))).Value;
			_getIdleConnections = getIdleConnections;
			_instruments.Add(this);
		}

		/// <summary>
		/// Removes this instance from the shared gauges, so the meter no longer references it or its connection pool. Commands
		/// and commits are still recorded. The instruments stay registered on the meter.
		/// </summary>
		public void Dispose()
			=> _instruments.Remove(this);

		// Adds the connections of this instance to the totals. Servers with connections in use but none idle, or the other way
		// round, are reported as zero for the missing count, so both gauges report the same servers.
		void AddConnectionCounts(Dictionary<string, ConnectionCounts> totals)
		{
			foreach ((string server, int idle) in _getIdleConnections())
			{
				string tag = GetTagValue(server);
				ConnectionCounts total = totals.GetValueOrDefault(tag);
				totals[tag] = total with { Idle = total.Idle + idle };
			}

			lock (_lockObject)
			{
				foreach ((string server, int inUse) in _connectionsInUse)
				{
					ConnectionCounts total = totals.GetValueOrDefault(server);
					totals[server] = total with { InUse = total.InUse + inUse };
				}
			}
		}

		// Adds the poll times of this instance, keeping the latest poll of each cluster
		void AddLastPollTimes(Dictionary<string, long> lastPollTimes)
		{
			foreach ((string clusterName, long pollTime) in _lastClusterPollTimes)
			{
				lastPollTimes[clusterName] = Math.Max(lastPollTimes.GetValueOrDefault(clusterName), pollTime);
			}
		}

		static string GetTagValue(string? value)
			=> String.IsNullOrEmpty(value) ? OtherTagValue : value;

		/// <summary>
		/// Gets the tag identifying a server in metrics
		/// </summary>
		/// <param name="serverAndPort">Configured address of the server, before DNS resolution (see <see cref="OtherTagValue"/>)</param>
		public static KeyValuePair<string, object?> GetServerTag(string? serverAndPort)
			=> new KeyValuePair<string, object?>("server", GetTagValue(serverAndPort));

		/// <summary>
		/// Wraps a connection so that every command issued through it is recorded
		/// </summary>
		/// <param name="connection">Connection to wrap</param>
		/// <param name="serverTag">Tag identifying the server, from <see cref="GetServerTag"/></param>
		public IPerforceConnection Instrument(IPerforceConnection connection, KeyValuePair<string, object?> serverTag)
			=> new InstrumentedConnection(this, connection, serverTag);

		/// <summary>
		/// Opens a connection and wraps it so that every command issued through it is recorded. Opening the connection is
		/// recorded as a <see cref="ConnectCommand"/> command: the native client connects here and throws if the server
		/// cannot be reached, so during an outage no command would otherwise be recorded. The process-based client, used
		/// where the native client is not supported, connects for each command instead: its connect always succeeds, and a
		/// server it cannot reach fails the command.
		/// </summary>
		/// <param name="serverAndPort">Configured address of the server being connected to, before DNS resolution. The connection may be to an address resolved from it.</param>
		/// <param name="connect">Opens the connection</param>
		public async Task<IPerforceConnection> ConnectAsync(string? serverAndPort, Func<Task<IPerforceConnection>> connect)
		{
			KeyValuePair<string, object?> serverTag = GetServerTag(serverAndPort);
			long startTimestamp = Stopwatch.GetTimestamp();

			IPerforceConnection connection;
			try
			{
				connection = await connect();
			}
			catch (Exception ex)
			{
				RecordCommand(ConnectCommand, serverTag, startTimestamp, GetExceptionOutcome(ex));
				throw;
			}

			RecordCommand(ConnectCommand, serverTag, startTimestamp, "success");
			return Instrument(connection, serverTag);
		}

		/// <summary>
		/// Records a connection which was not opened because the load balancer found no healthy server in the cluster. No connect
		/// is recorded for it, since none is attempted.
		/// </summary>
		/// <param name="clusterName">Cluster with no healthy server</param>
		public void ClusterUnavailable(string clusterName)
		{
			TagList tags = new TagList
			{
				{ "cluster", clusterName }
			};
			_instruments.ClusterUnavailable.Add(1, tags);
		}

		/// <summary>
		/// Records a connection being checked out of the pool
		/// </summary>
		public void ConnectionCheckedOut(KeyValuePair<string, object?> serverTag)
		{
			string server = (string)serverTag.Value!;
			lock (_lockObject)
			{
				_connectionsInUse[server] = _connectionsInUse.GetValueOrDefault(server) + 1;
			}
		}

		/// <summary>
		/// Records a connection being returned to the pool. A server is tracked only while it has connections in use, so a
		/// server which is no longer connected to (eg. removed from the configuration) stops being reported.
		/// </summary>
		public void ConnectionReturned(KeyValuePair<string, object?> serverTag)
		{
			string server = (string)serverTag.Value!;
			lock (_lockObject)
			{
				int inUse = _connectionsInUse.GetValueOrDefault(server) - 1;
				if (inUse > 0)
				{
					_connectionsInUse[server] = inUse;
				}
				else
				{
					_connectionsInUse.Remove(server);
				}
			}
		}

		/// <summary>
		/// Runs a command and wraps its output so that the command's duration and outcome are recorded once the output is disposed
		/// </summary>
		public IPerforceOutput RunCommand(string command, KeyValuePair<string, object?> serverTag, Func<IPerforceOutput> runCommand)
		{
			string commandTag = GetTagValue(command);
			long startTimestamp = Stopwatch.GetTimestamp();
			try
			{
				return new InstrumentedOutput(this, runCommand(), commandTag, serverTag, startTimestamp);
			}
			catch (Exception ex)
			{
				RecordCommand(commandTag, serverTag, startTimestamp, GetExceptionOutcome(ex));
				throw;
			}
		}

		static string GetExceptionOutcome(Exception ex)
			=> (ex is OperationCanceledException) ? "cancelled" : "failure";

		void RecordCommand(string commandTag, KeyValuePair<string, object?> serverTag, long startTimestamp, string outcome)
		{
			TagList tags = new TagList
			{
				{ "command", commandTag },
				serverTag,
				{ "outcome", outcome }
			};
			_instruments.CommandDuration.Record(Stopwatch.GetElapsedTime(startTimestamp).TotalSeconds, tags);

			string? errorType = outcome switch
			{
				"error" => "server_error",
				"failure" => "exception",
				_ => null
			};
			if (errorType != null)
			{
				TagList errorTags = new TagList
				{
					{ "command", commandTag },
					serverTag,
					{ "error_type", errorType }
				};
				_instruments.CommandErrors.Add(1, errorTags);
			}
		}

		/// <summary>
		/// Checks whether a buffer of command output contains a complete error record with failed or fatal severity.
		/// Perforce reports command errors (and warnings) as records in the command output rather than by failing the
		/// command; warnings (eg. "no such file") are expected results and are ignored.
		///
		/// The buffer is walked record by record from its start (callers discard whole records, so it always starts at a
		/// record boundary), skipping each field by its encoded length, so record-like bytes inside a value (eg. file
		/// content returned by print) are never mistaken for a record. An incomplete trailing record is checked again after
		/// the next read. Text before the first record is skipped: the process-based client writes the password prompt of
		/// 'p4 login' there, and the caller only discards it once the whole output has been read. Output which is not
		/// marshalled records, or is malformed, is treated as containing no error: this check must never fail a command.
		/// </summary>
		internal static bool ContainsFailedErrorRecord(ReadOnlyMemory<byte> data)
		{
			try
			{
				ReadOnlySpan<byte> span = data.Span;
				int pos = span.IndexOf((byte)'{');
				if (pos < 0)
				{
					return false;
				}
				while (pos < span.Length && span[pos] == '{')
				{
					if (!TryScanRecord(span, ref pos, out bool isError, out int severity))
					{
						return false;
					}
					if (isError && severity >= (int)PerforceSeverityCode.Failed)
					{
						return true;
					}
				}
				return false;
			}
			catch (Exception)
			{
				return false;
			}
		}

		// Scans one marshalled record starting at pos ('{', then key/value pairs, then '0'). Returns false if the record is incomplete.
		static bool TryScanRecord(ReadOnlySpan<byte> span, ref int pos, out bool isError, out int severity)
		{
			isError = false;
			severity = 0;

			int p = pos + 1;
			for (; ; )
			{
				if (p >= span.Length)
				{
					return false;
				}

				byte keyType = span[p++];
				if (keyType == '0')
				{
					pos = p;
					return true;
				}
				if (keyType != 's')
				{
					throw new FormatException($"Unexpected marshalled key type {keyType}");
				}
				if (!TryReadMarshalledString(span, ref p, out ReadOnlySpan<byte> key) || p >= span.Length)
				{
					return false;
				}

				byte valueType = span[p++];
				if (valueType == 's')
				{
					if (!TryReadMarshalledString(span, ref p, out ReadOnlySpan<byte> value))
					{
						return false;
					}
					if (key.SequenceEqual("code"u8))
					{
						isError = value.SequenceEqual("error"u8);
					}
					else if (key.SequenceEqual("severity"u8))
					{
						// An unparsable severity is left as zero, so the record does not count as a failure
						_ = Utf8Parser.TryParse(value, out severity, out _);
					}
				}
				else if (valueType == 'i')
				{
					if (p + 4 > span.Length)
					{
						return false;
					}
					int value = BinaryPrimitives.ReadInt32LittleEndian(span.Slice(p, 4));
					p += 4;
					if (key.SequenceEqual("severity"u8))
					{
						severity = value;
					}
				}
				else
				{
					throw new FormatException($"Unexpected marshalled value type {valueType}");
				}
			}
		}

		// Reads a length-prefixed string. Returns false if the string is incomplete; throws if the length is invalid.
		static bool TryReadMarshalledString(ReadOnlySpan<byte> span, ref int p, out ReadOnlySpan<byte> value)
		{
			value = default;
			if (p + 4 > span.Length)
			{
				return false;
			}

			int length = BinaryPrimitives.ReadInt32LittleEndian(span.Slice(p, 4));
			if (length < 0)
			{
				throw new FormatException($"Invalid marshalled string length {length}");
			}
			if ((long)p + 4 + length > span.Length)
			{
				return false;
			}

			value = span.Slice(p + 4, length);
			p += 4 + length;
			return true;
		}

		/// <summary>
		/// Records a newly submitted commit being added to the commit cache
		/// </summary>
		/// <param name="clusterName">Cluster containing the commit</param>
		/// <param name="streamId">Stream the commit was added to</param>
		/// <param name="delay">Time between the change being submitted and it being added to the cache</param>
		public void CommitIngested(string clusterName, StreamId streamId, TimeSpan delay)
		{
			TagList tags = new TagList
			{
				{ "cluster", clusterName },
				{ "stream", streamId.ToString() }
			};
			_instruments.CommitsIngested.Add(1, tags);
			_instruments.CommitIngestDelay.Record(Math.Max(delay.TotalSeconds, 0.0), tags);
		}

		/// <summary>
		/// Records a newly submitted change which could not be described, so could not be added to the commit cache for any stream.
		/// The cache does not retry it.
		/// </summary>
		/// <param name="clusterName">Cluster containing the change</param>
		public void CommitDescribeFailed(string clusterName)
		{
			TagList tags = new TagList
			{
				{ "cluster", clusterName },
				{ "reason", "describe_failed" }
			};
			_instruments.CommitsSkipped.Add(1, tags);
		}

		/// <summary>
		/// Records a newly submitted change which could not be added to the commit cache for a stream. The cache does not retry it.
		/// </summary>
		/// <param name="clusterName">Cluster containing the change</param>
		/// <param name="streamId">Stream the change could not be added to</param>
		public void CommitFailed(string clusterName, StreamId streamId)
		{
			TagList tags = new TagList
			{
				{ "cluster", clusterName },
				{ "reason", "commit_failed" },
				{ "stream", streamId.ToString() }
			};
			_instruments.CommitsSkipped.Add(1, tags);
		}

		/// <summary>
		/// Records a reset of the commit cache for a cluster, because more changes were submitted since the previous poll than one
		/// poll fetches. The changes older than the fetched ones are not added to the cache as they are submitted.
		/// </summary>
		/// <param name="clusterName">Cluster whose cache was reset</param>
		public void CacheReset(string clusterName)
		{
			TagList tags = new TagList
			{
				{ "cluster", clusterName }
			};
			_instruments.CacheResets.Add(1, tags);
		}

		/// <summary>
		/// Records a completed poll of the commit cache for a cluster
		/// </summary>
		public void ClusterPolled(string clusterName, DateTime utcNow)
		{
			_lastClusterPollTimes[clusterName] = new DateTimeOffset(utcNow, TimeSpan.Zero).ToUnixTimeSeconds();
		}

		/// <summary>
		/// Stops reporting the poll time of clusters which this instance no longer polls, so that they do not look like a stalled poll
		/// </summary>
		/// <param name="clusterNames">Clusters which this instance still polls, or still tries to poll</param>
		public void RetainClusters(IEnumerable<string> clusterNames)
		{
			HashSet<string> retainedClusterNames = new HashSet<string>(clusterNames, StringComparer.OrdinalIgnoreCase);
			foreach (string clusterName in _lastClusterPollTimes.Keys)
			{
				if (!retainedClusterNames.Contains(clusterName))
				{
					_lastClusterPollTimes.TryRemove(clusterName, out _);
				}
			}
		}

		/// <summary>
		/// Connection which records every command issued through it
		/// </summary>
		sealed class InstrumentedConnection : IPerforceConnection
		{
			readonly PerforceMetrics _metrics;
			readonly IPerforceConnection _inner;
			readonly KeyValuePair<string, object?> _serverTag;

			public IPerforceSettings Settings => _inner.Settings;
			public ILogger Logger => _inner.Logger;
			public Tracer Tracer => _inner.Tracer;

			public InstrumentedConnection(PerforceMetrics metrics, IPerforceConnection inner, KeyValuePair<string, object?> serverTag)
			{
				_metrics = metrics;
				_inner = inner;
				_serverTag = serverTag;
			}

			public IPerforceOutput Command(string command, IReadOnlyList<string> arguments, IReadOnlyList<string>? fileArguments, byte[]? inputData, string? promptResponse, bool interceptIo)
				=> _metrics.RunCommand(command, _serverTag, () => _inner.Command(command, arguments, fileArguments, inputData, promptResponse, interceptIo));

			public PerforceRecord CreateRecord(List<KeyValuePair<string, object>> fields)
				=> _inner.CreateRecord(fields);

			public void Dispose()
				=> _inner.Dispose();
		}

		/// <summary>
		/// Wraps the output of a command, recording the command's duration and outcome once it is disposed
		/// </summary>
		sealed class InstrumentedOutput : IPerforceOutput
		{
			readonly PerforceMetrics _metrics;
			readonly IPerforceOutput _inner;
			readonly string _commandTag;
			readonly KeyValuePair<string, object?> _serverTag;
			readonly long _startTimestamp;
			string _outcome = "success";
			bool _endOfOutput;
			bool _disposed;

			public ReadOnlyMemory<byte> Data => _inner.Data;

			public InstrumentedOutput(PerforceMetrics metrics, IPerforceOutput inner, string commandTag, KeyValuePair<string, object?> serverTag, long startTimestamp)
			{
				_metrics = metrics;
				_inner = inner;
				_commandTag = commandTag;
				_serverTag = serverTag;
				_startTimestamp = startTimestamp;
			}

			public async Task<bool> ReadAsync(CancellationToken token)
			{
				bool result;
				try
				{
					result = await _inner.ReadAsync(token);
				}
				catch (Exception ex)
				{
					// An error found by an earlier read stands, so that a later cancellation does not hide it
					if (_outcome == "success")
					{
						_outcome = GetExceptionOutcome(ex);
					}
					throw;
				}
				if (!result)
				{
					_endOfOutput = true;
				}

				// Check the available data for error records. Callers parse and discard complete records after each
				// read, so the buffer is mostly new data; an incomplete record is checked again after the next read.
				if (_outcome == "success")
				{
					ReadOnlyMemory<byte> data = _inner.Data;
					if (StartsWithConnectionError(data.Span))
					{
						// The caller turns this text into an exception once the read has returned, so it is never thrown through here
						_outcome = "failure";
					}
					else if (ContainsFailedErrorRecord(data))
					{
						_outcome = "error";
					}
				}
				return result;
			}

			public void Discard(int numBytes) => _inner.Discard(numBytes);

			public async ValueTask DisposeAsync()
			{
				// Disposing the inner output again would release its buffers twice
				if (_disposed)
				{
					return;
				}
				_disposed = true;

				// Data left once the whole output has been read is not a complete record (eg. the output was cut short): callers
				// discard each complete record, and the record readers throw for the rest after the read has returned, so the
				// exception is never thrown through here. Check before disposing the inner output, which releases its buffer.
				if (_outcome == "success" && _endOfOutput && _inner.Data.Length > 0)
				{
					_outcome = "failure";
				}

				try
				{
					await _inner.DisposeAsync();
				}
				catch (Exception ex)
				{
					if (_outcome == "success")
					{
						_outcome = GetExceptionOutcome(ex);
					}
					throw;
				}
				finally
				{
					_metrics.RecordCommand(_commandTag, _serverTag, _startTimestamp, _outcome);
				}
			}
		}
	}
}
