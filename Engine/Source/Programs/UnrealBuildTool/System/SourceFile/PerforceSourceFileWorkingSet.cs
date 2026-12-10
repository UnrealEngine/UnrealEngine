// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// Determines the working set from the files currently open for edit in the local Perforce client
/// </summary>
class PerforceSourceFileWorkingSet : ISourceFileWorkingSet
{
	/// <summary>
	/// The set of files open in the current client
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
	/// Query Perforce for the files open in the current client.
	/// </summary>
	/// <returns>The set of files open in the current client, or an empty set if the query fails.</returns>
	static HashSet<FileItem> QueryWorkingSet() => PerforceOpenedWorkingSetAsync().GetAwaiter().GetResult();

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
	/// <returns>The set of local file paths open in the current client</returns>
	static async Task<HashSet<FileItem>> FStatAsync(IPerforceConnection connection)
	{
		using TelemetrySpan _ = UbtTracer.StartSpan("Perforce FStat");
		using CancellationTokenSource cts = new(s_fstatTimeout);
		return await connection.FStatAsync(FStatOptions.OnlyOpenInWorkspace, FileSpecList.Any, cts.Token)
			.Where(x => !String.IsNullOrEmpty(x.ClientFile))
			.Select(x => x.ClientFile)
			.OfType<string>()
			.Select(FileItem.GetItemByPath)
			.ToHashSetAsync();
	}

	/// <summary>
	/// Query the local (client) paths of the files open in the current client workspace.
	/// </summary>
	/// <returns>The set of files open in the current client, or an empty set if the query fails.</returns>
	static async Task<HashSet<FileItem>> PerforceOpenedWorkingSetAsync()
	{
		try
		{
			using IPerforceConnection connection = await ConnectAsync();
			return await FStatAsync(connection);
		}
		catch (Exception ex)
		{
			Log.Logger.LogWarning(ex, "Unable to determine perforce open files working set: {Message}", ex.Message);
			return [];
		}
	}
}
