// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// CA1308: Lore server protocol requires lowercase hex strings for resource IDs
#pragma warning disable CA1308

using System.Runtime.CompilerServices;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Grpc.Net.Client;
using Microsoft.Extensions.Options;
using Grpc.Core;
using Microsoft.Extensions.Caching.Memory;
using Microsoft.Extensions.Logging;
using EpicGames.Horde.Commits;
using HordeServer.Streams;
using EpicGames.Horde.Streams;
using EpicGames.Horde.Users;
using HordeServer.Users;
using Microsoft.Extensions.Hosting;
using OpenTelemetry.Trace;

namespace HordeServer.VersionControl.Lore
{
	/// <summary>
	/// Base exception for Lore service errors
	/// </summary>
	public class LoreServiceException : Exception
	{
		/// <summary>
		/// The gRPC status code associated with this error
		/// </summary>
		public Grpc.Core.StatusCode GrpcStatus { get; }

		/// <summary>
		/// Constructor
		/// </summary>
		public LoreServiceException(string message, Grpc.Core.StatusCode grpcStatus = Grpc.Core.StatusCode.Internal)
			: base(message)
		{
			GrpcStatus = grpcStatus;
		}

		/// <summary>
		/// Constructor with inner exception
		/// </summary>
		public LoreServiceException(string message, Exception innerException, Grpc.Core.StatusCode grpcStatus = Grpc.Core.StatusCode.Internal)
			: base(message, innerException)
		{
			GrpcStatus = grpcStatus;
		}
	}

	/// <summary>
	/// Exception thrown when authorization fails
	/// </summary>
	public class LoreAuthorizationException : LoreServiceException
	{
		/// <inheritdoc/>
		public LoreAuthorizationException(string message)
			: base(message, Grpc.Core.StatusCode.PermissionDenied) { }
	}

	/// <summary>
	/// Exception thrown when a branch is not found
	/// </summary>
	public class LoreBranchNotFoundException : LoreServiceException
	{
		/// <inheritdoc/>
		public LoreBranchNotFoundException(string message)
			: base(message, Grpc.Core.StatusCode.NotFound) { }
	}

	/// <summary>
	/// Exception thrown when a repository is not found
	/// </summary>
	public class LoreRepositoryNotFoundException : LoreServiceException
	{
		/// <inheritdoc/>
		public LoreRepositoryNotFoundException(string message)
			: base(message, Grpc.Core.StatusCode.NotFound) { }
	}

	/// <summary>
	/// Exception thrown when a revision is not found
	/// </summary>
	public class LoreRevisionNotFoundException : LoreServiceException
	{
		/// <inheritdoc/>
		public LoreRevisionNotFoundException(string message)
			: base(message, Grpc.Core.StatusCode.NotFound) { }
	}

	/// <summary>
	/// Exception thrown when a branch already exists
	/// </summary>
	public class LoreBranchExistsException : LoreServiceException
	{
		/// <inheritdoc/>
		public LoreBranchExistsException(string message)
			: base(message, Grpc.Core.StatusCode.AlreadyExists) { }
	}

	/// <summary>
	/// Exception thrown when a branch is protected
	/// </summary>
	public class LoreBranchProtectedException : LoreServiceException
	{
		/// <inheritdoc/>
		public LoreBranchProtectedException(string message)
			: base(message, Grpc.Core.StatusCode.FailedPrecondition) { }
	}

	/// <summary>
	/// Exception thrown when there's a lock conflict
	/// </summary>
	public class LoreLockConflictException : LoreServiceException
	{
		/// <inheritdoc/>
		public LoreLockConflictException(string message)
			: base(message, Grpc.Core.StatusCode.Aborted) { }
	}

	/// <summary>
	/// Thrown by a subscription that opted in with <c>ThrowOnBranchRewrite</c> when its watermark is no
	/// longer on the branch: the branch was reset, force-pushed, or deleted and recreated upstream.
	/// </summary>
	/// <remarks>
	/// Deliberately not a <see cref="LoreServiceException"/>: the subscription's poll loop retries
	/// those, and a rewrite is not something a retry fixes.
	/// </remarks>
	public sealed class LoreBranchRewrittenException : Exception
	{
		/// <inheritdoc/>
		public LoreBranchRewrittenException(string message)
			: base(message) { }
	}

	/// <summary>
	/// Lore Service for version control integration with Lore (Universal Revision Control)
	/// </summary>
	/// <remarks>
	/// Commit identity is the revision SIGNATURE: <see cref="CommitId.Name"/> for a Lore commit is
	/// the 64-hex signature, which Lore's wire contract guarantees is "globally unique; never
	/// appears on two branches". <see cref="CommitIdWithOrder.Order"/> carries the per-branch
	/// revision number, and is an ORDERING KEY ONLY - it is unique within one branch, so two
	/// branches of the same repository hold different commits under the same number. Never treat it
	/// as an identity, and never compare it across streams.
	///
	/// A decimal revision number is still accepted wherever a commit id is read, so a user can name
	/// a commit by number and so commit names written to Mongo before this change keep resolving.
	/// A number resolves as "revision N on this stream's branch"; a signature resolves as a direct
	/// content-addressed read on any branch, which is also what makes it cacheable - see
	/// <see cref="GetRevisionAsync(IPooledLoreConnection, string, Google.Protobuf.ByteString, CancellationToken)"/>.
	/// </remarks>
	public class LoreService : IVersionControlService, IHostedService, IAsyncDisposable
	{
		/// <summary>
		/// Max number of files in a revision to query for, or store.
		/// This is to prevent performance issues with large merge commits with lots of files.
		/// </summary>
		protected const int MaxFiles = 1000;

		/// <summary>
		/// Service name identifier
		/// </summary>
		public string Name { get; } = "Lore";

		readonly IOptionsMonitor<LoreConfig> _loreConfig;
		readonly IOptionsMonitor<LoreServerConfig> _serverConfig;
		readonly Tracer _tracer;
		readonly ILogger _logger;

		readonly IClock _clock;

		/// <summary>
		/// Exposes current UTC time for use by connection handles
		/// </summary>
		internal DateTime UtcNow => _clock.UtcNow;
		readonly IUserCollection _userCollection;
		MemoryCache _userCache;
		int _lastUserCacheSizeLimit;

		// Branch name -> branch id cache. A branch id is stable for the life of the name, so
		// entries share the repository cache duration. Branch *tips* are never cached here.
		readonly MemoryCache _branchIdCache = new MemoryCache(new MemoryCacheOptions());

		// Full revision records keyed by (repository, signature). A signature is a content hash,
		// so the record behind it is immutable — entries need a size bound but no invalidation.
		readonly MemoryCache _revisionCache = new MemoryCache(new MemoryCacheOptions { SizeLimit = 10000 });
		static readonly TimeSpan s_revisionCacheDuration = TimeSpan.FromHours(1);

		// (repository, branch, number) -> signature. Short-lived on purpose: a signature is immutable
		// but the number that points at it is not, because a force-push rewrites the mapping. This
		// only exists so a burst of number-keyed lookups collapses onto one round trip and then reuses
		// the immutable record above; see LoreConfig.RevisionNumberCacheSeconds.
		readonly MemoryCache _revisionNumberCache = new MemoryCache(new MemoryCacheOptions { SizeLimit = 10000 });

		volatile RepositoryCacheSnapshot _repositorySnapshot = RepositoryCacheSnapshot.Empty;
		readonly SemaphoreSlim _repositoryCacheRefreshLock = new(1, 1);

		// Repository cache duration (matches environment cache)
		static readonly TimeSpan s_repositoryCacheDuration = TimeSpan.FromMinutes(30);

		readonly List<LorePooledConnection> _pooledConnections = new();
		readonly List<LorePooledConnection> _expiredToDispose = new();
		readonly object _poolLock = new();

		// Environment info cache
		LoreRPC.Environment.V1.EnvironmentGetResponse? _cachedEnvironment;
		DateTime _environmentCacheExpiry = DateTime.MinValue;

		// Environment cache duration (not currently configurable)
		static readonly TimeSpan s_environmentCacheDuration = TimeSpan.FromMinutes(30);

		// Helper to get connection pool max size from config
		int MaxPoolSize => _loreConfig.CurrentValue.ConnectionPoolMaxSize;

		// Helper to get connection lifetime from config
		TimeSpan ConnectionLifetime => TimeSpan.FromMinutes(_loreConfig.CurrentValue.ConnectionLifetimeMinutes);

		// Helper to check if connection pooling is enabled
		bool IsConnectionPoolingEnabled => _loreConfig.CurrentValue.EnableConnectionPooling;

		// Helper to check if user caching is enabled
		bool IsUserCachingEnabled => _loreConfig.CurrentValue.EnableUserCaching;

		/// <summary>
		/// Constructor
		/// </summary>
		public LoreService(
			IUserCollection userCollection,
			IOptionsMonitor<LoreConfig> loreConfig,
			IOptionsMonitor<LoreServerConfig> serverConfig,
			IClock clock,
			Tracer tracer,
			ILogger<LoreService> logger)
		{
			_userCollection = userCollection;
			_loreConfig = loreConfig;
			_serverConfig = serverConfig;
			_clock = clock;
			_tracer = tracer;
			_logger = logger;

			// Initialize user cache with configured size limit
			_lastUserCacheSizeLimit = loreConfig.CurrentValue.UserCacheSizeLimit;
			_userCache = new MemoryCache(new MemoryCacheOptions { SizeLimit = _lastUserCacheSizeLimit });

			_loreConfig.OnChange(OnConfigChanged);
		}

		void OnConfigChanged(LoreConfig newConfig)
		{
			if (newConfig.UserCacheSizeLimit != _lastUserCacheSizeLimit)
			{
				_lastUserCacheSizeLimit = newConfig.UserCacheSizeLimit;
				MemoryCache oldCache = _userCache;
				_userCache = new MemoryCache(new MemoryCacheOptions { SizeLimit = _lastUserCacheSizeLimit });
				oldCache.Dispose();
			}
		}

		/// <inheritdoc/>
		public virtual Task StartAsync(CancellationToken cancellationToken)
		{
			// Fire-and-forget: prepopulate cache in the background to avoid blocking app startup
			_ = Task.Run(() => PopulateRepositoryCacheAsync(cancellationToken), cancellationToken);
			return Task.CompletedTask;
		}

		/// <inheritdoc/>
		public virtual Task StopAsync(CancellationToken cancellationToken) => Task.CompletedTask;

		async Task PopulateRepositoryCacheAsync(CancellationToken cancellationToken)
		{
			if (String.IsNullOrEmpty(_serverConfig.CurrentValue.ApiKey))
			{
				_logger.LogWarning("Lore service is enabled but ApiKey is not configured; repository cache will not be populated");
				return;
			}

			try
			{
				using CancellationTokenSource timeoutCts = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
				timeoutCts.CancelAfter(TimeSpan.FromSeconds(30));

				await _repositoryCacheRefreshLock.WaitAsync(timeoutCts.Token);
				try
				{
					using IPooledLoreConnection connection = await ConnectAsync(timeoutCts.Token);
					await connection.EnsureAuthenticatedAsync(timeoutCts.Token);

					Dictionary<string, LoreRPC.Model.V1.Repository> repos = await ListRepositoriesAsync(connection, timeoutCts.Token);
					_repositorySnapshot = new RepositoryCacheSnapshot(repos, _clock.UtcNow + s_repositoryCacheDuration);

					_logger.LogInformation("Prepopulated repository cache with {Count} repositories", repos.Count);
				}
				finally
				{
					_repositoryCacheRefreshLock.Release();
				}
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to prepopulate repository cache on startup; repositories will be resolved on first request");
			}
		}

		/// <inheritdoc/>
		public virtual ValueTask DisposeAsync()
		{
			lock (_poolLock)
			{
				foreach (LorePooledConnection connection in _pooledConnections)
				{
					connection.Dispose();
				}
				_pooledConnections.Clear();
			}
			_userCache.Dispose();
			_branchIdCache.Dispose();
			_revisionCache.Dispose();
			_revisionNumberCache.Dispose();
			_repositoryCacheRefreshLock.Dispose();
			GC.SuppressFinalize(this);
			return ValueTask.CompletedTask;
		}

		/// <summary>
		/// Gets a pooled connection for Lore operations
		/// </summary>
		public async Task<IPooledLoreConnection> ConnectAsync(CancellationToken cancellationToken)
		{
			// If connection pooling is enabled, try to get existing connection from pool
			if (IsConnectionPoolingEnabled)
			{
				LorePooledConnectionHandle? handle = GetPooledConnection();
				if (handle != null)
				{
					return handle;
				}
			}

			// Create new connection
			return await CreatePooledConnectionAsync(cancellationToken);
		}

		LorePooledConnectionHandle? GetPooledConnection()
		{
			LorePooledConnectionHandle? handle = null;
			List<LorePooledConnection> toDispose;

			lock (_poolLock)
			{
				ReleaseExpiredConnections();

				if (_pooledConnections.Count > 0)
				{
					LorePooledConnection connection = _pooledConnections[^1];
					_pooledConnections.RemoveAt(_pooledConnections.Count - 1);
					handle = new LorePooledConnectionHandle(this, connection);
				}

				toDispose = new List<LorePooledConnection>(_expiredToDispose);
				_expiredToDispose.Clear();
			}

			// Dispose outside the lock
			foreach (LorePooledConnection expired in toDispose)
			{
				expired.Dispose();
			}

			return handle;
		}

		async Task<LorePooledConnectionHandle> CreatePooledConnectionAsync(CancellationToken cancellationToken)
		{
			LoreConfig config = _loreConfig.CurrentValue;

			// Get or refresh environment info
			LoreRPC.Environment.V1.EnvironmentGetResponse environment = await GetEnvironmentAsync(config, cancellationToken);

			// Create credentials
			LoreCredentials credentials = new LoreCredentials(_serverConfig.CurrentValue.ApiKey);

			// Create channel options with credential interceptor
			GrpcChannelOptions channelOptions = CreateGrpcChannelOptions(config, credentials);

			// Create channels
			GrpcChannel mainChannel = GrpcChannel.ForAddress(config.Address, channelOptions);
			GrpcChannel authChannel = GrpcChannel.ForAddress(environment.Environment.Endpoint.AuthUrl, channelOptions);

			DateTime expiresAt = _clock.UtcNow + ConnectionLifetime;
			LorePooledConnection pooledConnection = new LorePooledConnection(mainChannel, authChannel, credentials, expiresAt);

			return new LorePooledConnectionHandle(this, pooledConnection);
		}

		internal void ReleasePooledConnection(LorePooledConnection connection)
		{
			// If connection pooling is disabled, always dispose
			if (!IsConnectionPoolingEnabled)
			{
				connection.Dispose();
				return;
			}

			List<LorePooledConnection> toDispose;

			lock (_poolLock)
			{
				ReleaseExpiredConnections();

				if (_pooledConnections.Count >= MaxPoolSize ||
					connection.ExpiresAt < _clock.UtcNow ||
					connection.Credentials.IsExpiredAt(_clock.UtcNow))
				{
					_expiredToDispose.Add(connection);
				}
				else
				{
					_pooledConnections.Add(connection);
				}

				toDispose = new List<LorePooledConnection>(_expiredToDispose);
				_expiredToDispose.Clear();
			}

			// Dispose outside the lock
			foreach (LorePooledConnection expired in toDispose)
			{
				expired.Dispose();
			}
		}

		void ReleaseExpiredConnections()
		{
			// Called while _poolLock is held — collect but don't dispose
			DateTime utcNow = _clock.UtcNow;
			for (int i = _pooledConnections.Count - 1; i >= 0; i--)
			{
				LorePooledConnection connection = _pooledConnections[i];
				if (connection.ExpiresAt < utcNow || connection.Credentials.IsExpiredAt(utcNow))
				{
					_pooledConnections.RemoveAt(i);
					_expiredToDispose.Add(connection);
				}
			}
		}

		async Task<LoreRPC.Environment.V1.EnvironmentGetResponse> GetEnvironmentAsync(
			LoreConfig config,
			CancellationToken cancellationToken)
		{
			if (_cachedEnvironment != null && _clock.UtcNow < _environmentCacheExpiry)
			{
				return _cachedEnvironment;
			}

			// Create temporary channel just for environment lookup
			GrpcChannelOptions tempOptions = CreateGrpcChannelOptions(config, null);
			using GrpcChannel tempChannel = GrpcChannel.ForAddress(config.Address, tempOptions);
			LoreRPC.Environment.V1.EnvironmentService.EnvironmentServiceClient envClient = new LoreRPC.Environment.V1.EnvironmentService.EnvironmentServiceClient(tempChannel);

			_cachedEnvironment = await envClient.EnvironmentGetAsync(
				new LoreRPC.Environment.V1.EnvironmentGetRequest(),
				cancellationToken: cancellationToken);
			_environmentCacheExpiry = _clock.UtcNow + s_environmentCacheDuration;

			return _cachedEnvironment;
		}

		internal async Task RefreshUserTokenAsync(
			LorePooledConnection connection,
			CancellationToken cancellationToken)
		{
			LoreRPC.ExchangeExternalTokenForUserTokenRequest exchangeRequest = new LoreRPC.ExchangeExternalTokenForUserTokenRequest
			{
				ExternalToken = _serverConfig.CurrentValue.ApiKey,
				TokenType = "api-key"
			};

			LoreRPC.ExchangeExternalTokenForUserTokenResponse response = await connection.AuthClient.ExchangeExternalTokenForUserTokenAsync(
				exchangeRequest,
				cancellationToken: cancellationToken);

			// Token typically expires in 1 hour, but we'll refresh 5 minutes early
			DateTime expiresAt = _clock.UtcNow + TimeSpan.FromMinutes(55);
			connection.Credentials.SetUserToken(response.UserToken.UserToken_, expiresAt);
		}

		internal async Task RefreshMultiresourceTokenAsync(
			LorePooledConnection connection,
			string resourceId,
			CancellationToken cancellationToken)
		{
			LoreRPC.ExchangeUserTokenForMultiresourceTokenRequest request = new LoreRPC.ExchangeUserTokenForMultiresourceTokenRequest();
			request.ResourceId.Add(resourceId);

			// Drop any token held for a different repository first. The auth channel shares this
			// connection's CallCredentials interceptor, which prefers the multiresource token
			// unconditionally, so leaving it in place would authenticate this exchange with the
			// previous repository's resource-scoped token instead of the user token it needs.
			connection.Credentials.ClearMultiresourceToken();

			LoreRPC.ExchangeUserTokenForMultiresourceTokenResponse response = await connection.AuthClient.ExchangeUserTokenForMultiresourceTokenAsync(
				request,
				cancellationToken: cancellationToken);

			DateTime expiresAt = _clock.UtcNow + TimeSpan.FromMinutes(55);

			// Legacy: Rust backend uses "urc-" prefix
			// Extract repository ID bytes from resource ID (format: "urc-" + hex)
			byte[] repositoryIdBytes = Convert.FromHexString(resourceId.AsSpan(4));

			connection.Credentials.SetMultiresourceToken(
				response.Token.UserToken_,
				resourceId,
				repositoryIdBytes,
				expiresAt);
		}

		static GrpcChannelOptions CreateGrpcChannelOptions(
			LoreConfig config,
			LoreCredentials? credentials)
		{
			CallCredentials? callCredentials = null;

			if (credentials != null)
			{
				callCredentials = CallCredentials.FromInterceptor((context, metadata) =>
				{
					string token;
					string authScheme;

					if (credentials.MultiresourceToken != null)
					{
						token = credentials.MultiresourceToken;
						authScheme = "Bearer";
					}
					else if (credentials.UserToken != null)
					{
						token = credentials.UserToken;
						authScheme = "Bearer";
					}
					else
					{
						token = credentials.ApiKey;
						authScheme = "api-key";
					}

					metadata.Add("authorization", $"{authScheme} {token}");
					metadata.Add("user-agent", config.UserAgent);

					if (credentials.RepositoryId != null)
					{
						// Legacy: Rust backend expects "urc-repository-id-bin" header
						metadata.Add("urc-repository-id-bin", credentials.RepositoryId);
					}

					return Task.CompletedTask;
				});
			}

			SocketsHttpHandler httpHandler = new SocketsHttpHandler
			{
				UseProxy = false,
				AllowAutoRedirect = false,
			};

			if (config.SkipSslValidation)
			{
				httpHandler.SslOptions = new System.Net.Security.SslClientAuthenticationOptions
				{
#pragma warning disable CA5359 // Do not disable certificate validation - opt-in, for servers using a self-signed certificate
					RemoteCertificateValidationCallback = (_, _, _, _) => true
#pragma warning restore CA5359
				};
			}

			return new GrpcChannelOptions
			{
				HttpHandler = httpHandler,
				DisposeHttpClient = true,
				Credentials = callCredentials != null
					? ChannelCredentials.Create(ChannelCredentials.SecureSsl, callCredentials)
					: ChannelCredentials.SecureSsl,
				UnsafeUseInsecureChannelCallCredentials = false
			};
		}

		/// <summary>
		/// Converts a protobuf byte string to the lowercase hex form used for commit names
		/// </summary>
		internal static string ToHexString(Google.Protobuf.ByteString bytes)
			=> Convert.ToHexString(bytes.Span).ToLowerInvariant();

		/// <summary>
		/// Converts a hex string to a protobuf byte string
		/// </summary>
		internal static Google.Protobuf.ByteString FromHexString(string hex)
			=> Google.Protobuf.ByteString.CopyFrom(Convert.FromHexString(hex));

		/// <summary>
		/// Tests whether a commit name is a 64-hex revision signature
		/// </summary>
		internal static bool IsRevisionHash(string name)
			=> name.Length == 64 && name.All(Char.IsAsciiHexDigit);

		/// <summary>
		/// The form a commit id name takes for a Lore stream.
		/// </summary>
		internal enum LoreCommitIdKind
		{
			/// <summary>Empty or whitespace; resolvable as nothing.</summary>
			Invalid,

			/// <summary>A 64-hex revision signature.</summary>
			Signature,

			/// <summary>A per-branch revision number, resolved against the stream's branch.</summary>
			RevisionNumber,

			/// <summary>A branch name, resolved to that branch's tip.</summary>
			BranchName,
		}

		/// <summary>
		/// Classifies a commit id name into the form it resolves as.
		/// </summary>
		/// <remarks>
		/// First match wins, settling both ambiguities in favour of the older reading: a 64-hex name
		/// is a signature and an all-digit name is a revision number, even if a branch shares that
		/// name. Every commit id that resolved before branch names were accepted still resolves to
		/// the same commit.
		///
		/// Branch name is the fallback because Lore barely constrains one - non-empty, at most 1000
		/// bytes, not an id - so there is no pattern to match and a bad name is caught at the server.
		/// </remarks>
		internal static LoreCommitIdKind ClassifyCommitId(string name, out ulong revisionNumber)
		{
			revisionNumber = 0;

			if (String.IsNullOrWhiteSpace(name))
			{
				return LoreCommitIdKind.Invalid;
			}
			if (IsRevisionHash(name))
			{
				return LoreCommitIdKind.Signature;
			}
			if (UInt64.TryParse(name, out revisionNumber))
			{
				return LoreCommitIdKind.RevisionNumber;
			}
			return LoreCommitIdKind.BranchName;
		}

		/// <summary>
		/// Gets the multiresource resource id for a repository
		/// </summary>
		internal static string GetResourceId(LoreRPC.Model.V1.Repository repository)
		{
			// Legacy: Rust backend uses "urc-" prefix
			return "urc-" + ToHexString(repository.Id);
		}

		/// <summary>
		/// Streams the full repository list into a name-keyed dictionary
		/// </summary>
		static async Task<Dictionary<string, LoreRPC.Model.V1.Repository>> ListRepositoriesAsync(
			IPooledLoreConnection connection,
			CancellationToken cancellationToken)
		{
			Dictionary<string, LoreRPC.Model.V1.Repository> repos = new(StringComparer.Ordinal);

			using AsyncServerStreamingCall<LoreRPC.Repository.V1.RepositoryListResponse> call = connection.RepositoryClient.RepositoryList(
				new LoreRPC.Repository.V1.RepositoryListRequest(),
				cancellationToken: cancellationToken);

			await foreach (LoreRPC.Repository.V1.RepositoryListResponse response in call.ResponseStream.ReadAllAsync(cancellationToken))
			{
				repos[response.Repository.Name] = response.Repository;
			}

			return repos;
		}

		/// <summary>
		/// Gets a repository by name, using the service-level cache (prepopulated on startup) or falling back to a gRPC call.
		/// Cache entries expire after <see cref="s_repositoryCacheDuration"/> and are refreshed on the next request.
		/// </summary>
		public async Task<LoreRPC.Model.V1.Repository> GetRepositoryAsync(
			IPooledLoreConnection connection,
			string repositoryName,
			CancellationToken cancellationToken)
		{
			// Check connection-level cache
			if (connection.Repository?.Name == repositoryName)
			{
				return connection.Repository;
			}

			// Check service-level cache if not expired
			RepositoryCacheSnapshot snapshot = _repositorySnapshot;
			if (_clock.UtcNow < snapshot.Expiry && snapshot.TryGetValue(repositoryName, out LoreRPC.Model.V1.Repository? cached))
			{
				connection.SetRepository(cached);
				return cached;
			}

			// Cache expired or miss — refresh from server (coalesced via semaphore to prevent thundering herd)
			await _repositoryCacheRefreshLock.WaitAsync(cancellationToken);
			try
			{
				// Double-check after acquiring lock — another thread may have already refreshed
				snapshot = _repositorySnapshot;
				if (_clock.UtcNow < snapshot.Expiry)
				{
					if (snapshot.TryGetValue(repositoryName, out cached))
					{
						connection.SetRepository(cached);
						return cached;
					}

					// Cache is fresh but repo doesn't exist — don't re-fetch
					throw new LoreRepositoryNotFoundException($"Repository '{repositoryName}' not found");
				}

				await connection.EnsureAuthenticatedAsync(cancellationToken);

				Dictionary<string, LoreRPC.Model.V1.Repository> newRepos = await ListRepositoriesAsync(connection, cancellationToken);
				_repositorySnapshot = new RepositoryCacheSnapshot(newRepos, _clock.UtcNow + s_repositoryCacheDuration);

				if (!newRepos.TryGetValue(repositoryName, out LoreRPC.Model.V1.Repository? repository))
				{
					throw new LoreRepositoryNotFoundException($"Repository '{repositoryName}' not found");
				}

				connection.SetRepository(repository);
				return repository;
			}
			finally
			{
				_repositoryCacheRefreshLock.Release();
			}
		}

		/// <summary>
		/// Gets the full revision record for a signature, using the immutable revision cache
		/// </summary>
		internal async ValueTask<LoreRPC.ThinClient.V1.Revision> GetRevisionAsync(
			IPooledLoreConnection connection,
			string repositoryName,
			Google.Protobuf.ByteString signature,
			CancellationToken cancellationToken)
		{
			string cacheKey = $"revision:{repositoryName}:{ToHexString(signature)}";
			if (_revisionCache.TryGetValue(cacheKey, out LoreRPC.ThinClient.V1.Revision? cached))
			{
				return cached!;
			}

			LoreRPC.ThinClient.V1.Revision revision = await RevisionInfoAsync(
				connection,
				new LoreRPC.ThinClient.V1.RevisionInfoRequest { Signature = signature },
				ToHexString(signature),
				cancellationToken);

			AddRevisionToCache(repositoryName, revision);
			return revision;
		}

		/// <summary>
		/// Gets the full revision record for a per-branch identifier.
		/// </summary>
		/// <remarks>
		/// A (branch, number) pair is not immutable — a force-push rewrites which commit a number
		/// refers to — and number 0 is the moving branch tip, so this cannot be cached the way a
		/// signature can. What it does instead is remember the number-to-signature mapping for
		/// <see cref="LoreConfig.RevisionNumberCacheSeconds"/>, which lets a repeated lookup reuse the
		/// immutable signature-keyed record rather than issuing another round trip. Number 0 is
		/// never mapped: it means "tip", and the tip is exactly the thing that moves.
		///
		/// A concrete number goes through <see cref="ResolveRevisionNumberAsync"/> and is then read by
		/// signature; same record, orders of magnitude cheaper. Number 0 still uses RevisionInfo, because
		/// resolving the tip is already a branch-head read.
		/// </remarks>
		internal async ValueTask<LoreRPC.ThinClient.V1.Revision> GetRevisionAsync(
			IPooledLoreConnection connection,
			string repositoryName,
			LoreRPC.Model.V1.RevisionIdentifier identifier,
			CancellationToken cancellationToken)
		{
			string? numberCacheKey = GetRevisionNumberCacheKey(repositoryName, identifier);
			if (numberCacheKey != null && _revisionNumberCache.TryGetValue(numberCacheKey, out Google.Protobuf.ByteString? mappedSignature))
			{
				return await GetRevisionAsync(connection, repositoryName, mappedSignature!, cancellationToken);
			}

			if (identifier.Number != 0)
			{
				Google.Protobuf.ByteString signature = await ResolveRevisionNumberAsync(
					connection,
					repositoryName,
					identifier.BranchId,
					identifier.Number,
					cancellationToken);

				// ResolveRevisionNumberAsync has already primed this number, and its neighbours, through
				// PrimeRevisionNumbers; the read below caches the immutable record behind the signature.
				return await GetRevisionAsync(connection, repositoryName, signature, cancellationToken);
			}

			LoreRPC.ThinClient.V1.Revision revision = await RevisionInfoAsync(
				connection,
				new LoreRPC.ThinClient.V1.RevisionInfoRequest { Identifier = identifier },
				"tip",
				cancellationToken);

			AddRevisionToCache(repositoryName, revision);
			return revision;
		}

		/// <summary>
		/// Cache key for a (branch, number) to signature mapping, or null if the pair must not be
		/// cached: number 0 is the moving branch tip, and a zero TTL disables the mapping entirely.
		/// </summary>
		string? GetRevisionNumberCacheKey(string repositoryName, LoreRPC.Model.V1.RevisionIdentifier identifier)
		{
			if (identifier.Number == 0 || _loreConfig.CurrentValue.RevisionNumberCacheSeconds <= 0)
			{
				return null;
			}
			return $"revnum:{repositoryName}:{ToHexString(identifier.BranchId)}:{identifier.Number}";
		}

		void AddRevisionNumberToCache(string cacheKey, Google.Protobuf.ByteString signature)
		{
			using ICacheEntry entry = _revisionNumberCache.CreateEntry(cacheKey);
			entry.SetValue(signature);
			entry.SetSize(1);
			entry.SetAbsoluteExpiration(TimeSpan.FromSeconds(_loreConfig.CurrentValue.RevisionNumberCacheSeconds));
		}

		/// <summary>
		/// Records the (branch, number) to signature mappings carried by a RevisionList page.
		/// </summary>
		/// <remarks>
		/// A list page already names each revision by both coordinates, so the walk can seed the
		/// mapping for free. This does NOT avoid the per-commit detail fetch: a RevisionItem carries
		/// only the number, signature, a metadata hash and a state header — no commit message, author
		/// or timestamp — and Lore's v1 surface has no batch RevisionInfo to fetch them together.
		/// </remarks>
		internal void PrimeRevisionNumbers(string repositoryName, Google.Protobuf.ByteString branchId, IEnumerable<LoreRPC.Model.V1.RevisionItem> items)
		{
			if (_loreConfig.CurrentValue.RevisionNumberCacheSeconds <= 0)
			{
				return;
			}

			foreach (LoreRPC.Model.V1.RevisionItem item in items)
			{
				if (item.Number != 0 && !item.Signature.IsEmpty)
				{
					AddRevisionNumberToCache($"revnum:{repositoryName}:{ToHexString(branchId)}:{item.Number}", item.Signature);
				}
			}
		}

		/// <summary>
		/// Records the mappings a page anchored at a signature proves for a branch: the anchor and the
		/// revisions below it.
		/// </summary>
		/// <remarks>
		/// Lore serves a signature-anchored page from its list cache as the whole cached segment of the
		/// branch the anchor was committed on, which can include that branch's revisions above the
		/// anchor. Below a fork point those belong to another branch, and recording them under this one
		/// would make a later lookup by number - including <see cref="IsOnBranchAsync"/> - answer with a
		/// revision that is not on it. The anchor's first-parent ancestors are on every branch the anchor
		/// is on, so those are safe to record.
		/// </remarks>
		internal void PrimeRevisionNumbersBelowAnchor(string repositoryName, Google.Protobuf.ByteString branchId, IReadOnlyCollection<LoreRPC.Model.V1.RevisionItem> items, Google.Protobuf.ByteString anchorSignature)
		{
			LoreRPC.Model.V1.RevisionItem? anchor = items.FirstOrDefault(x => x.Signature.Equals(anchorSignature));
			if (anchor != null)
			{
				PrimeRevisionNumbers(repositoryName, branchId, items.Where(x => x.Number <= anchor.Number));
			}
		}

		/// <summary>
		/// Resolves a per-branch revision number to its signature via a RevisionList page anchored at
		/// that number.
		/// </summary>
		/// <remarks>
		/// RevisionInfo accepts the same (branch, number) but resolves it by walking the branch from the
		/// tip, one parent at a time - O(tip - N), and past a few hundred thousand revisions it exceeds
		/// Lore's request handler timeout. RevisionList is indexed by skip pointers and a per-segment
		/// cache. Measured ~219k below the tip: 88.8s against 6.4s cold, 0.084s warm.
		///
		/// The page also carries ~100 neighbours, which <see cref="PrimeRevisionNumbers"/> records, so a
		/// burst of nearby numbers collapses onto one walk.
		/// </remarks>
		internal async ValueTask<Google.Protobuf.ByteString> ResolveRevisionNumberAsync(
			IPooledLoreConnection connection,
			string repositoryName,
			Google.Protobuf.ByteString branchId,
			ulong revisionNumber,
			CancellationToken cancellationToken)
		{
			LoreRPC.Revision.V1.RevisionListResponse page;
			try
			{
				page = await connection.RevisionClient.RevisionListAsync(
					new LoreRPC.Revision.V1.RevisionListRequest
					{
						Identifier = new LoreRPC.Model.V1.RevisionIdentifier { BranchId = branchId, Number = revisionNumber },
					},
					cancellationToken: cancellationToken);
			}
			catch (RpcException ex) when (ex.StatusCode == Grpc.Core.StatusCode.NotFound)
			{
				// Same translation RevisionInfoAsync does. Callers catch LoreRevisionNotFoundException to
				// report caller error; a raw RpcException escaping here reaches the client as a 500.
				throw new LoreRevisionNotFoundException($"Revision '{revisionNumber}' not found");
			}

			// Seed the whole page, not just the item asked for: the neighbours are already on the wire.
			PrimeRevisionNumbers(repositoryName, branchId, page.Items);

			foreach (LoreRPC.Model.V1.RevisionItem item in page.Items)
			{
				if (item.Number == revisionNumber && !item.Signature.IsEmpty)
				{
					return item.Signature;
				}
			}

			// The anchor always appears in its own page, so absence means the number does not exist.
			throw new LoreRevisionNotFoundException($"Revision '{revisionNumber}' not found");
		}

		/// <summary>
		/// Tests whether a revision lies on a branch: the branch's revision at the same number must be
		/// the same signature.
		/// </summary>
		/// <remarks>
		/// A revision's number is stored in the revision itself - one more than the highest number among
		/// its parents - so two branches of one repository share numbers up to their fork point and then
		/// assign the same numbers to different revisions. Reading a signature therefore succeeds on any
		/// branch and yields that revision's own number, which is an ordering key on its own branch only.
		/// This is the check that tells the two apart.
		///
		/// A match from the number-to-signature mapping is trusted, so a revision near anything recently
		/// listed costs no round trip; a mismatch is asked again, because a refusal is the costly answer
		/// to get wrong. The check is as current as Lore's lookup by number, and that lookup can lag a
		/// force-push: Lore serves it from a per-segment list cache that a push only rewrites when it
		/// closes the segment again, so for revisions in a segment the rewritten branch has not yet
		/// refilled it answers with the old history.
		/// </remarks>
		internal async ValueTask<bool> IsOnBranchAsync(
			IPooledLoreConnection connection,
			string repositoryName,
			Google.Protobuf.ByteString branchId,
			Google.Protobuf.ByteString signature,
			ulong revisionNumber,
			CancellationToken cancellationToken)
		{
			if (revisionNumber == 0)
			{
				// Number 0 names the tip in a request; no stored revision carries it.
				return false;
			}

			string? numberCacheKey = GetRevisionNumberCacheKey(repositoryName, new LoreRPC.Model.V1.RevisionIdentifier { BranchId = branchId, Number = revisionNumber });
			if (numberCacheKey != null && _revisionNumberCache.TryGetValue(numberCacheKey, out Google.Protobuf.ByteString? mappedSignature) && mappedSignature!.Equals(signature))
			{
				return true;
			}

			Google.Protobuf.ByteString onBranch;
			try
			{
				onBranch = await ResolveRevisionNumberAsync(connection, repositoryName, branchId, revisionNumber, cancellationToken);
			}
			catch (LoreRevisionNotFoundException)
			{
				// No revision on the branch has this number - beyond the tip, or a number the branch
				// skipped at a merge - so the revision cannot be on it.
				return false;
			}
			return onBranch.Equals(signature);
		}

		/// <summary>
		/// Tests whether a revision met walking a branch back from its tip shows that a subscription's
		/// watermark is no longer on the branch.
		/// </summary>
		/// <remarks>
		/// Numbers strictly decrease along a first-parent walk but can skip - a merge takes one more than
		/// the higher of its parents' numbers - so the walk need not meet the watermark's number at all.
		/// What holds on an unrewritten branch is that the first revision at or below that number IS the
		/// watermark. Anything else - a lower number, or a different revision at the same number - means
		/// the history below the tip was rewritten. A watermark with no signature (a bare number) cannot
		/// be checked.
		/// </remarks>
		/// <param name="number">Number of the first revision met at or below the watermark's number</param>
		/// <param name="signature">Signature of that revision</param>
		/// <param name="watermarkNumber">The watermark's number</param>
		/// <param name="watermarkSignature">The watermark's signature, or null if it is not known</param>
		internal static bool IsWatermarkDisplaced(ulong number, Google.Protobuf.ByteString signature, ulong watermarkNumber, Google.Protobuf.ByteString? watermarkSignature)
			=> watermarkSignature != null && number <= watermarkNumber && !(number == watermarkNumber && signature.Equals(watermarkSignature));

		static async Task<LoreRPC.ThinClient.V1.Revision> RevisionInfoAsync(
			IPooledLoreConnection connection,
			LoreRPC.ThinClient.V1.RevisionInfoRequest request,
			string description,
			CancellationToken cancellationToken)
		{
			try
			{
				LoreRPC.ThinClient.V1.RevisionInfoResponse response = await connection.ThinClientClient.RevisionInfoAsync(
					request,
					cancellationToken: cancellationToken);

				if (response.Revision == null)
				{
					throw new LoreRevisionNotFoundException($"Revision '{description}' not found");
				}

				return response.Revision;
			}
			catch (RpcException ex) when (ex.StatusCode == Grpc.Core.StatusCode.NotFound)
			{
				throw new LoreRevisionNotFoundException($"Revision '{description}' not found");
			}
		}

		void AddRevisionToCache(string repositoryName, LoreRPC.ThinClient.V1.Revision revision)
		{
			string cacheKey = $"revision:{repositoryName}:{ToHexString(revision.Signature)}";
			using ICacheEntry entry = _revisionCache.CreateEntry(cacheKey);
			entry.SetValue(revision);
			entry.SetSize(1);
			entry.SetSlidingExpiration(s_revisionCacheDuration);
		}

		/// <summary>
		/// Resolves a preflight commit hash to its branch name for agent workspace configuration.
		/// </summary>
		/// <param name="repositoryName">The Lore repository name</param>
		/// <param name="commitHash">The hex-encoded commit hash</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <returns>The branch name, or null if the commit or its branch cannot be resolved</returns>
		public async Task<string?> ResolvePreflightBranchAsync(
			string repositoryName,
			string commitHash,
			CancellationToken cancellationToken)
		{
			using IPooledLoreConnection connection = await ConnectAsync(cancellationToken);

			LoreRPC.Model.V1.Repository repository = await GetRepositoryAsync(connection, repositoryName, cancellationToken);
			await connection.EnsureMultiresourceTokenAsync(GetResourceId(repository), cancellationToken);

			try
			{
				// RevisionInfo echoes the resolved (branch, number) for any commit, not just branch
				// heads; one more keyed read turns the branch id into its name.
				LoreRPC.ThinClient.V1.Revision revision = await GetRevisionAsync(connection, repositoryName, FromHexString(commitHash), cancellationToken);

				LoreRPC.Revision.V1.BranchGetResponse branchResponse = await connection.RevisionClient.BranchGetAsync(
					new LoreRPC.Revision.V1.BranchGetRequest { Id = revision.Identifier.BranchId },
					cancellationToken: cancellationToken);

				return branchResponse.Branch.Name;
			}
			catch (LoreRevisionNotFoundException)
			{
				_logger.LogDebug("Preflight commit {CommitHash} not found in repository {RepositoryName}", commitHash, repositoryName);
				return null;
			}
			catch (RpcException ex) when (ex.StatusCode == Grpc.Core.StatusCode.NotFound)
			{
				_logger.LogDebug("Branch for preflight commit {CommitHash} not found in repository {RepositoryName}", commitHash, repositoryName);
				return null;
			}
		}

		/// <summary>
		/// Finds or creates a user by their Lore username
		/// </summary>
		public async ValueTask<IUser> FindOrAddUserAsync(string repositoryName, string userName, CancellationToken cancellationToken)
		{
			using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(LoreService)}.{nameof(FindOrAddUserAsync)}");
			span.SetAttribute("repositoryName", repositoryName);
			span.SetAttribute("userName", userName);

			IUser? user = null;

			// Check cache if user caching is enabled
			if (IsUserCachingEnabled && _userCache.TryGetValue((repositoryName, userName), out user))
			{
				return user!;
			}

			// Look up or create user
			user = await _userCollection.FindUserByLoginAsync(userName, cancellationToken);
			if (user == null)
			{
				// Create user with minimal info - Lore doesn't have email/fullname in revision data
				user = await _userCollection.FindOrAddUserByLoginAsync(userName, null, null, cancellationToken);
			}

			// Cache the user if caching is enabled
			if (IsUserCachingEnabled)
			{
				using (ICacheEntry entry = _userCache.CreateEntry((repositoryName, userName)))
				{
					entry.SetValue(user);
					entry.SetSize(1);
					entry.SetAbsoluteExpiration(TimeSpan.FromDays(1.0));
				}
			}

			return user!;
		}

		/// <summary>
		/// Attempts to parse the Robomerge source from commit description
		/// </summary>
		static int? ParseRobomergeSource(string description)
		{
			// #ROBOMERGE-SOURCE: CL 13232051 in //UE5/Release-5.4/... via CL 13232062 via CL 13242953
			Match match = Regex.Match(description, @"^#ROBOMERGE-SOURCE: CL (\d+)", RegexOptions.Multiline);
			if (match.Success)
			{
				return Int32.Parse(match.Groups[1].Value, System.Globalization.CultureInfo.InvariantCulture);
			}
			return null;
		}

		/// <summary>
		/// Attempts to parse the Robomerge owner from commit description
		/// </summary>
		static string? ParseRobomergeOwner(string description)
		{
			// #ROBOMERGE-OWNER: alice.wonder
			Match match = Regex.Match(description, @"^#ROBOMERGE-OWNER:\s*([^@\s]+)", RegexOptions.Multiline);
			if (match.Success)
			{
				return match.Groups[1].Value;
			}
			return null;
		}

		/// <summary>
		/// Attempts to parse the Robomerge author from commit description
		/// </summary>
		static string? ParseRobomergeAuthor(string description)
		{
			Match match = Regex.Match(description, @"^#ROBOMERGE-AUTHOR:\s*([^\s]+)", RegexOptions.Multiline);
			if (match.Success)
			{
				return match.Groups[1].Value;
			}
			return null;
		}

		/// <summary>
		/// Creates a Commit from revision data with proper user lookups
		/// </summary>
		async ValueTask<Commit> CreateCommitAsync(
			StreamConfig streamConfig,
			LoreRPC.ThinClient.V1.Revision revision,
			CancellationToken cancellationToken)
		{
			string description = revision.CommitMessage;
			string author = revision.CreatedBy;

			// Handle Robomerge author attribution
			if (String.Equals(author, "robomerge", StringComparison.OrdinalIgnoreCase))
			{
				string? robomergeAuthor = ParseRobomergeAuthor(description);
				if (robomergeAuthor != null)
				{
					_logger.LogDebug("Changing author of revision {Number} from {Author} to {NewAuthor}", revision.Number, author, robomergeAuthor);
					author = robomergeAuthor;
				}
			}

			string repositoryName = streamConfig.RepositoryName ?? throw new InvalidOperationException($"Stream '{streamConfig.Id}' does not have a RepositoryName configured for Lore");
			IUser authorUser = await FindOrAddUserAsync(repositoryName, author, cancellationToken);
			IUser ownerUser = authorUser;

			// Check for Robomerge owner
			string? owner = ParseRobomergeOwner(description);
			if (owner != null)
			{
				ownerUser = await FindOrAddUserAsync(repositoryName, owner, cancellationToken);
			}

			// The Robomerge source is a Perforce changelist in the source stream, which has no Lore
			// identity to map to, so OriginalCommitId falls back to this commit's own identity. The
			// parse is still invoked (and covered by RobomergeParsingTests) so the helper stays live
			// for when cross-VCS original-commit mapping exists; discarding the result here is
			// deliberate, not an oversight.
			_ = ParseRobomergeSource(description);

			string hashString = ToHexString(revision.Signature);
			string? parentHash = revision.ParentSelf != null ? ToHexString(revision.ParentSelf.Signature) : null;
			DateTime dateTime = DateTimeOffset.FromUnixTimeMilliseconds((long)revision.Timestamp).UtcDateTime;

			return new Commit(
				this,
				streamConfig,
				revision.Number,
				hashString,
				hashString,
				parentHash,
				authorUser.Id,
				ownerUser.Id,
				description,
				dateTime);
		}

		/// <summary>
		/// Safely converts a Lore per-branch revision number (ulong) to a CommitIdWithOrder order (int).
		/// Throws if the value exceeds Int32.MaxValue.
		/// </summary>
		internal static int ToOrder(ulong revisionNumber)
		{
			if (revisionNumber > Int32.MaxValue)
			{
				throw new OverflowException($"Revision number {revisionNumber} exceeds maximum supported value ({Int32.MaxValue})");
			}
			return (int)revisionNumber;
		}

		/// <summary>
		/// Filters one RevisionList page to the requested per-branch number range. The anchor is
		/// guaranteed to appear somewhere in the page but not necessarily first — the server may
		/// align pages on cached-segment boundaries and return items both newer and older than the
		/// anchor — so every item is range-checked by its number. Pages overlap at the cursor
		/// anchor, so items at or above <paramref name="lastYieldedNumber"/> are dropped as
		/// already seen.
		/// </summary>
		/// <returns>The in-range items and whether the page crossed below the min bound (items
		/// within a page are newest-to-oldest, so everything after that point is older still)</returns>
		internal static (List<LoreRPC.Model.V1.RevisionItem> Items, bool PastMinBound) FilterRevisionListPage(
			IEnumerable<LoreRPC.Model.V1.RevisionItem> items,
			ulong? lastYieldedNumber,
			ulong? minOrder,
			bool includeMinCommit,
			ulong? maxOrder,
			bool includeMaxCommit)
		{
			List<LoreRPC.Model.V1.RevisionItem> result = new List<LoreRPC.Model.V1.RevisionItem>();
			foreach (LoreRPC.Model.V1.RevisionItem item in items)
			{
				if (lastYieldedNumber.HasValue && item.Number >= lastYieldedNumber.Value)
				{
					continue;
				}
				if (maxOrder.HasValue && (item.Number > maxOrder.Value || (item.Number == maxOrder.Value && !includeMaxCommit)))
				{
					continue;
				}
				if (minOrder.HasValue && (item.Number < minOrder.Value || (item.Number == minOrder.Value && !includeMinCommit)))
				{
					return (result, true);
				}
				result.Add(item);
			}
			return (result, false);
		}

		/// <summary>
		/// The paths a single RevisionDiff record contributes to a commit's changed-file list.
		/// </summary>
		/// <remarks>
		/// <see cref="LoreRPC.ThinClient.V1.Action.Keep"/> on a file node is NOT "unchanged", despite
		/// what the proto comment on the enum value says: it is Lore's action for an ordinary in-place
		/// edit. The diff walk only emits a node at all when it is modified, staged, dirty or renamed
		/// (lore-revision <c>state/diff.rs</c>), and the wire mapping folds <c>FileAction::Keep</c> onto
		/// <c>Action.KEEP</c> rather than widening the enum (lore-server
		/// <c>grpc/thinclient/v1/helpers.rs</c>: "Report a modification rather than widen the wire
		/// enum"). Filtering Keep out therefore discards the majority case and leaves commit-tag
		/// filtering matching nothing at all.
		///
		/// MOVE and COPY also carry <c>path_from</c>. Commit-tag filters and issue file matching are
		/// path-based, so a rename out of a filtered directory has to be visible on both sides.
		/// </remarks>
		internal static IEnumerable<string> GetChangedPaths(LoreRPC.ThinClient.V1.DiffChange change)
		{
			if (change.NodeType == LoreRPC.ThinClient.V1.NodeType.Directory)
			{
				yield break;
			}

			yield return change.Path;

			if (change.PathFrom.Length > 0 && !String.Equals(change.PathFrom, change.Path, StringComparison.Ordinal))
			{
				yield return change.PathFrom;
			}
		}

		/// <summary>
		/// Lists the files a commit changed relative to its self parent, via a RevisionDiff stream.
		/// </summary>
		/// <returns>The changed file paths (up to maxFiles) and whether the list is complete</returns>
		internal async Task<(IReadOnlyList<string> Files, bool HasAllFiles)> GetCommitChangedFilesAsync(
			StreamConfig streamConfig,
			string signatureHex,
			string? parentSignatureHex,
			int maxFiles,
			CancellationToken cancellationToken)
		{
			string repositoryName = streamConfig.RepositoryName ?? throw new InvalidOperationException($"Stream '{streamConfig.Id}' does not have a RepositoryName configured for Lore");

			using IPooledLoreConnection connection = await ConnectAsync(cancellationToken);
			LoreRPC.Model.V1.Repository repository = await GetRepositoryAsync(connection, repositoryName, cancellationToken);
			await connection.EnsureMultiresourceTokenAsync(GetResourceId(repository), cancellationToken);

			LoreRPC.ThinClient.V1.RevisionDiffRequest request = new LoreRPC.ThinClient.V1.RevisionDiffRequest
			{
				SignatureTo = FromHexString(signatureHex),
				// A branch-root revision has no self parent; the zero signature diffs against the
				// empty tree, listing every path as added.
				SignatureFrom = parentSignatureHex != null ? FromHexString(parentSignatureHex) : Google.Protobuf.ByteString.CopyFrom(new byte[32]),
			};

			List<string> files = new List<string>();
			bool hasAllFiles = true;
			try
			{
				using AsyncServerStreamingCall<LoreRPC.ThinClient.V1.RevisionDiffResponse> call = connection.ThinClientClient.RevisionDiff(
					request,
					cancellationToken: cancellationToken);

				await foreach (LoreRPC.ThinClient.V1.RevisionDiffResponse response in call.ResponseStream.ReadAllAsync(cancellationToken))
				{
					if (response.PayloadCase != LoreRPC.ThinClient.V1.RevisionDiffResponse.PayloadOneofCase.Change)
					{
						continue;
					}

					foreach (string path in GetChangedPaths(response.Change))
					{
						if (files.Count >= maxFiles)
						{
							hasAllFiles = false;
							break;
						}
						files.Add(path);
					}

					if (!hasAllFiles)
					{
						break;
					}
				}
			}
			catch (RpcException ex)
			{
				// Do not degrade to an empty diff: an empty changed-file list is indistinguishable
				// from "this commit touched nothing", which silently clears every commit tag and
				// makes tag-filtered schedules stop firing. Fail so the caller retries.
				_logger.LogWarning(ex, "Failed to fetch changed files for revision {Revision}", signatureHex);
				throw new LoreServiceException($"Failed to fetch changed files for revision '{signatureHex}'", ex);
			}

			return (files, hasAllFiles);
		}

		/// <inheritdoc/>
		public virtual ICommitCollection GetCommits(StreamConfig streamConfig)
		{
			return new CommitSource(this, streamConfig, _logger);
		}

		/// <summary>
		/// Immutable snapshot of the repository cache. Swapped atomically to avoid partial reads during refresh.
		/// </summary>
		sealed class RepositoryCacheSnapshot
		{
			public static readonly RepositoryCacheSnapshot Empty = new(new Dictionary<string, LoreRPC.Model.V1.Repository>(), DateTime.MinValue);

			readonly Dictionary<string, LoreRPC.Model.V1.Repository> _repositories;

			public DateTime Expiry { get; }

			public RepositoryCacheSnapshot(Dictionary<string, LoreRPC.Model.V1.Repository> repositories, DateTime expiry)
			{
				_repositories = repositories;
				Expiry = expiry;
			}

			public bool TryGetValue(string name, [System.Diagnostics.CodeAnalysis.NotNullWhen(true)] out LoreRPC.Model.V1.Repository? repository)
				=> _repositories.TryGetValue(name, out repository);
		}

		/// <summary>
		/// Represents a single commit from Lore VCS
		/// </summary>
		protected sealed class Commit : ICommit
		{
			readonly LoreService _owner;
			readonly StreamConfig _streamConfig;

			/// <inheritdoc/>
			public StreamId StreamId => _streamConfig.Id;

			/// <summary>
			/// Hex-encoded hash of the revision
			/// </summary>
			public string Hash { get; }

			/// <summary>
			/// Per-branch revision number. An ordering key within the branch, never an identity —
			/// two branches can hold different commits with the same number.
			/// </summary>
			public ulong Number { get; }

			// Identity is the signature; the per-branch number rides along as the ordering key only.
			// Do NOT collapse these to one value: Name must stay globally unique so that anything
			// keyed on a commit id (issue suspects, preflight lookups, cache keys) cannot conflate
			// two branches, while Order must stay the branch-local number because every Mongo range
			// query and index in Build sorts on it.
			CommitIdWithOrder ICommit.Id => new CommitIdWithOrder(Hash, ToOrder(Number));

			/// <summary>
			/// Hash of the original revision (before Robomerge)
			/// </summary>
			public string OriginalHash { get; }
			CommitIdWithOrder ICommit.OriginalCommitId => new CommitIdWithOrder(OriginalHash, ToOrder(Number));

			/// <summary>
			/// Hex-encoded hash of the self parent, or null for a branch root
			/// </summary>
			public string? ParentHash { get; }

			/// <inheritdoc/>
			public UserId AuthorId { get; }
			/// <inheritdoc/>
			public UserId OwnerId { get; }
			/// <inheritdoc/>
			public string Description { get; }
			/// <inheritdoc/>
			public string BasePath { get; } = String.Empty;
			/// <inheritdoc/>
			public DateTime DateUtc { get; }

			// Lazy-loaded file list
			IReadOnlyList<string> _files = Array.Empty<string>();
			bool _hasAllFiles;
			int _fetchedCap;

			/// <summary>
			/// Constructor
			/// </summary>
			public Commit(
				LoreService owner,
				StreamConfig streamConfig,
				ulong number,
				string hash,
				string originalHash,
				string? parentHash,
				UserId authorId,
				UserId ownerId,
				string description,
				DateTime dateUtc)
			{
				_owner = owner;
				_streamConfig = streamConfig;
				Number = number;
				Hash = hash;
				OriginalHash = originalHash;
				ParentHash = parentHash;
				AuthorId = authorId;
				OwnerId = ownerId;
				Description = description;
				DateUtc = dateUtc;
			}

			/// <summary>
			/// Sets the files for this commit (used when files are loaded from revision data)
			/// </summary>
			public void SetFiles(IReadOnlyList<string> files, bool hasAllFiles)
			{
				_files = files;
				_hasAllFiles = hasAllFiles;
			}

			/// <inheritdoc/>
			public async ValueTask<IReadOnlyList<CommitTag>> GetTagsAsync(CancellationToken cancellationToken)
			{
				List<CommitTag> commitTags = new List<CommitTag>();
				foreach (CommitTagConfig commitTagConfig in _streamConfig.GetAllCommitTags())
				{
					if (_streamConfig.TryGetCommitTagFilter(commitTagConfig.Name, out FileFilter? filter) && await MatchesFilterAsync(filter, cancellationToken))
					{
						commitTags.Add(commitTagConfig.Name);
					}
				}
				return commitTags;
			}

			/// <inheritdoc/>
			public async ValueTask<bool> MatchesFilterAsync(FileFilter filter, CancellationToken cancellationToken)
			{
				int maxFiles = MaxFiles;
				int prevCount = -1;
				for (;;)
				{
					// Query the files up to the current maximum
					IReadOnlyList<string> files = await GetFilesAsync(maxFiles, null, cancellationToken);
					if (filter.ApplyTo(files).Any())
					{
						return true;
					}

					// If we've already got the full file list for this change, don't need to query any more
					if (_hasAllFiles || files.Count == prevCount)
					{
						return false;
					}

					// Query more files next time
					prevCount = files.Count;
					maxFiles = Math.Max(files.Count, maxFiles) * 10;
				}
			}

			/// <inheritdoc/>
			public async ValueTask<IReadOnlyList<string>> GetFilesAsync(int? minFiles, int? maxFiles, CancellationToken cancellationToken)
			{
				// Re-fetch with a wider cap when the caller asks for more than the cap we last used.
				// MatchesFilterAsync widens its window when a filter finds no match in the fetched
				// slice, so latching after a single attempt would silently limit tag filtering to the
				// first MaxFiles paths of a large commit and report "no match" for the rest.
				int requestedCap = Math.Max(minFiles ?? 0, MaxFiles);
				if (!_hasAllFiles && requestedCap > _fetchedCap)
				{
					(IReadOnlyList<string> files, bool hasAllFiles) = await _owner.GetCommitChangedFilesAsync(_streamConfig, Hash, ParentHash, requestedCap, cancellationToken);
					_fetchedCap = requestedCap;
					SetFiles(files, hasAllFiles);
				}

				IReadOnlyList<string> result = _files;
				if (maxFiles.HasValue && result.Count > maxFiles.Value)
				{
					result = result.Take(maxFiles.Value).ToArray();
				}

				return result;
			}
		}

		/// <summary>
		/// Implementation of <see cref="ICommitCollection"/> to return commits from a particular stream
		/// </summary>
		protected class CommitSource : ICommitCollection
		{
			/// <summary>
			/// The owning Lore service
			/// </summary>
			protected LoreService LoreService { get; }

			/// <summary>
			/// Configuration for the stream
			/// </summary>
			protected StreamConfig StreamConfig { get; }

			/// <summary>
			/// Logger instance
			/// </summary>
			protected ILogger Logger { get; }

			/// <summary>
			/// Constructor
			/// </summary>
			public CommitSource(LoreService loreService, StreamConfig streamConfig, ILogger logger)
			{
				LoreService = loreService;
				StreamConfig = streamConfig;
				Logger = logger;
			}

			/// <summary>
			/// Makes <see cref="SubscribeAsync"/> throw <see cref="LoreBranchRewrittenException"/> when its
			/// watermark leaves the branch, instead of logging and resuming from the tip.
			/// </summary>
			/// <remarks>
			/// For the commit cache's replicator, which has to discard what it stored for the old branch
			/// history and so needs to know. Other subscribers lose nothing they can act on by resuming.
			/// </remarks>
			internal bool ThrowOnBranchRewrite { get; set; }

			/// <summary>
			/// Tests whether a commit lies on this stream's branch. See
			/// <see cref="LoreService.IsOnBranchAsync(IPooledLoreConnection, string, Google.Protobuf.ByteString, Google.Protobuf.ByteString, ulong, CancellationToken)"/>.
			/// </summary>
			/// <remarks>
			/// A commit whose name is not a signature is treated as on the branch: a revision number or
			/// branch name already resolved against the stream's branch, so there is nothing to compare.
			/// </remarks>
			internal async ValueTask<bool> IsOnBranchAsync(CommitIdWithOrder commitId, CancellationToken cancellationToken)
			{
				if (!IsRevisionHash(commitId.Name))
				{
					return true;
				}

				string repositoryName = GetRepositoryName();

				using IPooledLoreConnection connection = await LoreService.ConnectAsync(cancellationToken);
				LoreRPC.Model.V1.Repository repository = await LoreService.GetRepositoryAsync(connection, repositoryName, cancellationToken);
				await connection.EnsureMultiresourceTokenAsync(GetResourceId(repository), cancellationToken);
				Google.Protobuf.ByteString branchId = await GetBranchIdAsync(connection, repository, cancellationToken);

				return await LoreService.IsOnBranchAsync(connection, repositoryName, branchId, FromHexString(commitId.Name), (ulong)commitId.Order, cancellationToken);
			}

			string GetRepositoryName()
				=> StreamConfig.RepositoryName ?? throw new InvalidOperationException($"Stream '{StreamConfig.Id}' does not have a RepositoryName configured for Lore");

			/// <inheritdoc/>
			public Task<CommitIdWithOrder> CreateNewAsync(string path, string description, CancellationToken cancellationToken = default)
			{
				// TODO: Implement creating new revisions when Lore supports it
				// For now, Lore is read-only from Horde's perspective
				throw new NotSupportedException("Creating new commits is not yet supported for Lore repositories");
			}

			/// <inheritdoc/>
			public virtual async Task<ICommit> GetAsync(CommitId commitId, CancellationToken cancellationToken = default)
			{
				string repositoryName = GetRepositoryName();

				using IPooledLoreConnection connection = await LoreService.ConnectAsync(cancellationToken);
				LoreRPC.Model.V1.Repository repository = await LoreService.GetRepositoryAsync(connection, repositoryName, cancellationToken);
				await connection.EnsureMultiresourceTokenAsync(GetResourceId(repository), cancellationToken);

				// A malformed or unresolvable commit id is caller error, not a server fault. The
				// ICommitCollection contract signals it with CommitCollectionException, which callers
				// such as JobsController's preflight lookup translate into 400; letting an
				// ArgumentException or a raw Lore*NotFoundException escape instead surfaces as 502.
				LoreRPC.ThinClient.V1.Revision revision;
				try
				{
					switch (ClassifyCommitId(commitId.Name, out ulong revisionNumber))
					{
						case LoreCommitIdKind.Signature:
							// Signatures resolve as a direct content-addressed read, on any branch. That
							// is deliberate - a preflight lives on a personal branch, not the stream's -
							// but it means the resolved commit's Order is that OTHER branch's number, and
							// so is not a valid ordering key in this stream. A preflight is stored in
							// PreflightCommitName with no order at all; GetOrderedAsync, and FindAsync for a
							// bare-hash bound, check the revision is on the stream's branch.
							revision = await LoreService.GetRevisionAsync(connection, repositoryName, FromHexString(commitId.Name), cancellationToken);
							break;

						case LoreCommitIdKind.RevisionNumber:
							// A bare number is user input; the only well-defined reading is "revision N on
							// the stream's branch". Everything downstream carries the resolved hash.
							Google.Protobuf.ByteString branchId = await GetBranchIdAsync(connection, repository, cancellationToken);
							revision = await LoreService.GetRevisionAsync(
								connection,
								repositoryName,
								new LoreRPC.Model.V1.RevisionIdentifier { BranchId = branchId, Number = revisionNumber },
								cancellationToken);
							break;

						case LoreCommitIdKind.BranchName:
							// A snapshot, not a reference: JobsController overwrites the request's
							// PreflightCommitId with what comes back, pinning the job to the commit the
							// branch held at creation. Passing branch@HEAD to the driver would instead
							// re-resolve per lease, letting two batches build different commits.
							Google.Protobuf.ByteString headSignature = await GetBranchHeadAsync(connection, repository, commitId.Name, cancellationToken);
							revision = await LoreService.GetRevisionAsync(connection, repositoryName, headSignature, cancellationToken);
							break;

						default:
							throw new CommitCollectionException($"Invalid commit id '{commitId.Name}' for Lore stream '{StreamConfig.Id}': expected a 64-character revision hash, a numeric revision number, or a branch name", null);
					}
				}
				catch (LoreRevisionNotFoundException ex)
				{
					throw new CommitCollectionException($"Commit '{commitId.Name}' does not exist in Lore stream '{StreamConfig.Id}'", ex);
				}
				catch (LoreBranchNotFoundException ex)
				{
					throw new CommitCollectionException($"Cannot resolve commit '{commitId.Name}' in Lore stream '{StreamConfig.Id}': {ex.Message}", ex);
				}

				return await LoreService.CreateCommitAsync(StreamConfig, revision, cancellationToken);
			}

			/// <inheritdoc/>
			public virtual async ValueTask<CommitIdWithOrder> GetOrderedAsync(CommitId commitId, CancellationToken cancellationToken = default)
			{
				// Anything carrying an order was already resolved against the branch
				if (commitId is CommitIdWithOrder ordered && ordered.Order > 0)
				{
					return ordered;
				}

				// A bare name has no order yet. Resolve through GetAsync, which accepts either a
				// revision number or a signature and returns the commit with both populated.
				ICommit commit = await GetAsync(commitId, cancellationToken);

				// A number was read off this stream's branch, so its order is valid here. A signature
				// or a branch name can name a revision on another branch, whose number is an ordering
				// key there only: compared against this stream's commits it orders against unrelated
				// revisions. Refuse it rather than hand back an order that means nothing in this stream.
				if (ClassifyCommitId(commitId.Name, out _) != LoreCommitIdKind.RevisionNumber)
				{
					bool onBranch;
					try
					{
						onBranch = await IsOnBranchAsync(commit.Id, cancellationToken);
					}
					catch (LoreBranchNotFoundException ex)
					{
						throw new CommitCollectionException($"Cannot resolve commit '{commitId.Name}' in Lore stream '{StreamConfig.Id}': {ex.Message}", ex);
					}

					if (!onBranch)
					{
						throw new CommitNotInStreamException($"Commit '{commitId.Name}' is not on the branch of Lore stream '{StreamConfig.Id}', so it has no order in that stream");
					}
				}
				return commit.Id;
			}

			/// <summary>
			/// Cache key for a resolved branch id. Keyed by repository as well as branch name, since
			/// the same branch name exists independently in every repository.
			/// </summary>
			static string GetBranchIdCacheKey(string repositoryName, string branchName)
				=> $"branchid:{repositoryName}:{branchName}";

			/// <summary>
			/// Drops this stream's cached branch id. A branch id is stable for the life of the name,
			/// but a branch deleted and recreated upstream gets a new id, and the cached tombstone
			/// then makes every call fail NotFound until the TTL expires. Callers that see NotFound
			/// invalidate rather than wait it out.
			/// </summary>
			void InvalidateBranchId()
			{
				string? repositoryName = StreamConfig.RepositoryName;
				string? branchName = StreamConfig.DefaultBranchName;
				if (repositoryName != null && branchName != null)
				{
					LoreService._branchIdCache.Remove(GetBranchIdCacheKey(repositoryName, branchName));
				}
			}

			/// <summary>
			/// Resolves the branch id for this stream. The repository's default branch id is free —
			/// it rides the cached Repository record; a named non-default branch costs one keyed
			/// BranchGet, cached for the repository cache duration (a branch id is stable for the
			/// life of the name).
			/// </summary>
			async Task<Google.Protobuf.ByteString> GetBranchIdAsync(
				IPooledLoreConnection connection,
				LoreRPC.Model.V1.Repository repository,
				CancellationToken cancellationToken)
			{
				string branchName = StreamConfig.DefaultBranchName ?? repository.DefaultBranchName;
				if (String.Equals(branchName, repository.DefaultBranchName, StringComparison.Ordinal))
				{
					return repository.DefaultBranchId;
				}

				string cacheKey = GetBranchIdCacheKey(repository.Name, branchName);
				if (LoreService._branchIdCache.TryGetValue(cacheKey, out Google.Protobuf.ByteString? cachedId))
				{
					return cachedId!;
				}

				LoreRPC.Model.V1.Branch branch;
				try
				{
					LoreRPC.Revision.V1.BranchGetResponse response = await connection.RevisionClient.BranchGetAsync(
						new LoreRPC.Revision.V1.BranchGetRequest { Name = branchName },
						cancellationToken: cancellationToken);
					branch = response.Branch;
				}
				catch (RpcException ex) when (ex.StatusCode == Grpc.Core.StatusCode.NotFound)
				{
					throw new LoreBranchNotFoundException($"Branch '{branchName}' not found in repository '{repository.Name}'");
				}

				using (ICacheEntry entry = LoreService._branchIdCache.CreateEntry(cacheKey))
				{
					entry.AbsoluteExpirationRelativeToNow = s_repositoryCacheDuration;
					entry.Value = branch.Id;
				}

				return branch.Id;
			}

			/// <summary>
			/// Resolves a branch name to the signature of its current tip. Never cached, unlike the
			/// branch id: the tip is the one thing that moves, and a stale one resolves to the wrong
			/// commit.
			/// </summary>
			async Task<Google.Protobuf.ByteString> GetBranchHeadAsync(
				IPooledLoreConnection connection,
				LoreRPC.Model.V1.Repository repository,
				string branchName,
				CancellationToken cancellationToken)
			{
				LoreRPC.Model.V1.Branch branch;
				try
				{
					// Lookup by name resolves live branches only; a tombstoned name is not a preflight target.
					LoreRPC.Revision.V1.BranchGetResponse response = await connection.RevisionClient.BranchGetAsync(
						new LoreRPC.Revision.V1.BranchGetRequest { Name = branchName },
						cancellationToken: cancellationToken);
					branch = response.Branch;
				}
				catch (RpcException ex) when (ex.StatusCode == Grpc.Core.StatusCode.NotFound)
				{
					throw new LoreBranchNotFoundException($"Branch '{branchName}' not found in repository '{repository.Name}'");
				}

				if (branch.Latest.IsEmpty)
				{
					// The branch exists but nothing has been pushed to it, so say that rather than let
					// the caller report a missing commit.
					throw new CommitCollectionException($"Branch '{branchName}' in Lore stream '{StreamConfig.Id}' has no revisions", null);
				}

				return branch.Latest;
			}

			/// <inheritdoc/>
			public virtual async IAsyncEnumerable<ICommit> FindAsync(
				CommitId? minCommitId = null,
				bool includeMinCommit = true,
				CommitId? maxCommitId = null,
				bool includeMaxCommit = true,
				int? maxResults = null,
				IReadOnlyList<CommitTag>? tags = null,
				CommitSortOrder sortOrder = CommitSortOrder.Descending,
				[EnumeratorCancellation] CancellationToken cancellationToken = default)
			{
				if (sortOrder == CommitSortOrder.Descending)
				{
					await foreach (ICommit commit in FindDescendingAsync(minCommitId, includeMinCommit, maxCommitId, includeMaxCommit, maxResults, tags, cancellationToken))
					{
						yield return commit;
					}
					yield break;
				}

				// RevisionList only walks newest-to-oldest from an anchor, so ascending order means
				// buffering the window and reversing it. maxResults must NOT be pushed into the
				// descending walk: with a limit, ascending has to return the OLDEST n to match the
				// ICommitCollection contract (Perforce implements it as p4 changes -m n with
				// ChangesOptions.Reverse), and capping the descending walk would keep the newest n
				// instead. IssueService's bidirectional suspect query depends on this - it asks for
				// the commits nearest lastSuccess, and getting the newest half twice collapses the
				// query back to one direction.
				List<ICommit> newestFirst = new List<ICommit>();
				await foreach (ICommit commit in FindDescendingAsync(minCommitId, includeMinCommit, maxCommitId, includeMaxCommit, null, tags, cancellationToken))
				{
					newestFirst.Add(commit);
				}

				int limit = maxResults ?? Int32.MaxValue;
				int yielded = 0;
				for (int idx = newestFirst.Count - 1; idx >= 0 && yielded < limit; idx--)
				{
					yield return newestFirst[idx];
					yielded++;
				}
			}

			/// <summary>
			/// Walks the commit window newest-first, the only order the RevisionList wire supports.
			/// </summary>
			async IAsyncEnumerable<ICommit> FindDescendingAsync(
				CommitId? minCommitId,
				bool includeMinCommit,
				CommitId? maxCommitId,
				bool includeMaxCommit,
				int? maxResults,
				IReadOnlyList<CommitTag>? tags,
				[EnumeratorCancellation] CancellationToken cancellationToken)
			{
				using TelemetrySpan span = LoreService._tracer.StartActiveSpan($"{nameof(LoreService)}.{nameof(CommitSource)}.{nameof(FindAsync)}");
				span.SetAttribute("stream", StreamConfig.Name);
				span.SetAttribute("minChange", minCommitId?.Name);
				span.SetAttribute("maxChange", maxCommitId?.Name);
				span.SetAttribute("maxResults", maxResults ?? -1);

				string repositoryName = GetRepositoryName();

				using IPooledLoreConnection connection = await LoreService.ConnectAsync(cancellationToken);
				LoreRPC.Model.V1.Repository repository = await LoreService.GetRepositoryAsync(connection, repositoryName, cancellationToken);
				await connection.EnsureMultiresourceTokenAsync(GetResourceId(repository), cancellationToken);
				Google.Protobuf.ByteString branchId = await GetBranchIdAsync(connection, repository, cancellationToken);

				// Resolve each bound to its per-branch number up front. Bounds normally arrive as a
				// CommitIdWithOrder whose Order is already the number, and that order is trusted; a bare
				// hash costs one cached RevisionInfo plus the branch check; a bare number is already the
				// ordering key. Null means the bound names no revision on this stream's branch.
				async ValueTask<ulong?> ResolveOrderAsync(CommitId commitId)
				{
					if (commitId is CommitIdWithOrder withOrder && withOrder.Order > 0)
					{
						return (ulong)withOrder.Order;
					}
					if (UInt64.TryParse(commitId.Name, out ulong number))
					{
						return number;
					}
					if (IsRevisionHash(commitId.Name))
					{
						// A bare hash reads on any branch and carries its own branch's number, so check
						// it is on this one; otherwise the range would be cut at an unrelated revision
						// that happens to share the number. Not found means another repository.
						LoreRPC.ThinClient.V1.Revision revision;
						try
						{
							revision = await LoreService.GetRevisionAsync(connection, repositoryName, FromHexString(commitId.Name), cancellationToken);
						}
						catch (LoreRevisionNotFoundException)
						{
							return null;
						}
						if (!await LoreService.IsOnBranchAsync(connection, repositoryName, branchId, revision.Signature, revision.Number, cancellationToken))
						{
							return null;
						}
						return revision.Number;
					}
					throw new ArgumentException($"Invalid commit id '{commitId.Name}' for Lore stream '{StreamConfig.Id}': expected a 64-character revision hash or a numeric revision number");
				}

				ulong? minOrder = null;
				if (minCommitId != null)
				{
					minOrder = await ResolveOrderAsync(minCommitId);
					if (minOrder == null)
					{
						Logger.LogDebug("Lore commit query on stream {StreamId}: lower bound {CommitId} is not on the stream's branch; returning empty", StreamConfig.Id, minCommitId);
						yield break;
					}
				}

				ulong? maxOrder = null;
				if (maxCommitId != null)
				{
					maxOrder = await ResolveOrderAsync(maxCommitId);
					if (maxOrder == null)
					{
						Logger.LogDebug("Lore commit query on stream {StreamId}: upper bound {CommitId} is not on the stream's branch; returning empty", StreamConfig.Id, maxCommitId);
						yield break;
					}
				}

				// Anchor the first page at the max bound when there is one (its signature if we have
				// it, else its per-branch identifier), otherwise at the branch tip.
				LoreRPC.Revision.V1.RevisionListRequest request = new LoreRPC.Revision.V1.RevisionListRequest();
				if (maxCommitId != null && IsRevisionHash(maxCommitId.Name))
				{
					request.Signature = FromHexString(maxCommitId.Name);
				}
				else
				{
					request.Identifier = new LoreRPC.Model.V1.RevisionIdentifier { BranchId = branchId, Number = maxOrder ?? 0 };
				}

				// Tag filtering loads a file diff per scanned commit, so it gets a tighter cap.
				bool filterByTags = tags != null && tags.Count > 0;
				int scanCap = filterByTags ? 2000 : 10000;
				int scanned = 0;

				int remaining = maxResults ?? Int32.MaxValue;
				ulong? lastYieldedNumber = null; // pages overlap at the cursor anchor; only walk strictly downward
				Google.Protobuf.ByteString? cursor = null; // last backward cursor, to detect non-progress
				bool reachedEnd = false;

				// Detail fetches fan out per page under a small concurrency bound; the revision
				// cache makes overlapping dashboard pages and poll windows cheap after first touch.
				using SemaphoreSlim detailSemaphore = new SemaphoreSlim(8, 8);

				async Task<LoreRPC.ThinClient.V1.Revision> FetchDetailAsync(LoreRPC.Model.V1.RevisionItem item)
				{
					await detailSemaphore.WaitAsync(cancellationToken);
					try
					{
						return await LoreService.GetRevisionAsync(connection, repositoryName, item.Signature, cancellationToken);
					}
					finally
					{
						detailSemaphore.Release();
					}
				}

				while (!reachedEnd && remaining > 0)
				{
					LoreRPC.Revision.V1.RevisionListResponse page = await connection.RevisionClient.RevisionListAsync(
						request,
						cancellationToken: cancellationToken);

					// Seed the number-to-signature mapping from the whole page, not just the in-range
					// slice: an overlapping later query will resolve its bounds without a round trip. A
					// page anchored at a signature only proves the revisions at and below the anchor.
					if (request.Signature.IsEmpty)
					{
						LoreService.PrimeRevisionNumbers(repositoryName, branchId, page.Items);
					}
					else
					{
						LoreService.PrimeRevisionNumbersBelowAnchor(repositoryName, branchId, page.Items, request.Signature);
					}

					(List<LoreRPC.Model.V1.RevisionItem> pageItems, bool pastMinBound) = FilterRevisionListPage(page.Items, lastYieldedNumber, minOrder, includeMinCommit, maxOrder, includeMaxCommit);
					reachedEnd |= pastMinBound;

					scanned += page.Items.Count;

					// Without tag filtering every item yields, so anything past the result limit
					// would be wasted detail fetches.
					if (!filterByTags && pageItems.Count > remaining)
					{
						pageItems.RemoveRange(remaining, pageItems.Count - remaining);
					}

					Task<LoreRPC.ThinClient.V1.Revision>[] detailTasks = pageItems.Select(FetchDetailAsync).ToArray();
					try
					{
						foreach (Task<LoreRPC.ThinClient.V1.Revision> detailTask in detailTasks)
						{
							LoreRPC.ThinClient.V1.Revision revision = await detailTask;
							Commit commit = await LoreService.CreateCommitAsync(StreamConfig, revision, cancellationToken);
							lastYieldedNumber = revision.Number;

							if (filterByTags)
							{
								IReadOnlyList<CommitTag> commitTags = await commit.GetTagsAsync(cancellationToken);
								if (!commitTags.Intersect(tags!).Any())
								{
									continue;
								}
							}

							yield return commit;
							if (--remaining <= 0)
							{
								break;
							}
						}
					}
					finally
					{
						// Let outstanding detail fetches finish before the pooled connection is
						// released; failures here have either been observed by the loop above or
						// belong to results the caller no longer wants.
						try
						{
							await Task.WhenAll(detailTasks);
						}
						catch (Exception)
						{
							// Ignored — see above
						}
					}

					if (reachedEnd || remaining <= 0)
					{
						break;
					}
					if (scanned >= scanCap)
					{
						Logger.LogWarning("Lore commit search on stream {StreamId} truncated after scanning {Count} revisions (cap {Cap}); narrow the commit range or lower maxResults", StreamConfig.Id, scanned, scanCap);
						break;
					}
					if (!page.HasSignatureBackward)
					{
						// Branch root reached
						break;
					}

					// Every cap above counts items, so a page that returns no items but does return a
					// backward cursor would leave the caps untouched and spin here forever. This runs
					// on the job-creation and schedule-tick paths, so require the cursor to advance.
					if (cursor != null && page.SignatureBackward.Equals(cursor))
					{
						Logger.LogWarning("Lore RevisionList cursor did not advance for stream {StreamId} (signature {Signature}); ending the scan", StreamConfig.Id, ToHexString(page.SignatureBackward));
						break;
					}

					cursor = page.SignatureBackward;
					request = new LoreRPC.Revision.V1.RevisionListRequest { Signature = page.SignatureBackward };
				}
			}

			/// <inheritdoc/>
			public virtual async IAsyncEnumerable<ICommit> SubscribeAsync(
				CommitId minCommitId,
				IReadOnlyList<CommitTag>? tags = null,
				[EnumeratorCancellation] CancellationToken cancellationToken = default)
			{
				// Per-branch order is exactly what a single-branch subscription needs for its
				// watermark; the branch never changes within one subscription. The watermark's
				// signature rides along because the number alone cannot tell a branch that has not
				// moved from one that was rewritten upstream - reset, force-pushed, or deleted and
				// recreated - and now holds different revisions under the same numbers.
				ulong minNumber = 0;
				Google.Protobuf.ByteString? watermarkSignature = null;
				bool resolveWatermark = false;
				if (minCommitId is CommitIdWithOrder ordered && ordered.Order > 0)
				{
					minNumber = (ulong)ordered.Order;
					if (IsRevisionHash(ordered.Name))
					{
						watermarkSignature = FromHexString(ordered.Name);
					}
				}
				else
				{
					switch (ClassifyCommitId(minCommitId.Name, out ulong number))
					{
						case LoreCommitIdKind.RevisionNumber:
							// Number 0 is a watermark below the first revision.
							minNumber = number;
							break;

						case LoreCommitIdKind.Signature:
							// A signature with no order, which is how a commit id persisted through the
							// Mongo serializer reads back (it stores the name only). Starting from 0 here
							// would replay up to MaxGapRevisions commits, so resolve its number on the
							// first poll.
							watermarkSignature = FromHexString(minCommitId.Name);
							resolveWatermark = true;
							break;
					}
				}

				string repositoryName = GetRepositoryName();
				string? lastTipHex = null;

				for (; ; )
				{
					List<Commit> pendingCommits = [];
					bool failed = false;
					bool rewritten = false;
					LoreRPC.ThinClient.V1.Revision? rewriteTip = null;

					try
					{
						// Acquire a connection per poll rather than pinning one from the pool for
						// the subscription's lifetime — IssueTagService opens one subscription per
						// stream, and pinned connections starve the pool.
						using IPooledLoreConnection connection = await LoreService.ConnectAsync(cancellationToken);
						LoreRPC.Model.V1.Repository repository = await LoreService.GetRepositoryAsync(connection, repositoryName, cancellationToken);
						await connection.EnsureMultiresourceTokenAsync(GetResourceId(repository), cancellationToken);
						Google.Protobuf.ByteString branchId = await GetBranchIdAsync(connection, repository, cancellationToken);

						if (resolveWatermark)
						{
							try
							{
								LoreRPC.ThinClient.V1.Revision watermark = await LoreService.GetRevisionAsync(connection, repositoryName, watermarkSignature!, cancellationToken);
								minNumber = watermark.Number;
								resolveWatermark = false;
							}
							catch (LoreRevisionNotFoundException)
							{
								// Gone from the repository, so there is no position to resume from.
								rewritten = true;
							}
						}

						// One call resolves the branch tip in full (number 0 = tip). Compare tips by
						// signature, not number — numbers can repeat across a force-push.
						LoreRPC.ThinClient.V1.Revision tip = await LoreService.GetRevisionAsync(
							connection,
							repositoryName,
							new LoreRPC.Model.V1.RevisionIdentifier { BranchId = branchId, Number = 0 },
							cancellationToken);
						string tipHex = ToHexString(tip.Signature);
						bool tipChanged = !String.Equals(tipHex, lastTipHex, StringComparison.Ordinal);

						// A branch only grows, so a tip at or below the watermark is either the watermark
						// itself or the sign of a rewrite. Without this the subscription would wait,
						// silently, for the new history to pass the old number, and skip everything up
						// to it when it did.
						if (!rewritten && tipChanged && tip.Number <= minNumber)
						{
							rewritten = IsWatermarkDisplaced(tip.Number, tip.Signature, minNumber, watermarkSignature);
						}

						if (!rewritten && tipChanged && tip.Number > minNumber)
						{
							// Collect every revision in (minNumber, tip], newest first, bounded. The
							// tip's full record is already cached, so its detail fetch below is free.
							const int MaxGapRevisions = 1000;
							Dictionary<ulong, LoreRPC.Model.V1.RevisionItem> gapItems = new Dictionary<ulong, LoreRPC.Model.V1.RevisionItem>();
							bool reachedWatermark = false;
							Google.Protobuf.ByteString? gapCursor = null; // last backward cursor, to detect non-progress

							LoreRPC.Revision.V1.RevisionListRequest listRequest = new LoreRPC.Revision.V1.RevisionListRequest { Signature = tip.Signature };
							for (; ; )
							{
								LoreRPC.Revision.V1.RevisionListResponse page = await connection.RevisionClient.RevisionListAsync(
									listRequest,
									cancellationToken: cancellationToken);

								LoreService.PrimeRevisionNumbersBelowAnchor(repositoryName, branchId, page.Items, listRequest.Signature);

								foreach (LoreRPC.Model.V1.RevisionItem item in page.Items)
								{
									if (item.Number <= minNumber)
									{
										// The first revision the walk meets at or below the watermark's number
										// must be the watermark itself; see IsWatermarkDisplaced.
										if (!reachedWatermark && IsWatermarkDisplaced(item.Number, item.Signature, minNumber, watermarkSignature))
										{
											rewritten = true;
										}
										reachedWatermark = true;
									}
									else if (item.Number <= tip.Number)
									{
										gapItems[item.Number] = item;
									}
								}

								if (reachedWatermark || !page.HasSignatureBackward)
								{
									break;
								}
								if (gapItems.Count >= MaxGapRevisions)
								{
									Logger.LogWarning("Lore subscription for stream {StreamId} fell more than {Cap} revisions behind; skipping older revisions", StreamConfig.Id, MaxGapRevisions);
									break;
								}

								// The cap above counts collected revisions, so a page whose items are all
								// skipped (empty, or every number above the tip) leaves it untouched and this
								// loop would never end. Require the cursor to advance.
								if (gapCursor != null && page.SignatureBackward.Equals(gapCursor))
								{
									Logger.LogWarning("Lore RevisionList cursor did not advance for stream {StreamId} (signature {Signature}); ending the gap scan", StreamConfig.Id, ToHexString(page.SignatureBackward));
									break;
								}

								gapCursor = page.SignatureBackward;
								listRequest = new LoreRPC.Revision.V1.RevisionListRequest { Signature = page.SignatureBackward };
							}

							// The gap above a rewrite is measured from a watermark that no longer exists,
							// so none of it is yielded; the rewrite handling below decides where to resume.
							if (rewritten)
							{
								gapItems.Clear();
							}

							// Fetch the gap's detail records concurrently. Awaiting them one at a time
							// cost one serial round trip per revision, up to MaxGapRevisions of them,
							// on IssueTagService's poll path - once per stream, every 10 seconds. The
							// bound and the shape match FindDescendingAsync's fan-out; ordering is
							// preserved by awaiting the tasks in ascending revision order afterwards,
							// since minNumber is a watermark and must advance monotonically.
							ulong[] gapNumbers = gapItems.Keys.OrderBy(n => n).ToArray();
							using SemaphoreSlim gapSemaphore = new SemaphoreSlim(8, 8);

							async Task<LoreRPC.ThinClient.V1.Revision> FetchGapDetailAsync(ulong number)
							{
								await gapSemaphore.WaitAsync(cancellationToken);
								try
								{
									return await LoreService.GetRevisionAsync(connection, repositoryName, gapItems[number].Signature, cancellationToken);
								}
								finally
								{
									gapSemaphore.Release();
								}
							}

							Task<LoreRPC.ThinClient.V1.Revision>[] gapTasks = Array.ConvertAll(gapNumbers, FetchGapDetailAsync);
							try
							{
								for (int idx = 0; idx < gapNumbers.Length; idx++)
								{
									LoreRPC.ThinClient.V1.Revision revision = await gapTasks[idx];
									Commit commit = await LoreService.CreateCommitAsync(StreamConfig, revision, cancellationToken);
									minNumber = gapNumbers[idx];
									watermarkSignature = revision.Signature;

									if (tags != null && tags.Count > 0)
									{
										IReadOnlyList<CommitTag> commitTags = await commit.GetTagsAsync(cancellationToken);
										if (!commitTags.Intersect(tags).Any())
										{
											continue;
										}
									}

									pendingCommits.Add(commit);
								}
							}
							finally
							{
								// Let outstanding fetches finish before the pooled connection goes
								// back; a failure here has either been observed by the loop above or
								// belongs to a revision the watermark never reached.
								try
								{
									await Task.WhenAll(gapTasks);
								}
								catch (Exception)
								{
									// Ignored - see above
								}
							}
						}

						if (rewritten)
						{
							rewriteTip = tip;
						}
						lastTipHex = tipHex;
					}
					catch (RpcException ex) when (!cancellationToken.IsCancellationRequested)
					{
						Logger.LogWarning(ex, "Lore subscription poll failed for stream {StreamId}; retrying", StreamConfig.Id);
						failed = true;
					}
					catch (LoreServiceException ex) when (!cancellationToken.IsCancellationRequested)
					{
						// The v1 wrappers translate gRPC NotFound into Lore*NotFoundException before it
						// can reach the RpcException filter above, and these do not derive from
						// RpcException. Without this arm a recoverable NotFound - a branch deleted and
						// recreated upstream, or a tombstoned branch id still held in cache - ends the
						// enumerable for good, and the subscription never recovers without a restart.
						Logger.LogWarning(ex, "Lore subscription poll failed for stream {StreamId}; retrying", StreamConfig.Id);
						failed = true;

						// A stale branch id is self-inflicted and cached, so drop it rather than
						// waiting out the TTL while the subscription spins.
						if (ex is LoreBranchNotFoundException or LoreRevisionNotFoundException)
						{
							InvalidateBranchId();
						}
					}

					if (rewriteTip != null)
					{
						// The number is unknown when the watermark could not be resolved at all.
						string watermark = (watermarkSignature == null) ? $"revision {minNumber}" : resolveWatermark ? ToHexString(watermarkSignature) : $"revision {minNumber} ({ToHexString(watermarkSignature)})";
						if (ThrowOnBranchRewrite)
						{
							throw new LoreBranchRewrittenException($"Branch of Lore stream '{StreamConfig.Id}' was rewritten: {watermark} is no longer on it; the tip is now revision {rewriteTip.Number}");
						}

						// Resume from the tip without replaying. The revisions between the fork point and
						// the new tip cannot be told apart from ones already delivered without the old
						// history, and replaying them would re-run everything a subscriber does per commit.
						Logger.LogWarning("Branch of Lore stream {StreamId} was rewritten: {Watermark} is no longer on it; resuming from the tip at revision {TipNumber} without replaying",
							StreamConfig.Id, watermark, rewriteTip.Number);
						minNumber = rewriteTip.Number;
						watermarkSignature = rewriteTip.Signature;
						resolveWatermark = false;
					}

					foreach (Commit commit in pendingCommits)
					{
						yield return commit;
					}

					await Task.Delay(failed ? TimeSpan.FromSeconds(5.0) : TimeSpan.FromSeconds(10.0), cancellationToken);
				}
			}
		}
	}
}
