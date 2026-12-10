// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde;

namespace UnrealToolbox
{
	/// <summary>
	/// Reference to a Horde client instance. Should be disposed of when done.
	/// </summary>
	interface IHordeClientRef : IDisposable
	{
		/// <summary>
		/// The client instance
		/// </summary>
		IHordeClient Client { get; }
	}

	/// <summary>
	/// Accessor for a <see cref="IHordeClient"/> instance which can be recreated in response to config changes. 
	/// </summary>
	interface IHordeClientProvider
	{
		/// <summary>
		/// Event signalled whenever the connection state changes
		/// </summary>
		event Action? OnStateChanged;

		/// <summary>
		/// Event signalled whenever the access token state changes
		/// </summary>
		event Action? OnAccessTokenStateChanged;

		/// <summary>
		/// Resets the current client and creates a new one with the latest settings.
		/// </summary>
		void Reset();

		/// <summary>
		/// Gets a reference to the current client instance. These references should be kept as short as possible.
		/// </summary>
		IHordeClientRef? GetClientRef();

		/// <summary>
		/// Gets a short-lived reference whose authentication state is isolated from interactive sign-in.
		/// Callers must use noninteractive authentication on this client.
		/// </summary>
		/// <remarks>
		/// The default implementation is for providers that do not expose interactive sign-in.
		/// Providers supporting interactive sign-in must override this method with a separate authentication state.
		/// </remarks>
		IHordeClientRef? GetNonInteractiveClientRef() => GetClientRef();
	}

	static class HordeClientProviderExtensions
	{
		public static bool ResetIfSessionExpired(this IHordeClientProvider provider)
		{
			using (IHordeClientRef? clientRef = provider.GetClientRef())
			{
				if (clientRef == null || clientRef.Client.HasValidAccessToken())
				{
					return false;
				}
			}

			provider.Reset();
			return true;
		}
	}
}
