// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Secrets;
using Microsoft.Extensions.Logging;

#nullable enable

namespace AutomationTool;

/// <summary>
/// Helpers for using Horde secrets referenced as 'secret-id.property'. Secrets are read with
/// <see cref="CommandUtils.GetHordeSecretAsync(SecretId, string, CancellationToken)"/>.
/// </summary>
public static class HordeSecretUtils
{
	static ILogger Logger => Log.Logger;

	/// <summary>
	/// Sets an environment variable for the current process to the value of a Horde secret property.
	/// </summary>
	/// <param name="name">Name of the environment variable to set</param>
	/// <param name="secret">Secret reference, eg. 'my-secret.property'</param>
	/// <param name="cancellationToken">Cancellation token for the operation</param>
	public static async Task SetEnvironmentVariableFromSecretAsync(string name, string secret, CancellationToken cancellationToken = default)
	{
		(SecretId secretId, string propertyName) = ParseSecretReference(secret);
		string value = await CommandUtils.GetHordeSecretAsync(secretId, propertyName, cancellationToken);

		Logger.LogInformation("Setting environment variable {Name} to value of secret {Secret}", name, secret);
		Environment.SetEnvironmentVariable(name, value);
	}

	static (SecretId SecretId, string PropertyName) ParseSecretReference(string secret)
	{
		Match match = Regex.Match(secret, @"^([^\.]+)\.([^\.]+)$");
		if (!match.Success)
		{
			throw new AutomationException($"Invalid secret name '{secret}'. Expected a secret id followed by property name, eg. 'my-secret.property'.");
		}
		return (new SecretId(match.Groups[1].Value), match.Groups[2].Value);
	}
}
