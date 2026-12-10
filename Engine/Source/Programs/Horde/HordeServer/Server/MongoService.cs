// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Security;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using EpicGames.Core;
using HordeServer.Utilities;
using Microsoft.Extensions.Diagnostics.HealthChecks;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using MongoDB.Bson;
using MongoDB.Bson.Serialization;
using MongoDB.Driver;
using MongoDB.Driver.Core.Events;
using MongoDB.Driver.Linq;

namespace HordeServer.Server
{
	/// <summary>
	/// Indexes declared for a collection, queued for creation by <see cref="MongoMaintenanceService"/>. Collection
	/// operations are not blocked on index creation; collections declaring unique indexes receive a shared
	/// task which waits (with a bounded cap) until those indexes are confirmed to exist.
	/// </summary>
	sealed class MongoIndexRegistration
	{
		/// <summary>
		/// Name of the collection
		/// </summary>
		public string CollectionName { get; }

		/// <summary>
		/// Indexes declared for the collection
		/// </summary>
		public IReadOnlyList<MongoIndex> Indexes { get; }

		/// <summary>
		/// Time at which the collection was declared. Index creation is measured from here rather than from
		/// the start of the build, because that is when the bounded unique-index wait starts running.
		/// </summary>
		public DateTime RegisteredUtc { get; } = DateTime.UtcNow;

		/// <summary>
		/// Completed once every unique index in <see cref="Indexes"/> is known to exist in the database
		/// </summary>
		public TaskCompletionSource UniqueIndexesReady { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

		/// <summary>
		/// Task gating operations on the collection. Completed for collections without unique indexes;
		/// otherwise a shared bounded wait on <see cref="UniqueIndexesReady"/> which never faults.
		/// </summary>
		public Task ReadyTask { get; set; } = Task.CompletedTask;

		public MongoIndexRegistration(string collectionName, IReadOnlyList<MongoIndex> indexes)
		{
			CollectionName = collectionName;
			Indexes = indexes;
		}
	}

	/// <summary>
	/// Singleton for accessing the database
	/// </summary>
	public sealed class MongoService : IMongoService, IHealthCheck, IAsyncDisposable
	{
		/// <summary>
		/// The database instance
		/// </summary>
		public IMongoDatabase Database { get; private set; }

		/// <summary>
		/// Collection of singleton documents
		/// </summary>
		IMongoCollection<BsonDocument> SingletonsV1 { get; }

		/// <summary>
		/// Collection of singleton documents
		/// </summary>
		IMongoCollection<BsonDocument> SingletonsV2 { get; }

		/// <summary>
		/// Settings for the application
		/// </summary>
		internal ServerSettings Settings { get; }

		/// <summary>
		/// Reader for index registrations queued by <see cref="GetCollection{T}(String, IEnumerable{MongoIndex{T}})"/>,
		/// drained by <see cref="MongoMaintenanceService"/>
		/// </summary>
		internal ChannelReader<MongoIndexRegistration> IndexRegistrations => _indexRegistrations.Reader;

		/// <summary>
		/// Task which completes with true if this server version is allowed to update the database schema
		/// </summary>
		internal Task<bool> SchemaVersionTask => _setSchemaVersionTask;

		/// <summary>
		/// Number of collections which have registered indexes
		/// </summary>
		internal int RegisteredCollectionCount
		{
			get
			{
				lock (_registeredCollections)
				{
					return _registeredCollections.Count;
				}
			}
		}

		/// <summary>
		/// Logger for this instance
		/// </summary>
		readonly ILogger<MongoService> _logger;

		/// <summary>
		/// Access the database in a read-only mode (don't create indices or modify content)
		/// </summary>
		public bool ReadOnlyMode { get; }

		/// <summary>
		/// The mongo process group
		/// </summary>
		ManagedProcessGroup? _mongoProcessGroup;

		/// <summary>
		/// The mongo process
		/// </summary>
		ManagedProcess? _mongoProcess;

		/// <summary>
		/// Task to read from the mongo process
		/// </summary>
		Task? _mongoOutputTask;

		/// <summary>
		/// Factory for creating logger instances
		/// </summary>
		readonly ILoggerFactory _loggerFactory;

		/// <summary>
		/// Default port for MongoDB connections
		/// </summary>
		const int DefaultMongoPort = 27017;

		readonly MongoClient _client;
		readonly Channel<MongoIndexRegistration> _indexRegistrations = Channel.CreateUnbounded<MongoIndexRegistration>();
		readonly Dictionary<string, MongoIndexRegistration> _registeredCollections = new Dictionary<string, MongoIndexRegistration>(StringComparer.Ordinal);
		readonly Task<bool> _setSchemaVersionTask;

		static string? s_existingInstance;

		/// <summary>
		/// Constructor
		/// </summary>
		public MongoService(IOptions<ServerSettings> settingsSnapshot, MongoCommandTracer mongoTracer, ILogger<MongoService> logger, ILoggerFactory loggerFactory)
		{
			if (s_existingInstance != null)
			{
				throw new Exception("Existing instance on MongoService!");
			}

			s_existingInstance = Environment.StackTrace;

			Settings = settingsSnapshot.Value;
			_logger = logger;
			_loggerFactory = loggerFactory;

			try
			{
				ReadOnlyMode = Settings.MongoReadOnlyMode;
				if (Settings.MongoPublicCertificate != null)
				{
					X509Store localTrustStore = new X509Store(StoreName.Root);
					try
					{
						localTrustStore.Open(OpenFlags.ReadWrite);

						X509Certificate2Collection collection = ImportCertificateBundle(Settings.MongoPublicCertificate);
						foreach (X509Certificate2 certificate in collection)
						{
							_logger.LogInformation("Importing certificate for {Subject}", certificate.Subject);
						}

						localTrustStore.AddRange(collection);
					}
					finally
					{
						localTrustStore.Close();
					}
				}

				string? connectionString = Settings.MongoConnectionString;
				if (connectionString == null)
				{
					if (IsPortInUse(DefaultMongoPort))
					{
						connectionString = "mongodb://localhost:27017";
					}
					else if (TryStartMongoServer(_logger))
					{
						connectionString = "mongodb://localhost:27017/?readPreference=primary&appname=Horde&ssl=false";
					}
					else
					{
						throw new Exception($"Unable to connect to MongoDB server. Setup a MongoDB server and set the connection string in {ServerApp.ServerConfigFile}");
					}
				}

				MongoClientSettings mongoSettings = MongoClientSettings.FromConnectionString(connectionString);
				mongoSettings.ClusterConfigurator = clusterBuilder =>
				{
					if (_logger.IsEnabled(LogLevel.Trace))
					{
						clusterBuilder.Subscribe<CommandStartedEvent>(ev => TraceMongoCommand(ev.Command));
					}

					if (settingsSnapshot.Value.OpenTelemetry.Enabled)
					{
						mongoTracer.Register(clusterBuilder);
					}

					MongoOperationTracker.Instance.Register(clusterBuilder);
				};

				mongoSettings.SslSettings = new SslSettings();
				mongoSettings.SslSettings.ServerCertificateValidationCallback = CertificateValidationCallBack;

				// Increase defaults to handle larger deployments of Horde interfacing with MongoDB
				// Making room for slower running commands potentially hogging the queue 
				mongoSettings.MinConnectionPoolSize = 50; // Default is 0
				mongoSettings.MaxConnectionPoolSize = 300; // Default is 100
#pragma warning disable CS0618 // Type or member is obsolete
				mongoSettings.WaitQueueSize = 5000;
#pragma warning restore CS0618 // Type or member is obsolete
				mongoSettings.MaxConnecting = 10; // Default is 2

				//TestSslConnection(MongoSettings.Server.Host, MongoSettings.Server.Port, Logger);

				_client = new MongoClient(mongoSettings);
				Database = _client.GetDatabase(Settings.MongoDatabaseName);

				SingletonsV1 = GetCollection<BsonDocument>("Singletons");
				SingletonsV2 = GetCollection<BsonDocument>("SingletonsV2");
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "Exception while initializing MongoService");
				throw;
			}

			_setSchemaVersionTask = SetSchemaVersionAsync(ServerApp.Version, CancellationToken.None);
		}

		internal const int CtrlCEvent = 0;

		[DllImport("kernel32.dll")]
		internal static extern bool GenerateConsoleCtrlEvent(int eventId, int processGroupId);

		/// <inheritdoc/>
		public async ValueTask DisposeAsync()
		{
			_indexRegistrations.Writer.TryComplete();

			if (_mongoProcess != null)
			{
				_logger.LogInformation("Stopping MongoDB...");
				try
				{
					_logger.LogDebug("  Sent shutdown command");
					IMongoDatabase adminDb = _client.GetDatabase("admin");
					await adminDb.RunCommandAsync(new JsonCommand<BsonDocument>("{shutdown: 1}"));
				}
				catch
				{
					// Ignore errors due to connection termination
				}

				try
				{
					_logger.LogInformation("  Waiting for MongoDB to exit");
					await _mongoProcess.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(5.0));

					_mongoProcess.Dispose();
					_mongoProcess = null;

					if (_mongoOutputTask != null)
					{
						_logger.LogInformation("  Waiting for logger task");
						await _mongoOutputTask;
						_mongoOutputTask = null;
					}
				}
				catch (Exception ex)
				{
					_logger.LogInformation(ex, "  Unable to terminate mongo process: {Message}", ex.Message);
				}
				_logger.LogInformation("Done");
			}

			if (_mongoProcessGroup != null)
			{
				_mongoProcessGroup.Dispose();
				_mongoProcessGroup = null;
			}

			s_existingInstance = null;
		}

		/// <summary>
		/// Checks if the given port is in use
		/// </summary>
		/// <param name="portNumber"></param>
		/// <returns></returns>
		static bool IsPortInUse(int portNumber)
		{
			IPGlobalProperties ipGlobalProperties = IPGlobalProperties.GetIPGlobalProperties();

			IPEndPoint[] listeners = ipGlobalProperties.GetActiveTcpListeners();
			if (listeners.Any(x => x.Port == portNumber))
			{
				return true;
			}

			return false;
		}

		/// <summary>
		/// Attempts to start a local instance of MongoDB
		/// </summary>
		/// <param name="logger"></param>
		/// <returns></returns>
		bool TryStartMongoServer(ILogger logger)
		{
			if (!RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
			{
				return false;
			}

			FileReference mongoExe = FileReference.Combine(ServerApp.AppDir, "ThirdParty", "Mongo", "mongod.exe");
			if (!FileReference.Exists(mongoExe))
			{
				logger.LogWarning("Unable to find Mongo executable.");
				return false;
			}

			DirectoryReference mongoDir = DirectoryReference.Combine(ServerApp.DataDir, "Mongo");

			DirectoryReference mongoDataDir = DirectoryReference.Combine(mongoDir, "Data");
			DirectoryReference.CreateDirectory(mongoDataDir);

			FileReference mongoLogFile = FileReference.Combine(mongoDir, "mongod.log");

			FileReference configFile = FileReference.Combine(mongoDir, "mongod.conf");

			// Check mongo log and config files for non-latin characters, mongodb.exe cannout read these paths
			if (Regex.IsMatch(mongoLogFile.ToString(), "[^a-zA-Z0-9:\\\\\\/.\\-_]"))
			{
				logger.LogError("MongoDB log file contains non-latin characters, which mongodb.exe cannot read: {MongoLogFile}", mongoLogFile.ToString());
			}

			if (Regex.IsMatch(configFile.ToString(), "[^a-zA-Z0-9:\\\\\\/.\\-_]"))
			{
				logger.LogError("MongoDB config file contains non-latin characters, which mongodb.exe cannot read: {MongoConfigFile}", configFile.ToString());
			}

			if (!FileReference.Exists(configFile))
			{
				DirectoryReference.CreateDirectory(configFile.Directory);
				using (StreamWriter writer = new StreamWriter(configFile.FullName))
				{
					writer.WriteLine("# mongod.conf");
					writer.WriteLine();
					writer.WriteLine("# for documentation of all options, see:");
					writer.WriteLine("# http://docs.mongodb.org/manual/reference/configuration-options/");
					writer.WriteLine();
					writer.WriteLine("storage:");
					writer.WriteLine("    dbPath: {0}", mongoDataDir.FullName);
					writer.WriteLine();
					writer.WriteLine("net:");
					writer.WriteLine("    port: {0}", DefaultMongoPort);
					writer.WriteLine("    bindIp: 127.0.0.1");
				}
			}

			_mongoProcessGroup = new ManagedProcessGroup();
			try
			{
				_mongoProcess = new ManagedProcess(_mongoProcessGroup, mongoExe.FullName, $"--config \"{configFile}\"", null, null, ProcessPriorityClass.Normal);
				_mongoProcess.StdIn.Close();
				_mongoOutputTask = Task.Run(() => RelayMongoOutputAsync(), CancellationToken.None);
				return true;
			}
			catch (Exception ex)
			{
				logger.LogWarning(ex, "Unable to start Mongo server process");
				return false;
			}
		}

		/// <summary>
		/// Copies output from the mongo process to the logger
		/// </summary>
		/// <returns></returns>
		async Task RelayMongoOutputAsync()
		{
			ILogger mongoLogger = _loggerFactory.CreateLogger("MongoDB");

			Dictionary<string, ILogger> channelLoggers = new Dictionary<string, ILogger>();
			for (; ; )
			{
				string? line = await _mongoProcess!.ReadLineAsync(CancellationToken.None);
				if (line == null)
				{
					break;
				}
				if (line.Length > 0)
				{
					Match match = Regex.Match(line, @"^\s*[^\s]+\s+([A-Z])\s+([^\s]+)\s+(.*)");
					if (match.Success)
					{
						ILogger? channelLogger;
						if (!channelLoggers.TryGetValue(match.Groups[2].Value, out channelLogger))
						{
							channelLogger = _loggerFactory.CreateLogger($"MongoDB.{match.Groups[2].Value}");
							channelLoggers.Add(match.Groups[2].Value, channelLogger);
						}
						channelLogger.Log(ParseMongoLogLevel(match.Groups[1].Value), "{Message}", match.Groups[3].Value.TrimEnd());
					}
					else
					{
						mongoLogger.Log(LogLevel.Information, "{Message}", line);
					}
				}
			}
			mongoLogger.LogInformation("Exit code {ExitCode}", _mongoProcess.ExitCode);
		}

		static LogLevel ParseMongoLogLevel(string text)
		{
			if (text.Equals("I", StringComparison.Ordinal))
			{
				return LogLevel.Information;
			}
			else if (text.Equals("E", StringComparison.Ordinal))
			{
				return LogLevel.Error;
			}
			else
			{
				return LogLevel.Warning;
			}
		}

		/// <summary>
		/// Logs a mongodb command, removing any fields we don't care about and redacting sensitive values
		/// </summary>
		/// <param name="command">The command document</param>
		void TraceMongoCommand(BsonDocument command)
		{
			List<string> names = new List<string>();
			List<string> values = new List<string>();

			foreach (BsonElement element in command)
			{
				if (element.Value != null && !element.Name.Equals("$db", StringComparison.Ordinal) && !element.Name.Equals("lsid", StringComparison.Ordinal))
				{
					names.Add($"{element.Name}: {{{values.Count}}}");
					values.Add(MongoCommandTracer.RedactStatement(element.Value));
				}
			}

#pragma warning disable CA2254 // Template should be a static expression
			_logger.LogTrace($"MongoDB: {String.Join(", ", names)}", values.ToArray());
#pragma warning restore CA2254 // Template should be a static expression
		}

		/// <summary>
		/// Imports one or more certificates from a single PEM file
		/// </summary>
		/// <param name="fileName">File to import</param>
		/// <returns>Collection of certificates</returns>
		static X509Certificate2Collection ImportCertificateBundle(string fileName)
		{
			X509Certificate2Collection collection = new X509Certificate2Collection();

			string text = File.ReadAllText(fileName);
			for (int offset = 0; offset < text.Length;)
			{
				int nextOffset = text.IndexOf("-----BEGIN CERTIFICATE-----", offset + 1, StringComparison.Ordinal);
				if (nextOffset == -1)
				{
					nextOffset = text.Length;
				}

				string certificateText = text.Substring(offset, nextOffset - offset);
				collection.Add(X509CertificateLoader.LoadCertificate(Encoding.UTF8.GetBytes(certificateText)));

				offset = nextOffset;
			}

			return collection;
		}

		/// <summary>
		/// Provides additional diagnostic information for SSL certificate validation
		/// </summary>
		/// <param name="sender"></param>
		/// <param name="certificate"></param>
		/// <param name="chain"></param>
		/// <param name="sslPolicyErrors"></param>
		/// <returns>True if the certificate is allowed, false otherwise</returns>
		bool CertificateValidationCallBack(object sender, X509Certificate? certificate, X509Chain? chain, SslPolicyErrors sslPolicyErrors)
		{
			// If the certificate is a valid, signed certificate, return true.
			if (sslPolicyErrors == SslPolicyErrors.None)
			{
				return true;
			}

			// Generate diagnostic information
			StringBuilder builder = new StringBuilder();
			if (sender != null)
			{
				string senderInfo = StringUtils.Indent(sender.ToString() ?? String.Empty, "    ");
				builder.Append(CultureInfo.InvariantCulture, $"\nSender:\n{senderInfo}");
			}
			if (certificate != null)
			{
				builder.Append(CultureInfo.InvariantCulture, $"\nCertificate: {certificate.Subject}");
			}
			if (chain != null)
			{
				if (chain.ChainStatus != null && chain.ChainStatus.Length > 0)
				{
					builder.Append("\nChain status:");
					foreach (X509ChainStatus status in chain.ChainStatus)
					{
						builder.Append(CultureInfo.InvariantCulture, $"\n  {status.StatusInformation}");
					}
				}
				if (chain.ChainElements != null)
				{
					builder.Append("\nChain elements:");
					for (int idx = 0; idx < chain.ChainElements.Count; idx++)
					{
						X509ChainElement element = chain.ChainElements[idx];
						builder.Append(CultureInfo.InvariantCulture, $"\n  {idx,4} - Certificate: {element.Certificate.Subject}");
						if (element.ChainElementStatus != null && element.ChainElementStatus.Length > 0)
						{
							foreach (X509ChainStatus status in element.ChainElementStatus)
							{
								builder.Append(CultureInfo.InvariantCulture, $"\n         Status: {status.StatusInformation} ({status.Status})");
							}
						}
						if (!String.IsNullOrEmpty(element.Information))
						{
							builder.Append(CultureInfo.InvariantCulture, $"\n         Info: {element.Information}");
						}
					}
				}
			}

			// Print out additional diagnostic information
			_logger.LogError("TLS certificate validation failed ({Errors}).{AdditionalInfo}", sslPolicyErrors, StringUtils.Indent(builder.ToString(), "    "));
			return false;
		}

		/// <summary>
		/// Get the MongoDB client
		/// </summary>
		/// <returns>A MongoDB client instance</returns>
		public MongoClient GetClient()
		{
			return _client;
		}

		/// <inheritdoc/>
		public IMongoCollection<T> GetCollection<T>(string name)
		{
			return GetCollection<T>(name, Enumerable.Empty<MongoIndex<T>>());
		}

		/// <inheritdoc/>
		public IMongoCollection<T> GetCollection<T>(string name, Func<IndexKeysDefinitionBuilder<T>, IndexKeysDefinition<T>> keysFunc, bool unique = false)
		{
			List<MongoIndex<T>> indexes = new List<MongoIndex<T>>();
			indexes.Add(MongoIndex.Create<T>(keysFunc, unique));
			return GetCollection(name, indexes);
		}

		/// <inheritdoc/>
		public IMongoCollection<T> GetCollection<T>(string name, IEnumerable<MongoIndex<T>> indexes)
		{
			Task readyTask = Task.CompletedTask;

			MongoIndex<T>[] indexesCopy = indexes.ToArray();
			if (indexesCopy.Length > 0)
			{
				MongoIndexRegistration? registration;
				lock (_registeredCollections)
				{
					if (!_registeredCollections.TryGetValue(name, out registration))
					{
						registration = new MongoIndexRegistration(name, indexesCopy);

						// The declared inventory, logged where the declaration happens. Anything reported
						// missing later is a subset of this, so the two together say whether an index is
						// missing because it was never declared or because it has not been built yet.
						string[] uniqueIndexNames = indexesCopy.Where(x => x.Unique).Select(x => x.Name).ToArray();
						_logger.LogInformation("Queuing index update for collection {Name}: {NumIndexes} declared index(es) [{IndexNames}]{UniqueIndexes}",
							name, indexesCopy.Length, String.Join(", ", indexesCopy.Select(x => x.Name)),
							(uniqueIndexNames.Length > 0) ? $"; operations gated for up to {Settings.MongoUniqueIndexWaitTime} on unique index(es) [{String.Join(", ", uniqueIndexNames)}]" : "");

						if (indexesCopy.Any(x => x.Unique))
						{
							registration.ReadyTask = WaitForUniqueIndexesAsync(registration);
						}

						_registeredCollections.Add(name, registration);
						_indexRegistrations.Writer.TryWrite(registration);
					}
				}
				readyTask = registration.ReadyTask;
			}

			return new MongoTracingCollection<T>(Database.GetCollection<T>(name), readyTask);
		}

		/// <summary>
		/// Waits until a collection's unique indexes are confirmed to exist, bounded by
		/// <see cref="ServerSettings.MongoUniqueIndexWaitTime"/>. Shared by every operation on the collection;
		/// never faults, so a timeout degrades to un-gated operation rather than failing every call.
		/// </summary>
		async Task WaitForUniqueIndexesAsync(MongoIndexRegistration registration)
		{
			// GetCollection calls this while holding the registration lock, and an async method runs on the
			// caller's stack until its first await; yielding keeps the query below off that lock.
			await Task.Yield();

			// One shared wait per collection, so this logs the whole gate rather than one line per caller
			string indexNames = String.Join(", ", registration.Indexes.Where(x => x.Unique).Select(x => x.Name));
			Stopwatch timer = Stopwatch.StartNew();
			try
			{
				_logger.LogInformation("Gating operations on collection {CollectionName} for up to {WaitTime} until unique index(es) [{IndexNames}] are confirmed to exist", registration.CollectionName, Settings.MongoUniqueIndexWaitTime, indexNames);

				// Check rather than wait solely on MongoMaintenanceService: it builds one collection at a time
				// behind a cluster-wide lock, so a collection declared while a long build runs would otherwise
				// sit out the whole wait even when its indexes are already in place.
				try
				{
					if (await UniqueIndexesExistAsync(registration, CancellationToken.None))
					{
						registration.UniqueIndexesReady.TrySetResult();
					}
				}
				catch (Exception ex)
				{
					// Falls through to the wait, and the service's pre-pass confirms the indexes instead. Not an
					// error: the database may not be reachable yet at startup, and this check is an optimization.
					_logger.LogDebug(ex, "Unable to check unique indexes for collection {CollectionName}; falling back to the bounded wait: {Message}", registration.CollectionName, ex.Message);
				}

				// Net of what the check above spent, so the gate holds operations for no longer than
				// MongoUniqueIndexWaitTime in total.
				TimeSpan remainingWaitTime = Settings.MongoUniqueIndexWaitTime - timer.Elapsed;
				await registration.UniqueIndexesReady.Task.WaitAsync((remainingWaitTime > TimeSpan.Zero) ? remainingWaitTime : TimeSpan.Zero, CancellationToken.None);
				_logger.LogInformation("Unique index gate for collection {CollectionName} released after {ElapsedTime}; index(es) [{IndexNames}] confirmed", registration.CollectionName, timer.Elapsed, indexNames);
			}
			catch (TimeoutException)
			{
				// The cap expired before the indexes were confirmed. Operations are released regardless -
				// the wait bounds the window in which duplicates could be inserted, it does not guarantee
				// the index exists - so anything after this point runs un-gated until the build lands.
				_logger.LogWarning("Timed out after {WaitTime} waiting for unique indexes on collection {CollectionName} ({IndexNames}); allowing operations to proceed. The index build continues in the background; operations on this collection are un-gated until it completes.", Settings.MongoUniqueIndexWaitTime, registration.CollectionName, indexNames);
			}
			catch (Exception ex)
			{
				// This task gates every operation on the collection; a fault here (eg. a misconfigured wait
				// time) would otherwise fail all of them.
				_logger.LogError(ex, "Error waiting for unique indexes on collection {CollectionName}; allowing operations to proceed: {Message}", registration.CollectionName, ex.Message);
			}
		}

		/// <summary>
		/// Finds a collection's current indexes, excluding the default _id index
		/// </summary>
		internal async Task<Dictionary<string, MongoIndex>> GetExistingIndexesAsync(string collectionName, CancellationToken cancellationToken)
		{
			IMongoCollection<BsonDocument> collection = Database.GetCollection<BsonDocument>(collectionName);

			Dictionary<string, MongoIndex> nameToExistingIndex = new Dictionary<string, MongoIndex>(StringComparer.Ordinal);
			using (IAsyncCursor<BsonDocument> cursor = await collection.Indexes.ListAsync(cancellationToken))
			{
				while (await cursor.MoveNextAsync(cancellationToken))
				{
					foreach (BsonDocument document in cursor.Current)
					{
						MongoIndex indexDocument = BsonSerializer.Deserialize<MongoIndex>(document);
						if (!indexDocument.Name.Equals("_id_", StringComparison.Ordinal))
						{
							nameToExistingIndex.Add(indexDocument.Name, indexDocument);
						}
					}
				}
			}
			return nameToExistingIndex;
		}

		/// <summary>
		/// Checks whether every unique index declared for a collection already exists. Shared with
		/// <see cref="MongoMaintenanceService"/>'s pre-pass, so both release the gate on identical terms.
		/// </summary>
		internal async Task<bool> UniqueIndexesExistAsync(MongoIndexRegistration registration, CancellationToken cancellationToken)
		{
			Dictionary<string, MongoIndex> nameToExistingIndex = await GetExistingIndexesAsync(registration.CollectionName, cancellationToken);
			return registration.Indexes.Where(x => x.Unique).All(x => nameToExistingIndex.TryGetValue(x.Name, out MongoIndex? existingIndex) && existingIndex.Equals(x));
		}

		async Task<bool> SetSchemaVersionAsync(SemVer schemaVersion, CancellationToken cancellationToken)
		{
			// Check we're not downgrading the data
			for (; ; )
			{
				MongoSchemaDocument currentSchema = await GetSingletonAsync<MongoSchemaDocument>(cancellationToken);
				if (!String.IsNullOrEmpty(currentSchema.Version))
				{
					SemVer currentVersion = SemVer.Parse(currentSchema.Version);
					if (schemaVersion < currentVersion)
					{
						_logger.LogInformation("Ignoring upgrade command; server is older than current schema version ({ProgramVer} < {CurrentVer})", ServerApp.Version, currentVersion);
						return false;
					}
					if (schemaVersion == currentVersion)
					{
						return true;
					}
				}

				_logger.LogInformation("Upgrading schema version {OldVersion} -> {NewVersion}", currentSchema.Version, schemaVersion.ToString());
				currentSchema.Version = schemaVersion.ToString();

				if (ReadOnlyMode)
				{
					return false;
				}
				if (await TryUpdateSingletonStaticAsync(SingletonsV2, currentSchema, cancellationToken))
				{
					return true;
				}
			}
		}

		class SingletonInfo<T> where T : SingletonBase
		{
			public static readonly SingletonDocumentAttribute Attribute = GetAttribute();

			static SingletonDocumentAttribute GetAttribute()
			{
				SingletonDocumentAttribute? attribute = typeof(T).GetCustomAttribute<SingletonDocumentAttribute>();
				if (attribute == null)
				{
					throw new Exception($"Type {typeof(T).Name} is missing a {nameof(SingletonDocumentAttribute)} annotation");
				}
				return attribute;
			}
		}

		/// <inheritdoc/>
		public Task<T> GetSingletonAsync<T>(CancellationToken cancellationToken) where T : SingletonBase, new()
		{
			return GetSingletonStaticAsync(SingletonsV1, SingletonsV2, () => new T(), cancellationToken);
		}

		/// <inheritdoc/>
		public Task<T> GetSingletonAsync<T>(Func<T> constructor, CancellationToken cancellationToken) where T : SingletonBase, new()
		{
			return GetSingletonStaticAsync(SingletonsV1, SingletonsV2, constructor, cancellationToken);
		}

		/// <inheritdoc/>
		public Task UpdateSingletonAsync<T>(Action<T> updater, CancellationToken cancellationToken) where T : SingletonBase, new()
		{
			bool Update(T instance)
			{
				updater(instance);
				return true;
			}
			return UpdateSingletonAsync<T>(Update, cancellationToken);
		}

		/// <inheritdoc/>
		public async Task UpdateSingletonAsync<T>(Func<T, bool> updater, CancellationToken cancellationToken) where T : SingletonBase, new()
		{
			for (; ; )
			{
				T document = await GetSingletonStaticAsync(SingletonsV1, SingletonsV2, () => new T(), cancellationToken);
				if (!updater(document))
				{
					break;
				}
				if (await TryUpdateSingletonStaticAsync(SingletonsV2, document, cancellationToken))
				{
					break;
				}
			}
		}

		/// <inheritdoc/>
		public Task<bool> TryUpdateSingletonAsync<T>(T singletonObject, CancellationToken cancellationToken) where T : SingletonBase
		{
			return TryUpdateSingletonStaticAsync(SingletonsV2, singletonObject, cancellationToken);
		}

		/// <summary>
		/// Gets a singleton document by id
		/// </summary>
		/// <param name="singletonsV1">Collection of Singleton documents V1</param>
		/// <param name="singletonsV2">Collection of Singleton documents V2</param>
		/// <param name="constructor">Method to use to construct a new object</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>The document</returns>
		internal static async Task<T> GetSingletonStaticAsync<T>(IMongoCollection<BsonDocument> singletonsV1, IMongoCollection<BsonDocument> singletonsV2, Func<T> constructor, CancellationToken cancellationToken) where T : SingletonBase, new()
		{
			SingletonDocumentAttribute attribute = SingletonInfo<T>.Attribute;

			FilterDefinition<BsonDocument> filter = new BsonDocument(new BsonElement("_id", attribute.Id));
			for (; ; )
			{
				BsonDocument? document = await singletonsV2.Find(filter).FirstOrDefaultAsync(cancellationToken);
				if (document != null)
				{
					T item = BsonSerializer.Deserialize<T>(document);
					item.PostLoad();
					return item;
				}

				T? newItem = null;
				if (attribute.LegacyId != null)
				{
					BsonDocument? legacyDocument = await singletonsV1.Find(new BsonDocument(new BsonElement("_id", ObjectId.Parse(attribute.LegacyId)))).FirstOrDefaultAsync(cancellationToken);
					if (legacyDocument != null)
					{
						legacyDocument.Remove("_id");
						newItem = BsonSerializer.Deserialize<T>(legacyDocument);
						newItem.PostLoad();
					}
				}
				newItem ??= constructor();

				newItem.Id = new SingletonId(attribute.Id);
				await singletonsV2.InsertOneIgnoreDuplicatesAsync(newItem.ToBsonDocument(), cancellationToken);
			}
		}

		/// <summary>
		/// Attempts to update a singleton object
		/// </summary>
		/// <param name="singletonsV2">Collection of Singleton documents V2</param>
		/// <param name="singletonObject">The singleton object</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>True if the singleton document was updated</returns>
		internal static async Task<bool> TryUpdateSingletonStaticAsync<T>(IMongoCollection<BsonDocument> singletonsV2, T singletonObject, CancellationToken cancellationToken) where T : SingletonBase
		{
			int prevRevision = singletonObject.Revision++;

			BsonDocument filter = new BsonDocument { new BsonElement("_id", singletonObject.Id.ToString()), new BsonElement(nameof(SingletonBase.Revision), prevRevision) };
			try
			{
				ReplaceOneResult result = await singletonsV2.ReplaceOneAsync(filter, singletonObject.ToBsonDocument(), new ReplaceOptions { IsUpsert = true }, cancellationToken);
				return result.MatchedCount > 0;
			}
			catch (MongoWriteException ex)
			{
				// Duplicate key error occurs if filter fails to match because revision is not the same.
				if (ex.WriteError != null && ex.WriteError.Category == ServerErrorCategory.DuplicateKey)
				{
					return false;
				}
				else
				{
					throw;
				}
			}
		}

		/// <inheritdoc/>
		public async Task<HealthCheckResult> CheckHealthAsync(HealthCheckContext context, CancellationToken cancellationToken = default)
		{
			try
			{
				await Database.RunCommandAsync((Command<BsonDocument>)"{ping:1}", cancellationToken: cancellationToken);
				return HealthCheckResult.Healthy();
			}
			catch (Exception ex)
			{
				return HealthCheckResult.Unhealthy("Unable to ping MongoDB", ex);
			}
		}
	}

	/// <summary>
	/// Stores the version number of the latest server instance to have upgraded the database schema
	/// </summary>
	[SingletonDocument("mongo-schema", "62470d8508d48eddfac7b55d")]
	public class MongoSchemaDocument : SingletonBase
	{
		/// <summary>
		/// Current version number
		/// </summary>
		public string? Version { get; set; }
	}
}
