// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Net;
using System.Runtime.ExceptionServices;
using System.Runtime.InteropServices;
using HordeServer.Server;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Mvc;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using MongoDB.Driver;
using StackExchange.Redis;

namespace HordeServer.Tests
{
	// Stub for fulfilling IOptions interface during testing
	public sealed class TestOptions<T> : IOptions<T> where T : class
	{
		public TestOptions(T options) => Value = options;
		public T Value { get; }
	}

	// Stub for fulfilling IOptionsMonitor interface during testing
	public sealed class TestOptionsMonitor<T> : IOptionsMonitor<T>
		where T : class, new()
	{
		sealed class Disposable : IDisposable
		{
			public void Dispose() { }
		}

		public TestOptionsMonitor(T currentValue)
		{
			CurrentValue = currentValue;
		}

		public T Get(string? name)
		{
			return CurrentValue;
		}

		public IDisposable OnChange(Action<T, string> listener)
		{
			return new Disposable();
		}

		public T CurrentValue { get; }
	}

	public sealed class MongoInstance : IDisposable
	{
		public string DatabaseName { get; }
		public string ConnectionString { get; }
		MongoClient Client { get; }

		private static readonly object s_lockObject = new object();
		private static MongoDbRunnerLocal? s_mongoDbRunner;
		private static int s_nextDatabaseIndex = 1;
		public const string MongoDbDatabaseNamePrefix = "HordeServerTest_";
		private static readonly string s_processDatabaseNamePrefix = $"{MongoDbDatabaseNamePrefix}{Guid.NewGuid().ToString("N", null)[..20]}_";

		public MongoInstance()
		{
			int databaseIndex;
			lock (s_lockObject)
			{
				if (s_mongoDbRunner == null)
				{
					// One-time setup per test run to avoid overhead of starting the external MongoDB process
					Startup.ConfigureMongoDbClient();
					s_mongoDbRunner = new MongoDbRunnerLocal();
					s_mongoDbRunner.Start();
				}
				databaseIndex = s_nextDatabaseIndex++;
			}

			DatabaseName = $"{s_processDatabaseNamePrefix}{databaseIndex}";
			ConnectionString = $"{s_mongoDbRunner.GetConnectionString()}/{DatabaseName}";
			Client = new MongoClient(MongoClientSettings.FromConnectionString(ConnectionString));
		}

		public void Dispose()
		{

			IMongoClient strictClient = Client.WithWriteConcern(new WriteConcern(journal: true));

			for (int i = 0; i < 5; i++)
			{
				strictClient.DropDatabase(DatabaseName);
				List<string> dbNames = strictClient.ListDatabaseNames().ToList();
				if (!dbNames.Contains(DatabaseName))
				{
					return;
				}
				Thread.Sleep(300);
			}

			throw new Exception($"Unable to drop MongoDB database {DatabaseName}");
		}

		public static void FullDispose()
		{
			lock (s_lockObject)
			{
				s_mongoDbRunner?.Dispose();
				s_mongoDbRunner = null;
			}
		}
	}

	public sealed class RedisInstance : IDisposable
	{
		static readonly object s_lockObject = new object();

		private const int FirstDatabaseNumber = 1000;
		private const int DatabaseRangeCount = 10;
		private const int DatabasesPerRange = 100;
		private static readonly BlockingCollection<int> s_availableRedisDbs = new ();
		// Retain the exclusive file handle for the lifetime of the test process.
		private static readonly FileStream s_databaseRangeLease = CheckoutDatabaseRange();
		private static string? s_redisConnectionString;
		private static RedisProcess? s_redisProcess;

		public string ConnectionString { get; }
		public int DatabaseNumber { get; }

		private const bool UseExistingRedisInstance = true;
		private const int RedisPort = 6379;
		private int _disposed;

		// The thread pool minimum of Epic's production servers (ServerSettings.GlobalThreadPoolMinSize)
		private const int ThreadPoolMinSize = 200;

		static RedisInstance()
		{
			// Startup raises the thread pool minimum of a server to avoid Redis timeouts during bursts of traffic, but tests don't
			// run Startup. With the default minimum (one thread per CPU), the thread pool adds threads slowly once they are all busy,
			// so a burst of Redis calls that blocked thread-pool threads stalled the test process until every Redis call in it timed out.
			ThreadPool.GetMinThreads(out int workerThreads, out int completionPortThreads);
			ThreadPool.SetMinThreads(Math.Max(workerThreads, ThreadPoolMinSize), Math.Max(completionPortThreads, ThreadPoolMinSize));
		}

		private static FileStream CheckoutDatabaseRange()
		{
			DateTime deadline = DateTime.UtcNow + TimeSpan.FromMinutes(1);
			do
			{
				for (int rangeIdx = 0; rangeIdx < DatabaseRangeCount; rangeIdx++)
				{
					string leaseFile = Path.Combine(Path.GetTempPath(), $"horde-redis-test-range-{rangeIdx}.lock");
					try
					{
						FileStream lease = new(leaseFile, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
						int firstDatabase = FirstDatabaseNumber + (rangeIdx * DatabasesPerRange);
						for (int databaseNumber = firstDatabase; databaseNumber < firstDatabase + DatabasesPerRange; databaseNumber++)
						{
							s_availableRedisDbs.Add(databaseNumber);
						}
						return lease;
					}
					catch (IOException)
					{
					}
				}
				Thread.Sleep(100);
			} while (DateTime.UtcNow < deadline);

			throw new TimeoutException("Unable to reserve a process-unique Redis database range within one minute");
		}
		
		public RedisInstance()
		{
			lock (s_lockObject)
			{
				if (s_redisConnectionString == null)
				{
					int port = GetRedisPortInternal();
					s_redisConnectionString = $"127.0.0.1:{port},allowAdmin=true";
				}

				ConnectionString = s_redisConnectionString;
				DatabaseNumber = CheckoutDatabase();
			}
		}

		public void Dispose()
		{
			if (Interlocked.Exchange(ref _disposed, 1) == 0)
			{
				ReturnDatabase(DatabaseNumber);
			}
		}

		public void Quarantine() => Interlocked.Exchange(ref _disposed, 1);
		
		private static int CheckoutDatabase()
		{
			TimeSpan timeout = TimeSpan.FromMinutes(1);
			bool success = s_availableRedisDbs.TryTake(out int databaseNumber, timeout);
			GC.KeepAlive(s_databaseRangeLease);
			if (success)
			{
				return databaseNumber;
			}
        
			throw new TimeoutException($"Failed to checkout database within {timeout}");
		}

		private static void ReturnDatabase(int dbNumber)
		{
			s_availableRedisDbs.Add(dbNumber);
		}

		static int GetRedisPortInternal()
		{
			if (UseExistingRedisInstance && !DatabaseRunner.IsPortAvailable(RedisPort))
			{
				Console.WriteLine("Using existing Redis instance on port {0}", RedisPort);
				return RedisPort;
			}

			if (RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
			{
				s_redisProcess = new RedisProcess(NullLogger.Instance);
				s_redisProcess.Start("");

				return s_redisProcess.Port;
			}

			throw new Exception("Unable to connect to Redis");
		}
	}

	public class DatabaseIntegrationTest : ServiceTest
	{
		private static readonly object s_lockObject = new object();
		private static MongoService? s_globalMongoService;

		private MongoInstance? _mongoInstance;
		private IMongoService? _mongoService;
		private readonly LoggerFactory _loggerFactory = new LoggerFactory();

		private RedisInstance? _redisInstance;
		private RedisService? _redisService;
		private readonly bool _reuseMongoDatabase;
		private int _disposed;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="reuseMongoDatabase">Whether to check out a sanitized pooled database rather than creating and
		/// dropping a fresh one. See <see cref="TestScopedMongoService"/> for the constraints pooled databases impose.</param>
		public DatabaseIntegrationTest(bool reuseMongoDatabase = true)
		{
			_reuseMongoDatabase = reuseMongoDatabase;
		}

		/// <summary>
		/// Explicitly calls a full dispose of the underyling <see cref="MongoInstance"/>.
		/// </summary>
		/// <remarks>This should be invoked in the <see cref="AssemblyCleanupAttribute"/> of test suite's assembly.</remarks>
		public static void Cleanup()
		{
			List<Exception> exceptions = new();
			Try(exceptions, TestScopedMongoService.Cleanup);
			Try(exceptions, MongoInstance.FullDispose);
			ThrowCollected(exceptions, "Multiple failures occurred while cleaning up database integration tests");
		}

		protected override void ConfigureServices(IServiceCollection services)
		{
			base.ConfigureServices(services);

			services.AddSingleton<IMongoService>(GetMongoServiceSingleton());
			services.AddSingleton<IRedisService>(GetRedisServiceSingleton());
		}

		public override async ValueTask DisposeAsync()
		{
			if (Interlocked.Exchange(ref _disposed, 1) != 0)
			{
				return;
			}

			GC.SuppressFinalize(this);
			List<Exception> exceptions = new();

			await TryAsync(exceptions, () => base.DisposeAsync());
			bool servicesDisposedCleanly = exceptions.Count == 0;

			await TryAsync(exceptions, async () =>
			{
				if (!servicesDisposedCleanly && _mongoService is TestScopedMongoService testScopedMongoService)
				{
					testScopedMongoService.Quarantine();
				}
				else if (_mongoService is IAsyncDisposable ad)
				{
					await ad.DisposeAsync();
				}
				else if (_mongoService is IDisposable disposable)
				{
					disposable.Dispose();
				}
			});

			Try(exceptions, () => _mongoInstance?.Dispose());

			int exceptionsBeforeRedisService = exceptions.Count;
			await TryAsync(exceptions, async () =>
			{
				if (_redisService != null)
				{
					await _redisService.DisposeAsync();
				}
			});
			bool redisServiceDisposedCleanly = exceptions.Count == exceptionsBeforeRedisService;

			Try(exceptions, () =>
			{
				if (servicesDisposedCleanly && redisServiceDisposedCleanly)
				{
					_redisInstance?.Dispose();
				}
				else
				{
					_redisInstance?.Quarantine();
				}
			});

			// Disposed directly rather than via Try() so the CA2213 analyzer can see the call
			try
			{
				_loggerFactory.Dispose();
			}
			catch (Exception ex)
			{
				exceptions.Add(ex);
			}

			ThrowCollected(exceptions, "Multiple failures occurred while disposing a database integration test");
		}

		private static void Try(List<Exception> exceptions, Action step)
		{
			try
			{
				step();
			}
			catch (Exception ex)
			{
				exceptions.Add(ex);
			}
		}

		private static async ValueTask TryAsync(List<Exception> exceptions, Func<ValueTask> step)
		{
			try
			{
				await step();
			}
			catch (Exception ex)
			{
				exceptions.Add(ex);
			}
		}

		private static void ThrowCollected(List<Exception> exceptions, string message)
		{
			if (exceptions.Count == 1)
			{
				ExceptionDispatchInfo.Capture(exceptions[0]).Throw();
			}
			if (exceptions.Count > 1)
			{
				throw new AggregateException(message, exceptions);
			}
		}

		public IMongoService GetMongoServiceSingleton()
		{
			lock (s_lockObject)
			{
				if (s_globalMongoService == null)
				{
					_mongoInstance = new MongoInstance();

					ServerSettings ss = new()
					{
						MongoDatabaseName = _mongoInstance.DatabaseName,
						MongoConnectionString = _mongoInstance.ConnectionString
					};

					MongoCommandTracer mongoTracer = new(OpenTelemetryTracers.MongoDb, _loggerFactory.CreateLogger<MongoCommandTracer>());
					s_globalMongoService = new MongoService(Options.Create(ss), mongoTracer, _loggerFactory.CreateLogger<MongoService>(), _loggerFactory);
				}

				if (_mongoService == null)
				{
					_mongoService = new TestScopedMongoService(s_globalMongoService.GetClient(), _reuseMongoDatabase);
				}
			}
			return _mongoService;
		}

		/// <summary>
		/// Gets the process-wide real <see cref="MongoService"/> backing the per-test scoped services. Needed by
		/// tests exercising index registration and gating, which <see cref="TestScopedMongoService"/> bypasses;
		/// everything else should use <see cref="GetMongoServiceSingleton"/>. Collections obtained from this
		/// service live in the shared database and are NOT cleaned up between tests - use unique names.
		/// </summary>
		public MongoService GetRealMongoService()
		{
			GetMongoServiceSingleton();
			return s_globalMongoService!;
		}

		public IRedisService GetRedisServiceSingleton()
		{
			if (_redisService == null)
			{
				_redisInstance = new RedisInstance();
				_redisService = new RedisService(_redisInstance.ConnectionString, _redisInstance.DatabaseNumber, _loggerFactory.CreateLogger<RedisService>());

				IConnectionMultiplexer cm = _redisService.ConnectionPool.GetConnection();
				foreach (EndPoint endpoint in cm.GetEndPoints())
				{
					cm.GetServer(endpoint).FlushDatabase(_redisInstance.DatabaseNumber);
				}
			}
			return _redisService;
		}

		public static T Deref<T>(T? item)
		{
			Assert.IsNotNull(item);
			return item!;
		}

		public static T Deref<T>(ActionResult<T>? item) where T : class
		{
			Assert.IsNotNull(item?.Value);
			return item!.Value!;
		}
	}
}
