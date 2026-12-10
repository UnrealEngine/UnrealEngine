// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Horde;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool;

/// <summary>
/// Shares Horde clients between the UBA executors that UnrealBuildTool creates for each build pass, so a build logs in to each server once.
/// </summary>
internal sealed class UBAHordeClientCache
{
	/// <summary>
	/// The cache used by the UBA executors.
	/// </summary>
	internal static UBAHordeClientCache Instance { get; } = new();

	/// <summary>
	/// Gets the client for a Horde server, creating it on first use.
	/// </summary>
	/// <param name="serverUrl">URL of the server, or null for the default server.</param>
	/// <param name="accessToken">Access token for the server, or null to log in with OIDC.</param>
	/// <param name="verboseAuthLogging">Whether to log OIDC authentication in detail.</param>
	/// <param name="allowAuthPrompt">Whether the client may open a browser to log in.</param>
	/// <returns>The client for the server.</returns>
	internal IHordeClient GetClient(Uri? serverUrl, string? accessToken, bool verboseAuthLogging, bool allowAuthPrompt)
	{
		lock (_lock)
		{
			(Uri?, string?, bool, bool) key = (serverUrl, accessToken, verboseAuthLogging, allowAuthPrompt);
			if (!_serviceProviders.TryGetValue(key, out ServiceProvider? serviceProvider))
			{
				serviceProvider = CreateServiceProvider(serverUrl, accessToken, verboseAuthLogging, allowAuthPrompt);
				_serviceProviders.Add(key, serviceProvider);
			}
			return serviceProvider.GetRequiredService<IHordeClient>();
		}
	}

	/// <summary>
	/// Disposes every client, which cancels any login still waiting for the browser. Must run before UnrealBuildTool exits, since a login
	/// runs on a foreground thread and would keep the process alive until the login times out.
	/// </summary>
	/// <returns>Task that completes once every client is disposed.</returns>
	internal async Task DisposeClientsAsync()
	{
		List<ServiceProvider> serviceProviders;
		lock (_lock)
		{
			serviceProviders = [.. _serviceProviders.Values];
			_serviceProviders.Clear();
		}

		foreach (ServiceProvider serviceProvider in serviceProviders)
		{
			await serviceProvider.DisposeAsync();
		}
	}

	/// <summary>
	/// Determines whether a Horde client may open a browser to log in. Nobody can complete a login on a build machine or from an SSH session,
	/// and on macOS an SSH session can't read or save the token in the keychain, so every run would open another browser window.
	/// </summary>
	/// <param name="isBuildMachine">Whether this is a build machine.</param>
	/// <param name="getEnvironmentVariable">Reads an environment variable, returning null if it isn't set.</param>
	/// <returns>True if the client may open a browser to log in.</returns>
	internal static bool CanPromptForLogin(bool isBuildMachine, Func<string, string?> getEnvironmentVariable)
	{
		bool isSshSession = !String.IsNullOrEmpty(getEnvironmentVariable("SSH_CONNECTION")) || !String.IsNullOrEmpty(getEnvironmentVariable("SSH_CLIENT"));
		return !isBuildMachine && !isSshSession;
	}

	/// <summary>
	/// Protects <see cref="_serviceProviders"/>, since the coordinators of one executor connect in parallel.
	/// </summary>
	private readonly Lock _lock = new();

	/// <summary>
	/// Service provider owning the client for each server URL, access token, logging and prompt setting.
	/// </summary>
	private readonly Dictionary<(Uri?, string?, bool, bool), ServiceProvider> _serviceProviders = [];

	/// <summary>
	/// Creates a service provider holding a Horde client.
	/// </summary>
	/// <param name="serverUrl">URL of the server, or null for the default server.</param>
	/// <param name="accessToken">Access token for the server, or null to log in with OIDC.</param>
	/// <param name="verboseAuthLogging">Whether to log OIDC authentication in detail.</param>
	/// <param name="allowAuthPrompt">Whether the client may open a browser to log in.</param>
	/// <returns>The new service provider.</returns>
	private static ServiceProvider CreateServiceProvider(Uri? serverUrl, string? accessToken, bool verboseAuthLogging, bool allowAuthPrompt)
	{
		ServiceCollection services = new();
		services.AddLogging(builder =>
		{
			builder.AddEpicDefault();
			if (verboseAuthLogging)
			{
				builder.AddFilter("EpicGames.OIDC", LogLevel.Debug);
				builder.AddFilter("EpicGames.Horde.Auth", LogLevel.Debug);
			}
		});
		services.AddHorde(options =>
		{
			options.ServerUrl = serverUrl;
			options.AccessToken = accessToken;
			options.AllowAuthPrompt = allowAuthPrompt;
		});
		return services.BuildServiceProvider();
	}
}
