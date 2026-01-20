// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;

namespace EpicGames.OIDC;

/// <summary>
/// An in-memory token store without encryption, intended for testing
/// </summary>
// ReSharper disable once ClassNeverInstantiated.Global
public class InMemoryTokenStore : ITokenStore
{
	private readonly Dictionary<string, string> _providerToRefreshToken = new();
	private readonly Dictionary<string, (string Token, DateTimeOffset Expiry)> _providerToAccessToken = new();

	/// <inheritdoc/>
	public virtual bool TryGetRefreshToken(string oidcProvider, out string refreshToken)
	{
		if (!_providerToRefreshToken.TryGetValue(oidcProvider, out string? result))
		{
			refreshToken = "";
			return false;
		}

		refreshToken = result;
		return true;
	}

	/// <inheritdoc/>
	public virtual void AddRefreshToken(string providerIdentifier, string refreshToken)
	{
		_providerToRefreshToken[providerIdentifier] = refreshToken;
	}

	/// <inheritdoc/>
	public virtual bool TryGetAccessToken(string oidcProvider, out string accessToken, out DateTimeOffset expiry)
	{
		if (!_providerToAccessToken.TryGetValue(oidcProvider, out (string Token, DateTimeOffset Expiry) cached))
		{
			accessToken = "";
			expiry = DateTimeOffset.MinValue;
			return false;
		}

		accessToken = cached.Token;
		expiry = cached.Expiry;
		return true;
	}

	/// <inheritdoc/>
	public virtual void AddAccessToken(string providerIdentifier, string accessToken, DateTimeOffset expiry)
	{
		_providerToAccessToken[providerIdentifier] = (accessToken, expiry);
	}

	/// <inheritdoc/>
	public virtual void Save()
	{
		// No need - data exists only in-memory
	}

	/// <summary>
	/// Dispose method
	/// </summary>
	/// <param name="disposing"></param>
	protected virtual void Dispose(bool disposing)
	{
		if (disposing)
		{
			// no resources to release
		}
	}

	/// <inheritdoc/>
	public void Dispose()
	{
		Dispose(true);
		GC.SuppressFinalize(this);
	}
}
