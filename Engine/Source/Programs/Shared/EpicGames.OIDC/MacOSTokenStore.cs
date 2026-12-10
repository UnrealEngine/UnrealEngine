// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Text;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;

#pragma warning disable CS1591 // Missing XML documentation on public types

namespace EpicGames.OIDC
{
	internal sealed class MacOSTokenStore : ITokenStore
	{
		public MacOSTokenStore()
		{
		}

		/// <summary>
		/// Creates a store that logs when the keychain can't be used.
		/// </summary>
		/// <param name="logger">Logger for keychain failures.</param>
		[ActivatorUtilitiesConstructor]
		public MacOSTokenStore(ILogger<MacOSTokenStore> logger)
		{
			_logger = logger;
		}

		public bool TryGetRefreshToken(string oidcProvider, out string refreshToken)
		{
			KeychainStatus status = KeychainHelper.GetKeychainItem(oidcProvider, out string? token);

			// Every auth attempt reads the token, so a locked keychain is only reported once
			if (status == KeychainStatus.InteractionNotAllowed && !_loggedInteractionNotAllowed)
			{
				_loggedInteractionNotAllowed = true;
				_logger?.LogWarning("Unable to read the refresh token for provider '{Provider}' because the keychain is locked and can't prompt to unlock in this session, such as an SSH session.", oidcProvider);
			}

			if (token == null)
			{
				refreshToken = "";
				return false;
			}

			refreshToken = token;
			return true;
		}

		public void AddRefreshToken(string oidcProvider, string refreshToken)
		{
			KeychainStatus status = KeychainHelper.AddKeychainItem(refreshToken, oidcProvider);
			if (status == KeychainStatus.InteractionNotAllowed)
			{
				_logger?.LogWarning("Unable to save the refresh token for provider '{Provider}' because the keychain is locked and can't prompt to unlock in this session, such as an SSH session. The next session will need to log in again.", oidcProvider);
			}
		}

		public void Dispose()
		{
		}

		/// <summary>
		/// Logger for keychain failures, if one was provided.
		/// </summary>
		private readonly ILogger<MacOSTokenStore>? _logger;

		/// <summary>
		/// Whether a failed read from a locked keychain has been reported.
		/// </summary>
		private bool _loggedInteractionNotAllowed;
	}

	static class KeychainHelper
	{
		private const string OidcTokenIdentifier = "EpicGames OidcToken";

		/// <summary>
		/// Exit code from the security tool for errSecItemNotFound (-25300), since it exits with the low byte of the Security framework's OSStatus.
		/// </summary>
		private const int ItemNotFoundExitCode = 44;

		/// <summary>
		/// Exit code from the security tool for errSecInteractionNotAllowed (-25308), returned when the keychain is locked and the session can't prompt to unlock it.
		/// </summary>
		private const int InteractionNotAllowedExitCode = 36;

		/// <summary>
		/// Maps an exit code from the security tool to a keychain status.
		/// </summary>
		/// <param name="exitCode">Exit code from the security tool.</param>
		/// <returns>The matching status, or null for an exit code with no specific meaning.</returns>
		internal static KeychainStatus? GetStatus(int exitCode) => exitCode switch
		{
			0 => KeychainStatus.Success,
			ItemNotFoundExitCode => KeychainStatus.NotFound,
			InteractionNotAllowedExitCode => KeychainStatus.InteractionNotAllowed,
			_ => null,
		};

		/// <summary>
		/// Runs the security tool with the given verb and arguments.
		/// </summary>
		/// <param name="verb">Command for the security tool.</param>
		/// <param name="args">Arguments for the command.</param>
		/// <param name="output">Receives the standard output of the command.</param>
		/// <returns>The status of the command. Throws for an exit code with no specific meaning.</returns>
		private static KeychainStatus RunKeychainHandler(string verb, List<string> args, out string output)
		{
			ProcessStartInfo startInfo = new()
			{
				FileName = "security",
				RedirectStandardOutput = true,
				RedirectStandardError = true
			};
			startInfo.ArgumentList.Add(verb);
			foreach (string s in args)
			{
				startInfo.ArgumentList.Add(s);
			}

			using Process p = Process.Start(startInfo) ?? throw new Exception("Failed to run \"security\" to interact with keychain");

			StringBuilder sb = new();
			p.OutputDataReceived += (o, e) => { sb.Append(e.Data); };
			p.BeginOutputReadLine();
			p.WaitForExit();

			KeychainStatus status = GetStatus(p.ExitCode) ?? throw new Exception($"Unhandled exitcode {p.ExitCode} when interacting with keychain");
			output = sb.ToString();
			return status;
		}

		/// <summary>
		/// Adds or updates the OIDC token item for the given account.
		/// </summary>
		/// <param name="dataToEncrypt">Secret to store.</param>
		/// <param name="itemIdentifier">Account name of the item.</param>
		/// <returns>The status of the update, such as <see cref="KeychainStatus.InteractionNotAllowed"/> when the keychain is locked.</returns>
		public static KeychainStatus AddKeychainItem(string dataToEncrypt, string itemIdentifier)
		{
			return RunKeychainHandler("add-generic-password", [
				"-a",
				itemIdentifier,
				"-s",
				OidcTokenIdentifier,
				"-U",
				"-w",
				dataToEncrypt
			], out _);
		}

		/// <summary>
		/// Reads the OIDC token item for the given account.
		/// </summary>
		/// <param name="itemIdentifier">Account name of the item.</param>
		/// <param name="item">Receives the secret, or null if it couldn't be read.</param>
		/// <returns>The status of the read, such as <see cref="KeychainStatus.NotFound"/> or <see cref="KeychainStatus.InteractionNotAllowed"/>.</returns>
		public static KeychainStatus GetKeychainItem(string itemIdentifier, out string? item)
		{
			KeychainStatus status = RunKeychainHandler("find-generic-password", [
				"-a",
				itemIdentifier,
				"-s",
				OidcTokenIdentifier,
				"-w"
			], out string output);

			item = status == KeychainStatus.Success ? output : null;
			return status;
		}
	}

	/// <summary>
	/// Outcome of a macOS keychain command.
	/// </summary>
	internal enum KeychainStatus
	{
		/// <summary>
		/// The command succeeded.
		/// </summary>
		Success,

		/// <summary>
		/// The item doesn't exist.
		/// </summary>
		NotFound,

		/// <summary>
		/// The keychain is locked and the session can't prompt to unlock it, such as an SSH session.
		/// </summary>
		InteractionNotAllowed,
	}
}