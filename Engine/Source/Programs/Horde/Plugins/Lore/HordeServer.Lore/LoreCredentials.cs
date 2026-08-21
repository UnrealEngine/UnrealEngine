// Copyright Epic Games, Inc. All Rights Reserved.

using Grpc.Net.Client;

namespace HordeServer.VersionControl.Lore
{
	#region Credentials

	/// <summary>
	/// Represents Lore authentication credentials with expiration tracking
	/// </summary>
	public sealed class LoreCredentials
	{
		/// <summary>
		/// The API key used for initial authentication
		/// </summary>
		public string ApiKey { get; }

		/// <summary>
		/// The user token obtained from exchanging the API key
		/// </summary>
		public string? UserToken { get; private set; }

		/// <summary>
		/// The multiresource token for repository access
		/// </summary>
		public string? MultiresourceToken { get; private set; }

		/// <summary>
		/// Repository ID this token is scoped to (if multiresource)
		/// </summary>
		public byte[]? RepositoryId { get; private set; }

		/// <summary>
		/// When the current token expires
		/// </summary>
		public DateTime? ExpiresAt { get; private set; }

		/// <summary>
		/// Whether the credentials are expired or about to expire (within 5-minute buffer)
		/// </summary>
		public bool IsExpired => IsExpiredAt(DateTime.UtcNow);

		/// <summary>
		/// Whether the credentials are expired or about to expire at the given time
		/// </summary>
		public bool IsExpiredAt(DateTime utcNow) => ExpiresAt.HasValue &&
			utcNow > ExpiresAt.Value - TimeSpan.FromMinutes(5);

		/// <summary>
		/// Constructor
		/// </summary>
		public LoreCredentials(string apiKey)
		{
			ApiKey = apiKey;
		}

		/// <summary>
		/// Sets the user token and its expiration time
		/// </summary>
		public void SetUserToken(string userToken, DateTime expiresAt)
		{
			UserToken = userToken;
			ExpiresAt = expiresAt;
		}

		/// <summary>
		/// Sets the multiresource token for a specific repository
		/// </summary>
		public void SetMultiresourceToken(string token, byte[] repositoryId, DateTime expiresAt)
		{
			MultiresourceToken = token;
			RepositoryId = repositoryId;
			ExpiresAt = expiresAt;
		}
	}

	/// <summary>
	/// Internal pooled connection holding gRPC channels and clients
	/// </summary>
	internal sealed class LorePooledConnection : IDisposable
	{
		/// <summary>
		/// The main Lore service channel
		/// </summary>
		public GrpcChannel MainChannel { get; }

		/// <summary>
		/// The auth service channel
		/// </summary>
		public GrpcChannel AuthChannel { get; }

		/// <summary>
		/// Credentials associated with this connection
		/// </summary>
		public LoreCredentials Credentials { get; }

		/// <summary>
		/// Cached repository information
		/// </summary>
		public LoreRPC.Repository? Repository { get; set; }

		/// <summary>
		/// When this connection should be considered expired
		/// </summary>
		public DateTime ExpiresAt { get; }

		// Pre-created clients for reuse
		public LoreRPC.EnvironmentService.EnvironmentServiceClient EnvironmentClient { get; }
		public LoreRPC.UrcAuthApi.UrcAuthApiClient AuthClient { get; }
		public LoreRPC.RepositoryService.RepositoryServiceClient RepositoryClient { get; }
		public LoreRPC.RevisionService.RevisionServiceClient RevisionClient { get; }

		public LorePooledConnection(
			GrpcChannel mainChannel,
			GrpcChannel authChannel,
			LoreCredentials credentials,
			DateTime expiresAt)
		{
			MainChannel = mainChannel;
			AuthChannel = authChannel;
			Credentials = credentials;
			ExpiresAt = expiresAt;

			// Create clients once per connection
			EnvironmentClient = new LoreRPC.EnvironmentService.EnvironmentServiceClient(mainChannel);
			AuthClient = new LoreRPC.UrcAuthApi.UrcAuthApiClient(authChannel);
			RepositoryClient = new LoreRPC.RepositoryService.RepositoryServiceClient(mainChannel);
			RevisionClient = new LoreRPC.RevisionService.RevisionServiceClient(mainChannel);
		}

		public void Dispose()
		{
			MainChannel.Dispose();
			AuthChannel.Dispose();
		}
	}

	/// <summary>
	/// A pooled Lore connection that is returned to the pool when disposed
	/// </summary>
	public interface IPooledLoreConnection : IDisposable
	{
		/// <summary>
		/// Gets the repository service client
		/// </summary>
		LoreRPC.RepositoryService.RepositoryServiceClient RepositoryClient { get; }

		/// <summary>
		/// Gets the revision service client
		/// </summary>
		LoreRPC.RevisionService.RevisionServiceClient RevisionClient { get; }

		/// <summary>
		/// Gets the cached repository, or null if not yet set
		/// </summary>
		LoreRPC.Repository? Repository { get; }

		/// <summary>
		/// Sets the repository for this connection (caches it for reuse)
		/// </summary>
		void SetRepository(LoreRPC.Repository repository);

		/// <summary>
		/// Ensures authentication is complete and valid
		/// </summary>
		Task EnsureAuthenticatedAsync(CancellationToken cancellationToken);

		/// <summary>
		/// Ensures multiresource token is obtained for the given repository
		/// </summary>
		Task EnsureMultiresourceTokenAsync(string repositoryResourceId, CancellationToken cancellationToken);
	}

	/// <summary>
	/// Handle to a pooled connection that returns it to the pool on dispose
	/// </summary>
	internal sealed class LorePooledConnectionHandle : IPooledLoreConnection
	{
		readonly LoreService _owner;
		LorePooledConnection? _inner;

		public LoreRPC.RepositoryService.RepositoryServiceClient RepositoryClient
			=> _inner!.RepositoryClient;

		public LoreRPC.RevisionService.RevisionServiceClient RevisionClient
			=> _inner!.RevisionClient;

		public LoreRPC.Repository? Repository => _inner!.Repository;

		public LorePooledConnectionHandle(LoreService owner, LorePooledConnection inner)
		{
			_owner = owner;
			_inner = inner;
		}

		public void SetRepository(LoreRPC.Repository repository)
		{
			_inner!.Repository = repository;
		}

		public async Task EnsureAuthenticatedAsync(CancellationToken cancellationToken)
		{
			if (_inner!.Credentials.IsExpiredAt(_owner.UtcNow) || _inner.Credentials.UserToken == null)
			{
				await _owner.RefreshUserTokenAsync(_inner, cancellationToken);
			}
		}

		public async Task EnsureMultiresourceTokenAsync(string repositoryResourceId, CancellationToken cancellationToken)
		{
			await EnsureAuthenticatedAsync(cancellationToken);

			if (_inner!.Credentials.MultiresourceToken == null || _inner.Credentials.IsExpiredAt(_owner.UtcNow))
			{
				await _owner.RefreshMultiresourceTokenAsync(_inner, repositoryResourceId, cancellationToken);
			}
		}

		public void Dispose()
		{
			if (_inner != null)
			{
				_owner.ReleasePooledConnection(_inner);
				_inner = null;
			}
		}
	}

	#endregion
}
