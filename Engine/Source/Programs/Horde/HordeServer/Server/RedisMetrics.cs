// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Net;
using System.Runtime.CompilerServices;
using System.Threading;
using StackExchange.Redis;

namespace HordeServer.Server
{
	/// <summary>
	/// OpenTelemetry instruments for the health of the Redis connection pool. Per-command timings come from
	/// the Redis trace instrumentation; these metrics cover connection state and errors, which is what alerts need.
	/// </summary>
	public sealed class RedisMetrics : IDisposable
	{
		/// <summary>
		/// Metric tag value used for error replies which do not start with a standard Redis error prefix, and for events without an endpoint
		/// </summary>
		public const string OtherTagValue = "other";

		// Standard Redis error prefixes. Only these are used as tag values, so the error tag stays bounded whatever the replies contain
		// (eg. errors raised by scripts). Redis error prefixes are upper case by convention, so the match is case-sensitive.
		static readonly HashSet<string> s_errorPrefixes = new HashSet<string>(StringComparer.Ordinal)
		{
			"ERR", "WRONGTYPE", "OOM", "READONLY", "MISCONF", "LOADING", "NOAUTH", "NOPERM", "WRONGPASS", "BUSY", "BUSYGROUP", "BUSYKEY",
			"NOSCRIPT", "NOGROUP", "EXECABORT", "CROSSSLOT", "CLUSTERDOWN", "TRYAGAIN", "MASTERDOWN", "NOREPLICAS", "UNBLOCKED"
		};

		/// <summary>
		/// Instruments registered on a meter. Instruments cannot be removed from a meter, so they are created once per meter
		/// and shared by every <see cref="RedisMetrics"/> created for it. The gauges report the sum over the live instances only.
		/// </summary>
		sealed class Instruments
		{
			public readonly Counter<long> ConnectionEvents;
			public readonly Counter<long> ErrorReplies;
			readonly Lock _lockObject = new Lock();
			readonly List<RedisMetrics> _instances = new List<RedisMetrics>();

			public Instruments(Meter meter)
			{
				ConnectionEvents = meter.CreateCounter<long>("horde.redis.connection.events", description: "Number of Redis connection events, by event, server, connection type and failure type. The events are failed (a physical connection was lost or could not be made; pub/sub failures have connection type Subscription), restored (a physical connection was re-established; failure type None) and internal_error (an error inside the Redis client; failure type InternalFailure, and the same failure may also be counted as failed with failure type InternalFailure). One outage is counted once per pooled multiplexer, server and connection type, and the pool creates between 1 and 20 multiplexers per process as needed, so alert on any increase rather than on a count. Error replies to commands are counted by horde.redis.error_replies.");

				// The Redis trace instrumentation does not set an error status on the spans of commands which get an error reply, so they are counted here
				ErrorReplies = meter.CreateCounter<long>("horde.redis.error_replies", description: "Number of error replies from Redis to commands, by server and error. The error tag is the first word of the reply if it is a standard Redis error prefix (eg. ERR, WRONGTYPE, OOM, READONLY, NOSCRIPT, BUSYGROUP), and other otherwise. Some error replies are expected by the code which sends the command, such as BUSYGROUP when creating a consumer group which already exists, so alerts can exclude them by tag.");

				meter.CreateObservableGauge("horde.redis.connections", GetConnectionCounts, description: "Number of pooled Redis connection multiplexers, by state. A multiplexer is connected if its interactive connection to any server is up, so this does not show a single server being down, and it ignores the pub/sub connection: pub/sub failures are counted by horde.redis.connection.events with event failed and connection type Subscription.");
				meter.CreateObservableGauge("horde.redis.operations.outstanding", GetOutstandingOperations, description: "Number of Redis commands sent on a connected socket and awaiting a reply, summed over all pooled multiplexers. Commands which have not been sent are not included, so this reads 0 while disconnected, however many commands are waiting for the connection.");
			}

			public int InstanceCount
			{
				get
				{
					lock (_lockObject)
					{
						return _instances.Count;
					}
				}
			}

			public void Add(RedisMetrics instance)
			{
				lock (_lockObject)
				{
					_instances.Add(instance);
				}
			}

			public void Remove(RedisMetrics instance)
			{
				lock (_lockObject)
				{
					_instances.Remove(instance);
				}
			}

			IConnectionMultiplexer[] GetConnections()
			{
				lock (_lockObject)
				{
					return _instances.SelectMany(x => x.GetConnections()).ToArray();
				}
			}

			IEnumerable<Measurement<int>> GetConnectionCounts()
			{
				IConnectionMultiplexer[] connections = GetConnections();
				int numConnected = connections.Count(x => x.IsConnected);
				yield return new Measurement<int>(numConnected, new KeyValuePair<string, object?>("state", "connected"));
				yield return new Measurement<int>(connections.Length - numConnected, new KeyValuePair<string, object?>("state", "disconnected"));
			}

			long GetOutstandingOperations()
			{
				// TotalOutstanding sums the counters of every connection type, but StackExchange.Redis 2.8 only sets the count of commands
				// sent and awaiting a reply: commands waiting to be sent, including those held while disconnected, are not counted
				long total = 0;
				foreach (IConnectionMultiplexer connection in GetConnections())
				{
					total += connection.GetCounters().TotalOutstanding;
				}
				return total;
			}
		}

		// GetValue may run its factory more than once under a race and keep one result. Creating instruments registers them on
		// the meter for good, so the factory only creates a Lazy, and the instruments are created by the Lazy which is kept.
		static readonly ConditionalWeakTable<Meter, Lazy<Instruments>> s_instruments = new ConditionalWeakTable<Meter, Lazy<Instruments>>();

		readonly Instruments _instruments;
		readonly Lock _lockObject = new Lock();
		readonly List<IConnectionMultiplexer> _connections = new List<IConnectionMultiplexer>();
		readonly List<Action> _unsubscribeActions = new List<Action>();
		bool _disposed;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="meter">Meter to create instruments on</param>
		public RedisMetrics(Meter meter)
		{
			_instruments = s_instruments.GetValue(meter, x => new Lazy<Instruments>(() => new Instruments(x))).Value;
			_instruments.Add(this);
		}

		/// <summary>
		/// Starts tracking a connection; called once for each connection created by the pool. Ignored once this instance is disposed.
		/// </summary>
		public void AddConnection(IConnectionMultiplexer connection)
		{
			// Internal errors carry no failure type, so they are tagged with the type the client uses when it reports them as a connection failure
			EventHandler<ConnectionFailedEventArgs> onFailed = (sender, args) => OnConnectionEvent("failed", args.EndPoint, args.ConnectionType, args.FailureType);
			EventHandler<ConnectionFailedEventArgs> onRestored = (sender, args) => OnConnectionEvent("restored", args.EndPoint, args.ConnectionType, args.FailureType);
			EventHandler<InternalErrorEventArgs> onInternalError = (sender, args) => OnConnectionEvent("internal_error", args.EndPoint, args.ConnectionType, ConnectionFailureType.InternalFailure);
			EventHandler<RedisErrorEventArgs> onErrorMessage = (sender, args) => OnErrorReply(args.EndPoint, args.Message);

			lock (_lockObject)
			{
				if (_disposed)
				{
					return;
				}

				connection.ConnectionFailed += onFailed;
				connection.ConnectionRestored += onRestored;
				connection.InternalError += onInternalError;
				connection.ErrorMessage += onErrorMessage;

				_connections.Add(connection);
				_unsubscribeActions.Add(() =>
				{
					connection.ConnectionFailed -= onFailed;
					connection.ConnectionRestored -= onRestored;
					connection.InternalError -= onInternalError;
					connection.ErrorMessage -= onErrorMessage;
				});
			}
		}

		void OnConnectionEvent(string eventName, EndPoint? endPoint, ConnectionType connectionType, ConnectionFailureType failureType)
		{
			// An event may already be in flight when the handlers are detached by Dispose
			if (Volatile.Read(ref _disposed))
			{
				return;
			}

			TagList tags = new TagList
			{
				{ "event", eventName },
				{ "server", GetServerTagValue(endPoint) },
				{ "connection_type", connectionType.ToString() },
				{ "failure_type", failureType.ToString() }
			};
			_instruments.ConnectionEvents.Add(1, tags);
		}

		void OnErrorReply(EndPoint? endPoint, string? message)
		{
			// As for connection events, an error reply may already be in flight when the handlers are detached by Dispose
			if (Volatile.Read(ref _disposed))
			{
				return;
			}

			TagList tags = new TagList
			{
				{ "server", GetServerTagValue(endPoint) },
				{ "error", GetErrorTagValue(message) }
			};
			_instruments.ErrorReplies.Add(1, tags);
		}

		static string GetServerTagValue(EndPoint? endPoint)
		{
			// DnsEndPoint.ToString() prefixes the address family ("Unspecified/host:port"), so use the client's own format, which is
			// host:port as in the connection string. It returns an empty string for a null endpoint.
			string server = EndPointCollection.ToString(endPoint);
			return (server.Length == 0) ? OtherTagValue : server;
		}

		static string GetErrorTagValue(string? message)
		{
			if (String.IsNullOrEmpty(message))
			{
				return OtherTagValue;
			}

			int spaceIdx = message.IndexOf(' ', StringComparison.Ordinal);
			string prefix = (spaceIdx < 0) ? message : message[..spaceIdx];
			return s_errorPrefixes.Contains(prefix) ? prefix : OtherTagValue;
		}

		/// <summary>
		/// Stops tracking all connections, detaches the event handlers and removes this instance from the shared gauges, so it no longer
		/// references its connections. StackExchange.Redis raises events on the thread pool from a copy of the handlers, so an event
		/// raised just before this call may still be counted just after it returns. The instruments stay registered on the meter.
		/// </summary>
		public void Dispose()
		{
			lock (_lockObject)
			{
				if (_disposed)
				{
					return;
				}
				Volatile.Write(ref _disposed, true);
				foreach (Action unsubscribe in _unsubscribeActions)
				{
					unsubscribe();
				}
				_unsubscribeActions.Clear();
				_connections.Clear();
			}

			_instruments.Remove(this);
		}

		/// <summary>
		/// Gets the connections tracked by this instance. Internal for tests, which check that a disposed instance holds none.
		/// </summary>
		internal IConnectionMultiplexer[] GetConnections()
		{
			lock (_lockObject)
			{
				return _connections.ToArray();
			}
		}

		/// <summary>
		/// Gets the number of live instances sharing the instruments on a meter. Internal for tests, which check that a disposed instance
		/// is removed: clearing its connections alone would hide it from the gauges while the shared instruments still referenced it.
		/// </summary>
		internal static int GetInstanceCount(Meter meter)
			=> s_instruments.TryGetValue(meter, out Lazy<Instruments>? instruments) ? instruments.Value.InstanceCount : 0;
	}
}
