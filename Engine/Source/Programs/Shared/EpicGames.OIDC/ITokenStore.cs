// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Diagnostics.CodeAnalysis;
using System.Runtime.InteropServices;
using System.Text.Json.Serialization;
using Microsoft.Extensions.DependencyInjection;

#pragma warning disable CS1591 // Missing XML documentation on public types

namespace EpicGames.OIDC
{
	/// <summary>
	/// JSON serialization context for ProviderTokenData
	/// </summary>
	[JsonSerializable(typeof(ProviderTokenData))]
	public partial class ProviderTokenDataContext : JsonSerializerContext
	{
	}

	/// <summary>
	/// Token data stored per provider (shared across all token store implementations)
	/// </summary>
	public class ProviderTokenData
	{
		public string RefreshToken { get; set; } = string.Empty;
		public string? AccessToken { get; set; }
		public long? AccessTokenExpireTime { get; set; }
	}

	public interface ITokenStore : IDisposable
	{
		public bool TryGetRefreshToken(string oidcProvider, [MaybeNullWhen(false)] out string refreshToken);

		public void AddRefreshToken(string providerIdentifier, string refreshToken);

		public bool TryGetAccessToken(string oidcProvider, [MaybeNullWhen(false)] out string accessToken, out DateTimeOffset expiry);

		public void AddAccessToken(string providerIdentifier, string accessToken, DateTimeOffset expiry);

		public void Save();
	}

	public static class TokenStoreFactory
	{
		public static ITokenStore CreateTokenStore(IServiceProvider provider)
		{
			if (RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
			{
				return ActivatorUtilities.CreateInstance<WindowsTokenStore>(provider);
			}
			else if (RuntimeInformation.IsOSPlatform(OSPlatform.OSX))
			{
				return ActivatorUtilities.CreateInstance<MacOSTokenStore>(provider);
			}
			else if (RuntimeInformation.IsOSPlatform(OSPlatform.Linux))
			{
				return ActivatorUtilities.CreateInstance<FilesystemTokenStore>(provider);
			}

			throw new NotSupportedException("Unknown platform when attempting to create ITokenStore");
		}

		public static ITokenStore CreateTokenStore()
		{
			if (RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
			{
				return new WindowsTokenStore();
			}
			else if (RuntimeInformation.IsOSPlatform(OSPlatform.OSX))
			{
				return new MacOSTokenStore();
			}
			else if (RuntimeInformation.IsOSPlatform(OSPlatform.Linux))
			{
				return new FilesystemTokenStore();
			}

			throw new NotSupportedException("Unknown platform when attempting to create ITokenStore");
		}
	}
}