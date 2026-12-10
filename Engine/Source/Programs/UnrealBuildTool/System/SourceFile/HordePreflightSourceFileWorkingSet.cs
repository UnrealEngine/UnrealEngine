// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Horde.Utilities;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// Determines the working set from the files modified by a preflight on a build machine
/// </summary>
class HordePreflightSourceFileWorkingSet : ISourceFileWorkingSet
{
	/// <summary>
	/// The set of files modified by the preflight change
	/// </summary>
	static readonly Lazy<HashSet<FileItem>> s_workingSet = new(QueryWorkingSet);

	/// <summary>
	/// Maximum time to wait for the fstat query to complete before giving up
	/// </summary>
	static readonly TimeSpan s_fstatTimeout = TimeSpan.FromSeconds(30);

	/// <inheritdoc/>
	public void Dispose()
	{
	}

	/// <inheritdoc/>
	public bool Contains(FileItem file) => file.Exists && !file.HasExtension(".gen.cpp") && s_workingSet.Value.Contains(file);

	/// <summary>
	/// Query Perforce for the files opened in the preflight changelist.
	/// </summary>
	/// <returns>The set of files modified by the preflight, or an empty set if not a preflight or the query fails.</returns>
	static HashSet<FileItem> QueryWorkingSet() => HordeEnvVars.PreflightChange.HasValue
			? PerforceShelfWorkingSetAsync(HordeEnvVars.PreflightChange.Value).GetAwaiter().GetResult()
			: [];

	/// <summary>
	/// Connect to perforce
	/// </summary>
	/// <returns>An open connection to the Perforce server</returns>
	static async Task<IPerforceConnection> ConnectAsync()
	{
		using TelemetrySpan perforceSpan = UbtTracer.StartSpan("Perforce Connect");
		return await PerforceConnection.CreateAsync(Log.Logger);
	}

	/// <summary>
	/// Run fstat command
	/// </summary>
	/// <param name="connection">Open connection to the Perforce server</param>
	/// <param name="changeNumber">The preflight changelist whose shelved files to query</param>
	/// <returns>The set of local file paths shelved in the changelist</returns>
	static async Task<HashSet<FileItem>> FStatAsync(IPerforceConnection connection, int changeNumber)
	{
		using TelemetrySpan _ = UbtTracer.StartSpan("Perforce FStat");
		using CancellationTokenSource cts = new(s_fstatTimeout);
		return await connection.FStatAsync(
			afterChangeNumber: -1,
			onlyChangeNumber: changeNumber,
			filter: null,
			fields: null,
			maxFiles: -1,
			options: FStatOptions.OnlyShelved,
			fileSpecs: FileSpecList.Any,
			cancellationToken: cts.Token
		)
			.Where(x => !String.IsNullOrEmpty(x.ClientFile))
			.Select(x => x.ClientFile)
			.OfType<string>()
			.Order()
			.Select(FileItem.GetItemByPath)
			.ToHashSetAsync();
	}

	/// <summary>
	/// Query the local (client) paths of the files shelved in the preflight changelist.
	/// </summary>
	static async Task<HashSet<FileItem>> PerforceShelfWorkingSetAsync(int changeNumber)
	{
		try
		{
			using IPerforceConnection connection = await ConnectAsync();
			return await FStatAsync(connection, changeNumber);
		}
		catch (Exception ex)
		{
			Log.Logger.LogInformation(ex, "Unable to determine preflight working set for changelist {Change}: {Message}", changeNumber, ex.Message);
			return [];
		}
	}
}
