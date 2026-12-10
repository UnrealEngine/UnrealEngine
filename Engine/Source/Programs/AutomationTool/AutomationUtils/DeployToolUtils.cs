// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Server;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Nodes;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;

#nullable enable

namespace AutomationTool;

/// <summary>
/// Shared library for deploying tool updates through Horde. Callable directly from C# BuildGraph
/// scripts, as well as from the BuildGraph &lt;DeployTool&gt; task.
/// </summary>
public partial class CommandUtils
{
	/// <summary>
	/// Settings file format used to override the Horde server/token for a deployment
	/// </summary>
	class DeployToolSettings
	{
		public string Server { get; set; } = String.Empty;
		public string? Token { get; set; }
	}

	/// <summary>
	/// Uploads a new deployment for a tool to Horde.
	/// </summary>
	/// <param name="hordeClient">Horde client to use for the upload</param>
	/// <param name="toolId">Identifier for the tool</param>
	/// <param name="version">Version number for the new tool</param>
	/// <param name="file">Zip file containing files to upload. Mutually exclusive with <paramref name="directory"/>.</param>
	/// <param name="directory">Directory to upload for the tool. Mutually exclusive with <paramref name="file"/>.</param>
	/// <param name="duration">Duration over which to roll out the tool, in minutes.</param>
	/// <param name="createPaused">Whether to create the deployment as paused</param>
	/// <param name="cancellationToken">Cancellation token for the operation</param>
	/// <returns>Identifier for the new deployment</returns>
	public static async Task<ToolDeploymentId> DeployToolAsync(IHordeClient hordeClient, ToolId toolId, string version, FileReference? file = null, DirectoryReference? directory = null, double? duration = null, bool? createPaused = null, CancellationToken cancellationToken = default)
	{
		if (file == null && directory == null)
		{
			throw new ArgumentException("Either a file or a directory must be specified for the tool contents", nameof(file));
		}
		if (file != null && directory != null)
		{
			throw new ArgumentException("Only one of a file or a directory may be specified for the tool contents", nameof(file));
		}

		using HordeHttpClient hordeHttpClient = hordeClient.CreateHttpClient();

		GetServerInfoResponse infoResponse = await hordeHttpClient.GetServerInfoAsync(cancellationToken);
		Logger.LogInformation("Uploading {ToolId} to {ServerUrl} (Version: {Version}, API v{ApiVersion})...", toolId, hordeClient.ServerUrl, infoResponse.ServerVersion, (int)infoResponse.ApiVersion);

		BlobSerializerOptions serializerOptions = BlobSerializerOptions.Create(infoResponse.ApiVersion);

		IHashedBlobRef handle;

		IStorageNamespace storageNamespace = hordeClient.GetStorageNamespace(toolId);
		await using (IBlobWriter blobWriter = storageNamespace.CreateBlobWriter($"{toolId}", serializerOptions: serializerOptions))
		{
			DirectoryNode sandbox = new DirectoryNode();
			if (file != null)
			{
				using FileStream stream = FileReference.Open(file, FileMode.Open, FileAccess.Read);
				await sandbox.CopyFromZipStreamAsync(stream, blobWriter, new ChunkingOptions(), cancellationToken);
			}
			else
			{
				await sandbox.AddFilesAsync(directory!.ToDirectoryInfo(), blobWriter, cancellationToken: cancellationToken);
			}
			handle = await blobWriter.WriteBlobAsync(sandbox, cancellationToken);
			await blobWriter.FlushAsync(cancellationToken);
		}

		HashedBlobRefValue locator = handle.GetRefValue();
		ToolDeploymentId deploymentId = await hordeHttpClient.CreateToolDeploymentAsync(toolId, version, duration, createPaused, locator, cancellationToken);
		Logger.LogInformation("Created {ToolId} deployment {DeploymentId}", toolId, deploymentId);

		return deploymentId;
	}

	/// <summary>
	/// Uploads a new deployment for a tool to Horde, resolving the client to use from an optional settings file.
	/// Uses the ambient Horde client (<see cref="ServiceProvider"/>) when no settings file is given.
	/// </summary>
	/// <param name="toolId">Identifier for the tool</param>
	/// <param name="version">Version number for the new tool</param>
	/// <param name="file">Zip file containing files to upload. Mutually exclusive with <paramref name="directory"/>.</param>
	/// <param name="directory">Directory to upload for the tool. Mutually exclusive with <paramref name="file"/>.</param>
	/// <param name="duration">Duration over which to roll out the tool, in minutes.</param>
	/// <param name="createPaused">Whether to create the deployment as paused</param>
	/// <param name="settingsFile">Settings file to use for the deployment. Should be a JSON file containing server name and access token.</param>
	/// <param name="cancellationToken">Cancellation token for the operation</param>
	/// <returns>Identifier for the new deployment</returns>
	public static async Task<ToolDeploymentId> DeployToolAsync(ToolId toolId, string version, FileReference? file = null, DirectoryReference? directory = null, double? duration = null, bool? createPaused = null, FileReference? settingsFile = null, CancellationToken cancellationToken = default)
	{
		DeployToolSettings? settings = null;
		if (settingsFile != null)
		{
			if (!FileReference.Exists(settingsFile))
			{
				throw new AutomationException($"Settings file '{settingsFile}' does not exist");
			}

			byte[] settingsData = await FileReference.ReadAllBytesAsync(settingsFile, cancellationToken);
			JsonSerializerOptions jsonOptions = new JsonSerializerOptions { AllowTrailingCommas = true, ReadCommentHandling = JsonCommentHandling.Skip, PropertyNameCaseInsensitive = true };

			settings = JsonSerializer.Deserialize<DeployToolSettings>(settingsData, jsonOptions);
			if (settings == null)
			{
				throw new AutomationException($"Unable to read settings file {settingsFile}");
			}
			else if (String.IsNullOrEmpty(settings.Server))
			{
				throw new AutomationException($"Missing 'server' key from {settingsFile}");
			}
		}

		if (settings == null)
		{
			IHordeClient hordeClient = ServiceProvider.GetRequiredService<IHordeClient>();
			return await DeployToolAsync(hordeClient, toolId, version, file, directory, duration, createPaused, cancellationToken);
		}

		ServiceCollection serviceCollection = new ServiceCollection();
		serviceCollection.Configure<HordeOptions>(options =>
		{
			if (!String.IsNullOrEmpty(settings.Server))
			{
				options.ServerUrl = new Uri(settings.Server);
			}
			if (!String.IsNullOrEmpty(settings.Token))
			{
				options.AccessToken = settings.Token;
			}
		});
		serviceCollection.AddLogging(builder => builder.AddProvider(ServiceProvider.GetRequiredService<ILoggerProvider>()));
		serviceCollection.AddHttpClient();
		serviceCollection.AddHorde();

		await using Microsoft.Extensions.DependencyInjection.ServiceProvider scopedServiceProvider = serviceCollection.BuildServiceProvider();
		IHordeClient scopedHordeClient = scopedServiceProvider.GetRequiredService<IHordeClient>();

		return await DeployToolAsync(scopedHordeClient, toolId, version, file, directory, duration, createPaused, cancellationToken);
	}
}