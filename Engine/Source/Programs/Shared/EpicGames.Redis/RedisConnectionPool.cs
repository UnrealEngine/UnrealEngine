// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Threading;
using Microsoft.Extensions.Logging;
using StackExchange.Redis;

namespace EpicGames.Redis
{
	/// <summary>
	/// A connection pool for Redis client
	///
	/// Wraps multiple ConnectionMultiplexers as lazy values and initializes them as needed.
	/// If full, the least loaded connection will be picked.
	/// </summary>
	public sealed class RedisConnectionPool : IDisposable
	{
		private readonly Lazy<IConnectionMultiplexer>[] _connections;
		private readonly int _defaultDatabaseIndex;
		private readonly Lock _lockObject = new();
		private readonly List<IConnectionMultiplexer> _createdConnections = [];
		private readonly List<Action<IConnectionMultiplexer>> _connectionCallbacks = [];
		private readonly ILogger? _logger;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="poolSize">Size of the pool (i.e max number of connections)</param>
		/// <param name="redisConfString">Configuration string for Redis</param>
		/// <param name="defaultDatabaseIndex">The Redis database index to use. Use -1 for the default one</param>
		/// <param name="logger">Logger for exceptions thrown by connection callbacks. If null, they are written to <see cref="Trace"/>.</param>
		public RedisConnectionPool(int poolSize, string redisConfString, int defaultDatabaseIndex = -1, ILogger? logger = null)
		{
			_defaultDatabaseIndex = defaultDatabaseIndex;
			_logger = logger;
			_connections = new Lazy<IConnectionMultiplexer>[poolSize];
			for (int i = 0; i < poolSize; i++)
			{
				static void ConfigureOptions(ConfigurationOptions options)
				{
					if (Debugger.IsAttached)
					{
						options.SyncTimeout = 1_000_000;
					}
				}

				_connections[i] = new Lazy<IConnectionMultiplexer>(() => OnConnectionCreated(ConnectionMultiplexer.Connect(redisConfString, ConfigureOptions)));
			}
		}

		IConnectionMultiplexer OnConnectionCreated(IConnectionMultiplexer connection)
		{
			lock (_lockObject)
			{
				_createdConnections.Add(connection);

				// Iterate over a copy: the lock is reentrant, so a callback may call AddConnectionCallback, and modifying the
				// list mid-enumeration would throw outside InvokeCallback's handler. A callback added that way has already
				// been invoked for this connection by AddConnectionCallback, so skipping it here keeps each pair invoked once.
				foreach (Action<IConnectionMultiplexer> callback in _connectionCallbacks.ToArray())
				{
					InvokeCallback(callback, connection);
				}
			}
			return connection;
		}

		// Callbacks run inside the Lazy factory for a pool slot. An exception escaping from here would be cached by the
		// Lazy, failing that slot on every later access and leaking the connection, so failures are logged and ignored.
		void InvokeCallback(Action<IConnectionMultiplexer> callback, IConnectionMultiplexer connection)
		{
			try
			{
				callback(connection);
			}
			catch (Exception ex)
			{
				if (_logger != null)
				{
					_logger.LogError(ex, "Exception in Redis connection callback: {Message}", ex.Message);
				}
				else
				{
					// Without a logger, still leave a trace so a broken callback (eg. instrumentation that never attaches) can be diagnosed
					Trace.TraceError("Exception in Redis connection callback: {0}", ex);
				}
			}
		}

		/// <summary>
		/// Registers a callback which is invoked once for every connection in the pool, including connections which have already been created
		/// </summary>
		/// <param name="callback">Callback to invoke</param>
		public void AddConnectionCallback(Action<IConnectionMultiplexer> callback)
		{
			lock (_lockObject)
			{
				_connectionCallbacks.Add(callback);

				// Iterate over a copy, for the same reentrancy reason as in OnConnectionCreated
				foreach (IConnectionMultiplexer connection in _createdConnections.ToArray())
				{
					InvokeCallback(callback, connection);
				}
			}
		}

		/// <inheritdoc/>
		public void Dispose()
		{
			for (int idx = 0; idx < _connections.Length; idx++)
			{
				if (_connections[idx].IsValueCreated)
				{
					_connections[idx].Value.Dispose();
				}
			}
		}

		/// <summary>
		/// Get a connection from the pool
		///
		/// It will pick the least loaded connection or create a new one (if pool size allows)
		/// </summary>
		/// <returns>A Redis database connection</returns>
		public IConnectionMultiplexer GetConnection()
		{
			long existingConnectionLoad = 0;
			IConnectionMultiplexer? existingConnection = null;
			Lazy<IConnectionMultiplexer>? newConnection = null;

			// Find the least loaded connection
			foreach (Lazy<IConnectionMultiplexer> connection in _connections)
			{
				if (connection.IsValueCreated)
				{
					ServerCounters counters = connection.Value.GetCounters();
					if (existingConnection == null || counters.TotalOutstanding < existingConnectionLoad)
					{
						existingConnection = connection.Value;
						existingConnectionLoad = counters.TotalOutstanding;
					}
				}
				else
				{
					newConnection ??= connection;
				}
			}

			// Check if we should try to create a new connection
			if (existingConnection == null || existingConnectionLoad >= 10)
			{
				if (newConnection != null)
				{
					return newConnection.Value;
				}
			}

			// Otherwise return the best connection we already have
			Debug.Assert(existingConnection != null);
			return existingConnection;
		}

		/// <summary>
		/// Shortcut to getting a IDatabase
		/// </summary>
		/// <returns>A Redis database</returns>
		public IDatabase GetDatabase()
		{
			return GetConnection().GetDatabase(_defaultDatabaseIndex);
		}
	}
}