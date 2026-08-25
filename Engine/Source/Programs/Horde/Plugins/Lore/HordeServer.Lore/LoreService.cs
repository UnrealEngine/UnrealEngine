// Copyright Epic Games, Inc. All Rights Reserved.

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
	/// Lore Service for version control integration with Lore (Universal Revision Control)
	/// </summary>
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
		readonly MemoryCache _branchCache = new MemoryCache(new MemoryCacheOptions());
		volatile RepositoryCacheSnapshot _repositorySnapshot = RepositoryCacheSnapshot.Empty;
		readonly SemaphoreSlim _repositoryCacheRefreshLock = new(1, 1);

		// Repository cache duration (matches environment cache)
		static readonly TimeSpan s_repositoryCacheDuration = TimeSpan.FromMinutes(30);

		readonly List<LorePooledConnection> _pooledConnections = new();
		readonly List<LorePooledConnection> _expiredToDispose = new();
		readonly object _poolLock = new();

		// Environment info cache
		LoreRPC.EnvironmentGetResponse? _cachedEnvironment;
		DateTime _environmentCacheExpiry = DateTime.MinValue;

		// Environment cache duration (not currently configurable)
		static readonly TimeSpan s_environmentCacheDuration = TimeSpan.FromMinutes(30);

		// Helper to get connection pool max size from config
		int MaxPoolSize => _loreConfig.CurrentValue.ConnectionPoolMaxSize;

		// Helper to get connection lifetime from config
		TimeSpan ConnectionLifetime => TimeSpan.FromMinutes(_loreConfig.CurrentValue.ConnectionLifetimeMinutes);

		// Helper to get branch cache duration from config
		TimeSpan BranchCacheDuration => TimeSpan.FromMinutes(_loreConfig.CurrentValue.BranchCacheDurationMinutes);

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
		public Task StartAsync(CancellationToken cancellationToken)
		{
			// Fire-and-forget: prepopulate cache in the background to avoid blocking app startup
			_ = Task.Run(() => PopulateRepositoryCacheAsync(cancellationToken), cancellationToken);
			return Task.CompletedTask;
		}

		/// <inheritdoc/>
		public Task StopAsync(CancellationToken cancellationToken) => Task.CompletedTask;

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

					LoreRPC.RepositoryListResponse response = await connection.RepositoryClient.RepositoryListAsync(
						new LoreRPC.RepositoryListRequest(),
						cancellationToken: timeoutCts.Token);

					Dictionary<string, LoreRPC.Repository> repos = new(StringComparer.Ordinal);
					foreach (LoreRPC.Repository repository in response.Repositories)
					{
						repos[repository.Name] = repository;
					}
					_repositorySnapshot = new RepositoryCacheSnapshot(repos, _clock.UtcNow + s_repositoryCacheDuration);

					_logger.LogInformation("Prepopulated repository cache with {Count} repositories", response.Repositories.Count);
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
			_branchCache.Dispose();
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
			LoreRPC.EnvironmentGetResponse environment = await GetEnvironmentAsync(config, cancellationToken);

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

		async Task<LoreRPC.EnvironmentGetResponse> GetEnvironmentAsync(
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
			LoreRPC.EnvironmentService.EnvironmentServiceClient envClient = new LoreRPC.EnvironmentService.EnvironmentServiceClient(tempChannel);

			_cachedEnvironment = await envClient.GetAsync(
				new LoreRPC.EnvironmentGetRequest(),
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

			LoreRPC.ExchangeUserTokenForMultiresourceTokenResponse response = await connection.AuthClient.ExchangeUserTokenForMultiresourceTokenAsync(
				request,
				cancellationToken: cancellationToken);

			DateTime expiresAt = _clock.UtcNow + TimeSpan.FromMinutes(55);

			// Legacy: Rust backend uses "urc-" prefix
			// Extract repository ID bytes from resource ID (format: "urc-" + hex)
			byte[] repositoryIdBytes = Convert.FromHexString(resourceId.AsSpan(4));

			connection.Credentials.SetMultiresourceToken(
				response.Token.UserToken_,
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
		/// Gets a repository by name, using the service-level cache (prepopulated on startup) or falling back to a gRPC call.
		/// Cache entries expire after <see cref="s_repositoryCacheDuration"/> and are refreshed on the next request.
		/// </summary>
		public async Task<LoreRPC.Repository> GetRepositoryAsync(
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
			if (_clock.UtcNow < snapshot.Expiry && snapshot.TryGetValue(repositoryName, out LoreRPC.Repository? cached))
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

				LoreRPC.RepositoryListResponse response = await connection.RepositoryClient.RepositoryListAsync(
					new LoreRPC.RepositoryListRequest(),
					cancellationToken: cancellationToken);

				Dictionary<string, LoreRPC.Repository> newRepos = new(StringComparer.Ordinal);
				foreach (LoreRPC.Repository repo in response.Repositories)
				{
					newRepos[repo.Name] = repo;
				}
				_repositorySnapshot = new RepositoryCacheSnapshot(newRepos, _clock.UtcNow + s_repositoryCacheDuration);

				LoreRPC.Repository? repository = response.Repositories.FirstOrDefault(r => r.Name == repositoryName);
				if (repository == null)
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
		/// Attempts to find which branch has the given revision as its latest (HEAD) commit.
		/// This is used for preflight resolution where we need to determine the branch from a commit hash.
		/// </summary>
		/// <param name="connection">The pooled Lore connection</param>
		/// <param name="revisionHash">The revision hash to look up</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <returns>The branch if found, or null if no branch has this revision as HEAD</returns>
		/// <remarks>
		/// TODO: This approach is error-prone as it only works when the commit is the HEAD of a branch.
		/// It will fail to find the branch if:
		/// - The commit is not the latest on any branch (e.g., an older commit)
		/// - The branch has been pushed to after the preflight was created
		///
		/// Future improvement: Accept the branch name directly in the dashboard UI instead of just
		/// a commit hash. This would be more reliable and explicit for preflight workflows.
		/// </remarks>
		public static async Task<LoreRPC.Branch?> GetBranchForRevisionAsync(
			IPooledLoreConnection connection,
			byte[] revisionHash,
			CancellationToken cancellationToken)
		{
			LoreRPC.BranchListResponse branchResponse = await connection.RevisionClient.BranchListAsync(
				new LoreRPC.BranchListRequest(),
				cancellationToken: cancellationToken);

			// Find the branch where the latest revision matches the given hash
			// Note: This only works if the revision is the HEAD of a branch
			foreach (LoreRPC.Branch branch in branchResponse.Branches)
			{
				if (branch.Latest.ToByteArray().SequenceEqual(revisionHash))
				{
					return branch;
				}
			}

			return null;
		}

		/// <summary>
		/// Resolves a preflight commit hash to its branch name for agent workspace configuration.
		/// </summary>
		/// <param name="repositoryName">The Lore repository name</param>
		/// <param name="commitHash">The hex-encoded commit hash</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <returns>The branch name, or null if the commit is not the HEAD of any branch</returns>
		/// <remarks>
		/// TODO: This method has limitations - see GetBranchForRevisionAsync remarks.
		/// Consider accepting branch name directly from the UI in the future.
		/// </remarks>
		public async Task<string?> ResolvePreflightBranchAsync(
			string repositoryName,
			string commitHash,
			CancellationToken cancellationToken)
		{
			using IPooledLoreConnection connection = await ConnectAsync(cancellationToken);

			// Get repository
			LoreRPC.Repository repository = await GetRepositoryAsync(connection, repositoryName, cancellationToken);

			// Legacy: Rust backend uses "urc-" prefix
			// Get resource ID for multiresource token
			string resourceId = "urc-" + Convert.ToHexString(repository.Id.ToByteArray()).ToLowerInvariant();
			await connection.EnsureMultiresourceTokenAsync(resourceId, cancellationToken);

			// Convert hex string to bytes
			byte[] revisionHash = Convert.FromHexString(commitHash);

			// Find the branch
			LoreRPC.Branch? branch = await GetBranchForRevisionAsync(connection, revisionHash, cancellationToken);

			return branch?.Name;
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
			LoreRPC.Revision revision,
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

			// Parse original commit from Robomerge source
			int? originalCommitNumber = ParseRobomergeSource(description);

			string hashString = Convert.ToHexString(revision.Id.ToByteArray()).ToLowerInvariant();
			DateTime dateTime = DateTimeOffset.FromUnixTimeMilliseconds((long)revision.Timestamp).UtcDateTime;

			return new Commit(
				this,
				streamConfig,
				revision.Number,
				hashString,
				originalCommitNumber.HasValue ? hashString : hashString, // TODO: Map original commit properly when available
				authorUser.Id,
				ownerUser.Id,
				description,
				dateTime);
		}

		/// <inheritdoc/>
#pragma warning disable IDE0060 // Parameters required by IVersionControlService interface
		public Task RefreshCachedCommitAsync(string clusterName, int change)
#pragma warning restore IDE0060
		{
			// Invalidate any cached branch data that might reference this commit
			// The actual commit data comes directly from Lore, so we mainly need to
			// clear branch caches to ensure fresh data on next query
			_branchCache.Compact(1.0);
			return Task.CompletedTask;
		}

		/// <summary>
		/// Safely converts a Lore revision number (ulong) to a Horde change number (int).
		/// Throws if the value exceeds Int32.MaxValue.
		/// </summary>
		static int ToChangeNumber(ulong revisionNumber)
		{
			if (revisionNumber > Int32.MaxValue)
			{
				throw new OverflowException($"Revision number {revisionNumber} exceeds maximum supported value ({Int32.MaxValue})");
			}
			return (int)revisionNumber;
		}

		/// <inheritdoc/>
		public ICommitCollection GetCommits(StreamConfig streamConfig)
		{
			return new CommitSource(this, streamConfig, _logger);
		}

		/// <summary>
		/// Immutable snapshot of the repository cache. Swapped atomically to avoid partial reads during refresh.
		/// </summary>
		sealed class RepositoryCacheSnapshot
		{
			public static readonly RepositoryCacheSnapshot Empty = new(new Dictionary<string, LoreRPC.Repository>(), DateTime.MinValue);

			readonly Dictionary<string, LoreRPC.Repository> _repositories;

			public DateTime Expiry { get; }

			public RepositoryCacheSnapshot(Dictionary<string, LoreRPC.Repository> repositories, DateTime expiry)
			{
				_repositories = repositories;
				Expiry = expiry;
			}

			public bool TryGetValue(string name, [System.Diagnostics.CodeAnalysis.NotNullWhen(true)] out LoreRPC.Repository? repository)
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
			/// Revision number
			/// </summary>
			public ulong Number { get; }

			CommitIdWithOrder ICommit.Id => CommitIdWithOrder.FromPerforceChange(ToChangeNumber(Number));

			/// <summary>
			/// Hash of the original revision (before Robomerge)
			/// </summary>
			public string OriginalHash { get; }
			CommitIdWithOrder ICommit.OriginalCommitId => CommitIdWithOrder.FromPerforceChange(ToChangeNumber(Number));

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

			/// <summary>
			/// Constructor
			/// </summary>
			public Commit(
				LoreService owner,
				StreamConfig streamConfig,
				ulong number,
				string hash,
				string originalHash,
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
				int maxFiles = 1000;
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
			public ValueTask<IReadOnlyList<string>> GetFilesAsync(int? minFiles, int? maxFiles, CancellationToken cancellationToken)
			{
				if (minFiles.HasValue && minFiles.Value > _files.Count && !_hasAllFiles)
				{
					// TODO: Use RevisionTree gRPC endpoint when available to get file list
					_owner._logger.LogWarning(
						"Lore file list not yet implemented (RevisionTree API required). " +
						"Commit tag filtering may be incomplete for revision {Number}.",
						Number);
					// Do NOT set _hasAllFiles = true — keep returning what we have
					// so callers know the file list is incomplete
				}

				IReadOnlyList<string> files = _files;
				if (maxFiles.HasValue && files.Count > maxFiles)
				{
					files = files.Take(maxFiles.Value).ToArray();
				}

				return new ValueTask<IReadOnlyList<string>>(files);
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

			/// <inheritdoc/>
			public Task<CommitIdWithOrder> CreateNewAsync(string path, string description, CancellationToken cancellationToken = default)
			{
				// TODO: Implement creating new revisions when Lore supports it
				// For now, Lore is read-only from Horde's perspective
				throw new NotSupportedException("Creating new commits is not yet supported for Lore repositories");
			}

			/// <inheritdoc/>
			public async Task<ICommit> GetAsync(CommitId commitId, CancellationToken cancellationToken = default)
			{
				// Check if this is a hash-based lookup (64 hex chars) - used for preflight commits
				// which may be on different branches than the stream's configured branch
				if (commitId.Name.Length == 64 && commitId.Name.All(Char.IsAsciiHexDigit))
				{
					return await GetByHashAsync(commitId.Name, cancellationToken);
				}

				// For numeric commit IDs, resolve to hash first for an efficient O(1) lookup
				// instead of iterating from HEAD backwards through FindAsync
				if (UInt64.TryParse(commitId.Name, out ulong revisionNumber))
				{
					string repositoryName = StreamConfig.RepositoryName ?? throw new InvalidOperationException($"Stream '{StreamConfig.Id}' does not have a RepositoryName configured for Lore");

					using IPooledLoreConnection connection = await LoreService.ConnectAsync(cancellationToken);

					LoreRPC.Repository repository = await LoreService.GetRepositoryAsync(connection, repositoryName, cancellationToken);
					// Legacy: Rust backend uses "urc-" prefix
					string resourceId = "urc-" + Convert.ToHexString(repository.Id.ToByteArray()).ToLowerInvariant();
					await connection.EnsureMultiresourceTokenAsync(resourceId, cancellationToken);

					LoreRPC.Branch branch = await GetBranchAsync(connection, cancellationToken);
					byte[]? hash = await ResolveRevisionNumberToHashAsync(connection, branch.Id, revisionNumber, cancellationToken);
					if (hash == null)
					{
						throw new LoreRevisionNotFoundException($"Revision '{commitId.Name}' not found on branch '{branch.Name}'");
					}

					Logger.LogDebug("Resolved numeric revision {RevisionNumber} to hash {Hash}", revisionNumber, Convert.ToHexString(hash).ToLowerInvariant());

					// Describe the revision using the same authenticated connection
					try
					{
						LoreRPC.RevisionDescribeResponse response = await connection.RevisionClient.RevisionDescribeAsync(
							new LoreRPC.RevisionDescribeRequest { Id = Google.Protobuf.ByteString.CopyFrom(hash) },
							cancellationToken: cancellationToken);

						if (response.Revision == null)
						{
							throw new LoreRevisionNotFoundException($"Revision '{commitId.Name}' not found");
						}

						return await LoreService.CreateCommitAsync(StreamConfig, response.Revision, cancellationToken);
					}
					catch (RpcException ex) when (ex.StatusCode == Grpc.Core.StatusCode.NotFound)
					{
						throw new LoreRevisionNotFoundException($"Revision '{commitId.Name}' not found");
					}
				}

				// Fallback for unrecognized formats
				Logger.LogWarning("Commit ID '{CommitId}' is not a recognized hash or numeric revision, falling back to FindAsync", commitId.Name);
				ICommit? commit = await FindAsync(minCommitId: commitId, includeMinCommit: true, maxCommitId: commitId, includeMaxCommit: true, maxResults: 1, cancellationToken: cancellationToken).FirstOrDefaultAsync(cancellationToken);
				if (commit == null)
				{
					throw new LoreRevisionNotFoundException($"Revision '{commitId.Name}' not found");
				}
				return commit;
			}

			/// <summary>
			/// Gets a commit by its hash using RevisionDescribe, which works across all branches.
			/// This is used for preflight commits which may be on branches other than the stream's configured branch.
			/// </summary>
			async Task<ICommit> GetByHashAsync(string hashString, CancellationToken cancellationToken)
			{
				string repositoryName = StreamConfig.RepositoryName ?? throw new InvalidOperationException($"Stream '{StreamConfig.Id}' does not have a RepositoryName configured for Lore");

				using IPooledLoreConnection connection = await LoreService.ConnectAsync(cancellationToken);

				LoreRPC.Repository repository = await LoreService.GetRepositoryAsync(connection, repositoryName, cancellationToken);
				// Legacy: Rust backend uses "urc-" prefix
				string resourceId = "urc-" + Convert.ToHexString(repository.Id.ToByteArray()).ToLowerInvariant();
				await connection.EnsureMultiresourceTokenAsync(resourceId, cancellationToken);

				try
				{
					byte[] hashBytes = Convert.FromHexString(hashString);
					LoreRPC.RevisionDescribeResponse response = await connection.RevisionClient.RevisionDescribeAsync(
						new LoreRPC.RevisionDescribeRequest { Id = Google.Protobuf.ByteString.CopyFrom(hashBytes) },
						cancellationToken: cancellationToken);

					if (response.Revision == null)
					{
						throw new LoreRevisionNotFoundException($"Revision '{hashString}' not found");
					}

					return await LoreService.CreateCommitAsync(StreamConfig, response.Revision, cancellationToken);
				}
				catch (RpcException ex) when (ex.StatusCode == Grpc.Core.StatusCode.NotFound)
				{
					throw new LoreRevisionNotFoundException($"Revision '{hashString}' not found");
				}
			}

			/// <inheritdoc/>
			public async ValueTask<CommitIdWithOrder> GetOrderedAsync(CommitId commitId, CancellationToken cancellationToken = default)
			{
				// If already a CommitIdWithOrder with a valid Order, return it as-is (the name may be
				// a hash that must survive - see below)
				if (commitId is CommitIdWithOrder ordered && ordered.Order > 0)
				{
					return ordered;
				}

				// If numeric, convert directly
				if (UInt64.TryParse(commitId.Name, out ulong number))
				{
					return CommitIdWithOrder.FromPerforceChange(ToChangeNumber(number));
				}

				// Hash-named commit: keep the hash as the name so downstream consumers (the RevisionHash
				// forwarded to the agent workspace) can sync the exact commit. Revision numbers are
				// per-branch, so the number alone would resolve against the stream's default branch and
				// point a feature-branch commit at the wrong revision. The per-branch number still
				// provides the order.
				ICommit commit = await GetAsync(commitId, cancellationToken);
				return new CommitIdWithOrder(commitId.Name, commit.Id.Order);
			}

			/// <summary>
			/// Gets the branch for this stream, using cache when available
			/// </summary>
			async Task<LoreRPC.Branch> GetBranchAsync(IPooledLoreConnection connection, CancellationToken cancellationToken)
			{
				string branchName = StreamConfig.DefaultBranchName ?? "main";

				string repositoryName = StreamConfig.RepositoryName ?? throw new InvalidOperationException($"Stream '{StreamConfig.Id}' does not have a RepositoryName configured for Lore");
				string cacheKey = $"branch:{repositoryName}:{branchName}";
				if (!LoreService._branchCache.TryGetValue(cacheKey, out LoreRPC.Branch? branch))
				{
					LoreRPC.BranchListResponse branchResponse = await connection.RevisionClient.BranchListAsync(
						new LoreRPC.BranchListRequest(),
						cancellationToken: cancellationToken);

					branch = branchResponse.Branches.FirstOrDefault(b => b.Name == branchName);
					if (branch == null)
					{
						throw new LoreBranchNotFoundException($"Branch '{branchName}' not found");
					}

					using (ICacheEntry entry = LoreService._branchCache.CreateEntry(cacheKey))
					{
						entry.AbsoluteExpirationRelativeToNow = LoreService.BranchCacheDuration;
						entry.Value = branch;
					}
				}

				return branch!;
			}

			/// <summary>
			/// Resolves a revision number to its hash using the RevisionList API.
			/// This uses O(1) lookup via Lore's history step optimization.
			/// </summary>
			static async Task<byte[]?> ResolveRevisionNumberToHashAsync(
				IPooledLoreConnection connection,
				Google.Protobuf.ByteString branchId,
				ulong revisionNumber,
				CancellationToken cancellationToken)
			{
				LoreRPC.RevisionListRequest request = new LoreRPC.RevisionListRequest
				{
					Identifier = new LoreRPC.RevisionIdentifer
					{
						Branch = branchId,
						Number = revisionNumber
					}
				};

				LoreRPC.RevisionListResponse response = await connection.RevisionClient.RevisionListAsync(
					request,
					cancellationToken: cancellationToken);

				if (response.Items.Count > 0)
				{
					return response.Items[0].Signature.ToByteArray();
				}

				return null;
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
				using TelemetrySpan span = LoreService._tracer.StartActiveSpan($"{nameof(LoreService)}.{nameof(CommitSource)}.{nameof(FindAsync)}");
				span.SetAttribute("stream", StreamConfig.Name);
				span.SetAttribute("minChange", minCommitId?.Name);
				span.SetAttribute("maxChange", maxCommitId?.Name);
				span.SetAttribute("maxResults", maxResults ?? -1);

				string repositoryName = StreamConfig.RepositoryName ?? throw new InvalidOperationException($"Stream '{StreamConfig.Id}' does not have a RepositoryName configured for Lore");

				using IPooledLoreConnection connection = await LoreService.ConnectAsync(cancellationToken);

				LoreRPC.Repository repository = await LoreService.GetRepositoryAsync(connection, repositoryName, cancellationToken);

				// Legacy: Rust backend uses "urc-" prefix
				string resourceId = "urc-" + Convert.ToHexString(repository.Id.ToByteArray()).ToLowerInvariant();
				await connection.EnsureMultiresourceTokenAsync(resourceId, cancellationToken);

				LoreRPC.Branch branch = await GetBranchAsync(connection, cancellationToken);

				// Parse commit IDs to determine query strategy
				// IDs can be either:
				// - Numeric strings (revision numbers like "434724")
				// - 64-char hex strings (BLAKE3 hashes)
				ulong? minRevisionNumber = null;
				ulong? maxRevisionNumber = null;
				byte[]? minCommitHash = null;
				byte[]? maxCommitHash = null;

				// Check if we should use the new RevisionList API for efficient number-to-hash resolution
				bool useRevisionListApi = LoreService._loreConfig.CurrentValue.UseRevisionListApi;

				if (minCommitId != null)
				{
					if (UInt64.TryParse(minCommitId.Name, out ulong minNum))
					{
						minRevisionNumber = minNum;
						// Resolve number to hash for efficient range query (only if RevisionList API is enabled)
						if (useRevisionListApi)
						{
							minCommitHash = await ResolveRevisionNumberToHashAsync(connection, branch.Id, minNum, cancellationToken);
						}
					}
					else if (minCommitId.Name.Length == 64 && minCommitId.Name.All(Char.IsAsciiHexDigit))
					{
						minCommitHash = Convert.FromHexString(minCommitId.Name);
						if (minCommitId is CommitIdWithOrder minOrdered && minOrdered.Order > 0)
						{
							minRevisionNumber = (ulong)minOrdered.Order;
						}
					}
				}

				if (maxCommitId != null)
				{
					if (UInt64.TryParse(maxCommitId.Name, out ulong maxNum))
					{
						maxRevisionNumber = maxNum;
						// Resolve number to hash for efficient range query (only if RevisionList API is enabled)
						if (useRevisionListApi)
						{
							maxCommitHash = await ResolveRevisionNumberToHashAsync(connection, branch.Id, maxNum, cancellationToken);
						}
					}
					else if (maxCommitId.Name.Length == 64 && maxCommitId.Name.All(Char.IsAsciiHexDigit))
					{
						maxCommitHash = Convert.FromHexString(maxCommitId.Name);
						if (maxCommitId is CommitIdWithOrder maxOrdered && maxOrdered.Order > 0)
						{
							maxRevisionNumber = (ulong)maxOrdered.Order;
						}
					}
					else
					{
						throw new ArgumentException($"Invalid commit ID format: '{maxCommitId.Name}'. Expected a numeric revision number or 64-character hex hash.");
					}
				}

				// Build request
				int limit = maxResults ?? 100;
				bool sameCommit = minCommitId != null && maxCommitId != null && minCommitId.Name == maxCommitId.Name;

				LoreRPC.BranchRevisionListRequest request = new LoreRPC.BranchRevisionListRequest
				{
					Branch = branch.Id,
					Limit = (uint)limit,
				};

				// Set source (start point - higher revision number, more recent)
				if (maxCommitHash != null)
				{
					request.Source = Google.Protobuf.ByteString.CopyFrom(maxCommitHash);
				}

				// Set target (end point - lower revision number, older) for server-side range termination
				// Only set if we have resolved the hash (i.e., RevisionList API is enabled or it was already a hash)
				if (minCommitHash != null)
				{
					request.Target = Google.Protobuf.ByteString.CopyFrom(minCommitHash);
				}

				int numResults = maxResults ?? Int32.MaxValue;

				if (tags == null || tags.Count == 0)
				{
					// Simple query without tag filtering
					// If we have both source and target hashes, use efficient server-side range query
					// Otherwise, fall back to iterating with client-side filtering
					if (maxCommitHash != null || (minRevisionNumber == null && maxRevisionNumber == null))
					{
						// Query with hash-based range (server handles termination via target if set)
						LoreRPC.BranchRevisionListResponse revisions = await connection.RevisionClient.BranchRevisionListAsync(
							request,
							cancellationToken: cancellationToken);

						foreach (LoreRPC.Revision rev in revisions.Revisions)
						{
							// Check include flags for exact matches at boundaries
							if (maxRevisionNumber != null && rev.Number == maxRevisionNumber && !includeMaxCommit)
							{
								continue;
							}
							if (minRevisionNumber != null && rev.Number == minRevisionNumber && !includeMinCommit)
							{
								continue;
							}
							// Client-side filtering for min boundary if target wasn't set
							if (minCommitHash == null && minRevisionNumber != null && rev.Number < minRevisionNumber)
							{
								break;
							}

							if (numResults-- <= 0)
							{
								yield break;
							}

							Commit commit = await LoreService.CreateCommitAsync(StreamConfig, rev, cancellationToken);
							yield return commit;

							// If looking for a single commit (same min/max), we're done
							if (sameCommit)
							{
								break;
							}
						}
					}
					else
					{
						// Legacy path: Query by revision number with client-side filtering
						// Used when RevisionList API is disabled and we have numeric IDs
						const uint BatchSize = 100;
						const int MaxIterations = 100; // Safety limit to prevent infinite iteration
						int iterations = 0;
						bool found = false;

						while (numResults > 0 && !found && iterations < MaxIterations)
						{
							iterations++;
							request.Limit = BatchSize;

							LoreRPC.BranchRevisionListResponse revisions = await connection.RevisionClient.BranchRevisionListAsync(
								request,
								cancellationToken: cancellationToken);

							if (revisions.Revisions.Count == 0)
							{
								break;
							}

							foreach (LoreRPC.Revision rev in revisions.Revisions)
							{
								// Check if revision number matches our filter
								if (maxRevisionNumber != null && rev.Number > maxRevisionNumber)
								{
									continue; // Skip revisions newer than max
								}
								if (minRevisionNumber != null && rev.Number < minRevisionNumber)
								{
									found = true; // We've gone past the min, stop searching
									break;
								}

								// Check include flags for exact matches
								if (maxRevisionNumber != null && rev.Number == maxRevisionNumber && !includeMaxCommit)
								{
									continue;
								}
								if (minRevisionNumber != null && rev.Number == minRevisionNumber && !includeMinCommit)
								{
									found = true;
									break;
								}

								if (numResults-- <= 0)
								{
									yield break;
								}

								Commit commit = await LoreService.CreateCommitAsync(StreamConfig, rev, cancellationToken);
								yield return commit;

								// If looking for a single commit (same min/max), we're done
								if (sameCommit)
								{
									found = true;
									break;
								}
							}

							if (!found && revisions.HasMore)
							{
								// Set up next batch starting after the last revision
								LoreRPC.Revision lastRev = revisions.Revisions[^1];
								request.Source = lastRev.Id;
							}
							else
							{
								break;
							}
						}
					}
				}
				else
				{
					// Query with tag filtering - need to fetch and filter by tags
					const int BatchSize = 20;
					const int MaxTagIterations = 50; // Safety limit - 50 iterations * 20 = 1000 revisions max
					int tagIterations = 0;
					while (numResults > 0 && tagIterations < MaxTagIterations)
					{
						tagIterations++;
						request.Limit = (uint)BatchSize;

						LoreRPC.BranchRevisionListResponse revisions = await connection.RevisionClient.BranchRevisionListAsync(
							request,
							cancellationToken: cancellationToken);

						if (revisions.Revisions.Count == 0)
						{
							break;
						}

						foreach (LoreRPC.Revision rev in revisions.Revisions)
						{
							// Apply revision number filtering if specified
							if (maxRevisionNumber != null && rev.Number > maxRevisionNumber)
							{
								continue;
							}
							if (minRevisionNumber != null && rev.Number < minRevisionNumber)
							{
								yield break; // We've gone past the min, stop
							}

							// Check include flags for exact matches at boundaries
							if (maxRevisionNumber != null && rev.Number == maxRevisionNumber && !includeMaxCommit)
							{
								continue;
							}
							if (minRevisionNumber != null && rev.Number == minRevisionNumber && !includeMinCommit)
							{
								continue;
							}

							Commit commit = await LoreService.CreateCommitAsync(StreamConfig, rev, cancellationToken);

							IReadOnlyList<CommitTag> commitTags = await commit.GetTagsAsync(cancellationToken);
							if (commitTags.Intersect(tags).Any())
							{
								yield return commit;
								if (--numResults <= 0)
								{
									yield break;
								}
							}
						}

						if (!revisions.HasMore)
						{
							break;
						}

						// Set up next batch starting after the last revision
						LoreRPC.Revision lastRev = revisions.Revisions[^1];
						request.Source = lastRev.Id;
					}
				}
			}

			/// <inheritdoc/>
			public async IAsyncEnumerable<ICommit> SubscribeAsync(
				CommitId minCommitId,
				IReadOnlyList<CommitTag>? tags = null,
				[EnumeratorCancellation] CancellationToken cancellationToken = default)
			{
				// Poll for new revisions at a regular interval (similar to Perforce implementation)
				ulong minNumber = 0;
				if (minCommitId is CommitIdWithOrder ordered)
				{
					minNumber = (ulong)ordered.Order;
				}

				string repositoryName = StreamConfig.RepositoryName
					?? throw new InvalidOperationException($"Stream '{StreamConfig.Id}' does not have a RepositoryName configured");

				IPooledLoreConnection? connection = null;
				try
				{
					for (; ; )
					{
						const int MaxChanges = 10;
						List<Commit> pendingCommits = [];
						bool shouldPoll = false;

						try
						{
							// Reuse existing connection or create a new one
							connection ??= await LoreService.ConnectAsync(cancellationToken);

							LoreRPC.Repository repository = await LoreService.GetRepositoryAsync(connection, repositoryName, cancellationToken);
							string resourceId = "urc-" + Convert.ToHexString(repository.Id.ToByteArray()).ToLowerInvariant();
							await connection.EnsureMultiresourceTokenAsync(resourceId, cancellationToken);

							LoreRPC.Branch branch = await GetBranchAsync(connection, cancellationToken);

							LoreRPC.BranchRevisionListRequest request = new LoreRPC.BranchRevisionListRequest
							{
								Branch = branch.Id,
								Limit = MaxChanges,
							};

							LoreRPC.BranchRevisionListResponse revisions = await connection.RevisionClient.BranchRevisionListAsync(
								request,
								cancellationToken: cancellationToken);

							int newCommitCount = 0;
							foreach (LoreRPC.Revision rev in revisions.Revisions.OrderBy(r => r.Number))
							{
								if (rev.Number <= minNumber)
								{
									continue;
								}

								Commit commit = await LoreService.CreateCommitAsync(StreamConfig, rev, cancellationToken);

								if (tags != null && tags.Count > 0)
								{
									IReadOnlyList<CommitTag> commitTags = await commit.GetTagsAsync(cancellationToken);
									if (!commitTags.Intersect(tags).Any())
									{
										continue;
									}
								}

								pendingCommits.Add(commit);
								minNumber = rev.Number;
								newCommitCount++;
							}

							shouldPoll = newCommitCount < MaxChanges;
						}
						catch (RpcException) when (!cancellationToken.IsCancellationRequested)
						{
							// Connection failure — dispose and reconnect on next iteration
							connection?.Dispose();
							connection = null;
							await Task.Delay(TimeSpan.FromSeconds(5.0), cancellationToken);
						}

						foreach (Commit commit in pendingCommits)
						{
							yield return commit;
						}

						if (shouldPoll)
						{
							await Task.Delay(TimeSpan.FromSeconds(10.0), cancellationToken);
						}
					}
				}
				finally
				{
					connection?.Dispose();
				}
			}
		}
	}
}
