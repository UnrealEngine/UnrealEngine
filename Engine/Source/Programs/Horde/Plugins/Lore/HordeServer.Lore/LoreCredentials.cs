// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		/// Resource ID the multiresource token was issued for. A pooled connection can serve
		/// requests for different repositories, so a cached token is only valid for the
		/// resource it was issued against.
		/// </summary>
		public string? MultiresourceResourceId { get; private set; }

		/// <summary>
		/// When the current token expires
		/// </summary>
		public DateTime? ExpiresAt { get; private set; }

		/// <summary>
		/// When the user token expires. Tracked separately from <see cref="ExpiresAt"/> because
		/// <see cref="SetMultiresourceToken"/> overwrites that with the multiresource token's expiry;
		/// <see cref="ClearMultiresourceToken"/> needs the user token's own expiry to restore.
		/// </summary>
		DateTime? _userTokenExpiresAt;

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
			_userTokenExpiresAt = expiresAt;
			ExpiresAt = expiresAt;
		}

		/// <summary>
		/// Drops the multiresource token so the next call falls back to the user token.
		/// </summary>
		/// <remarks>
		/// Must be called before exchanging the user token for a multiresource token. The auth channel
		/// shares this instance's <c>CallCredentials</c> interceptor, and the interceptor prefers
		/// <see cref="MultiresourceToken"/> unconditionally - so without this the exchange RPC goes out
		/// bearing the PREVIOUS repository's resource-scoped token and its
		/// <c>urc-repository-id-bin</c> header. The auth service then either rejects it, or issues a
		/// token still scoped to the wrong repository.
		/// </remarks>
		public void ClearMultiresourceToken()
		{
			MultiresourceToken = null;
			MultiresourceResourceId = null;
			RepositoryId = null;
			ExpiresAt = _userTokenExpiresAt;
		}

		/// <summary>
		/// Sets the multiresource token for a specific repository
		/// </summary>
		public void SetMultiresourceToken(string token, string resourceId, byte[] repositoryId, DateTime expiresAt)
		{
			MultiresourceToken = token;
			MultiresourceResourceId = resourceId;
			RepositoryId = repositoryId;
			ExpiresAt = expiresAt;
		}

		/// <summary>
		/// Whether the multiresource token must be refreshed before serving a request for the given
		/// resource: missing, expired, or issued for a different resource sharing this connection.
		/// </summary>
		public bool NeedsMultiresourceRefresh(string resourceId, DateTime utcNow)
			=> MultiresourceToken == null
				|| IsExpiredAt(utcNow)
				|| !String.Equals(MultiresourceResourceId, resourceId, StringComparison.Ordinal);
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
		public LoreRPC.Model.V1.Repository? Repository { get; set; }

		/// <summary>
		/// When this connection should be considered expired
		/// </summary>
		public DateTime ExpiresAt { get; }

		// Pre-created clients for reuse. Auth stays on the legacy epic_urc package; everything
		// else is on the lore.*.v1 surface.
		public LoreRPC.Environment.V1.EnvironmentService.EnvironmentServiceClient EnvironmentClient { get; }
		public LoreRPC.UrcAuthApi.UrcAuthApiClient AuthClient { get; }
		public LoreRPC.Repository.V1.RepositoryService.RepositoryServiceClient RepositoryClient { get; }
		public LoreRPC.Revision.V1.RevisionService.RevisionServiceClient RevisionClient { get; }
		public LoreRPC.ThinClient.V1.ThinClientService.ThinClientServiceClient ThinClientClient { get; }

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
			EnvironmentClient = new LoreRPC.Environment.V1.EnvironmentService.EnvironmentServiceClient(mainChannel);
			AuthClient = new LoreRPC.UrcAuthApi.UrcAuthApiClient(authChannel);
			RepositoryClient = new LoreRPC.Repository.V1.RepositoryService.RepositoryServiceClient(mainChannel);
			RevisionClient = new LoreRPC.Revision.V1.RevisionService.RevisionServiceClient(mainChannel);
			ThinClientClient = new LoreRPC.ThinClient.V1.ThinClientService.ThinClientServiceClient(mainChannel);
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
		LoreRPC.Repository.V1.RepositoryService.RepositoryServiceClient RepositoryClient { get; }

		/// <summary>
		/// Gets the revision service client
		/// </summary>
		LoreRPC.Revision.V1.RevisionService.RevisionServiceClient RevisionClient { get; }

		/// <summary>
		/// Gets the thin-client service client (revision info, diffs, trees)
		/// </summary>
		LoreRPC.ThinClient.V1.ThinClientService.ThinClientServiceClient ThinClientClient { get; }

		/// <summary>
		/// Gets the cached repository, or null if not yet set
		/// </summary>
		LoreRPC.Model.V1.Repository? Repository { get; }

		/// <summary>
		/// Sets the repository for this connection (caches it for reuse)
		/// </summary>
		void SetRepository(LoreRPC.Model.V1.Repository repository);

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

		public LoreRPC.Repository.V1.RepositoryService.RepositoryServiceClient RepositoryClient
			=> _inner!.RepositoryClient;

		public LoreRPC.Revision.V1.RevisionService.RevisionServiceClient RevisionClient
			=> _inner!.RevisionClient;

		public LoreRPC.ThinClient.V1.ThinClientService.ThinClientServiceClient ThinClientClient
			=> _inner!.ThinClientClient;

		public LoreRPC.Model.V1.Repository? Repository => _inner!.Repository;

		public LorePooledConnectionHandle(LoreService owner, LorePooledConnection inner)
		{
			_owner = owner;
			_inner = inner;
		}

		public void SetRepository(LoreRPC.Model.V1.Repository repository)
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

			// Refresh on scope mismatch as well as expiry: the cached token may have been
			// issued for a different repository sharing this pooled connection.
			if (_inner!.Credentials.NeedsMultiresourceRefresh(repositoryResourceId, _owner.UtcNow))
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
