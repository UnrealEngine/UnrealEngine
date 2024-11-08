// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Controls;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Nodes;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.Logging;
using Microsoft.Win32;

namespace UnrealToolbox.Plugins.Artifacts
{
	class ArtifactsPlugin : IToolboxPlugin
	{
		readonly IHordeClientProvider _hordeClientProvider;
		readonly ILogger _logger;

		public string Name
			=> "Artifact Downloader";

		public IconSource Icon
			=> new SymbolIconSource() { Symbol = Symbol.Download };

		public ArtifactsPlugin(IHordeClientProvider hordeClientProvider, ILogger<ArtifactsPlugin> logger)
		{
			_hordeClientProvider = hordeClientProvider;
			_logger = logger;
		}

		public bool Refresh()
			=> false;

		public ToolboxPluginStatus GetStatus()
			=> ToolboxPluginStatus.Default;

		public bool HasSettingsPage()
			=> false;

		public Control CreateSettingsPage(SettingsContext context)
			=> throw new NotSupportedException();

		public void PopulateContextMenu(NativeMenu contextMenu)
		{
			NativeMenuItem menuItem = new NativeMenuItem("Open artifact...");
			menuItem.Click += MenuItem_Click;
			contextMenu.Add(menuItem);
		}

		private void MenuItem_Click(object? sender, EventArgs e)
		{
			_ = DownloadAsync((string?)null, CancellationToken.None);
		}

		public ValueTask DisposeAsync()
			=> default;

		public async Task DownloadAsync(string? artifactFile, CancellationToken cancellationToken)
		{
			DownloadOptionsWindow window = new DownloadOptionsWindow(artifactFile, _hordeClientProvider);
			window.Show();

			DownloadOptions? options = await window.Result;
			if (options != null)
			{
				await DownloadAsync(options, cancellationToken);
			}
		}

		public async Task DownloadAsync(DownloadOptions options, CancellationToken cancellationToken)
		{
			DownloadProgressViewModel progress = new DownloadProgressViewModel();

			using CancellationTokenSource cancellationTokenSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);

			EventHandler? closedEventHandler = (_, _) => cancellationTokenSource.Cancel();

			DownloadProgressWindow progressWindow = new DownloadProgressWindow(progress);
			progressWindow.Closed += closedEventHandler;
			progressWindow.Show();

			try
			{
				CancellationToken linkedCancellationToken = cancellationTokenSource.Token;

				DirectoryReference stateFolder = DirectoryReference.Combine(options.OutputDir, ".ugs");
				DirectoryReference.CreateDirectory(stateFolder);

				Uri serverUrl = new Uri(options.BaseUrl.GetLeftPart(UriPartial.Authority));

				using IHordeClientRef? hordeClientRef = _hordeClientProvider.GetClientRef();
				if (hordeClientRef != null)
				{
					IHordeClient hordeClient = hordeClientRef.Client;
					IStorageNamespace storageNamespace = hordeClient.GetStorageNamespace(options.BaseUrl.AbsolutePath);

					progress.Status = "Connecting to server...";

					IBlobRef<DirectoryNode>? blobRef = await storageNamespace.ReadRefAsync<DirectoryNode>(options.RefName, cancellationToken: linkedCancellationToken);

					DirectoryNode node = await blobRef.ReadBlobAsync(cancellationToken: linkedCancellationToken);
					progress.SetTotalSize(node.Length);

					progress.Status = "Starting...";
					await blobRef.ExtractAsync(options.OutputDir.ToDirectoryInfo(), new ExtractOptions { Progress = progress, ProgressUpdateFrequency = TimeSpan.FromSeconds(0.2) }, _logger, linkedCancellationToken);

					progress.Status = "Download complete.";
				}

				progress.OpenFolderPath = options.OutputDir.ToString();
			}
			catch (OperationCanceledException)
			{
				progressWindow.Close();
			}
			catch (Exception ex)
			{
				progress.ErrorMessage = $"Error while downloading artifact: {ex.ToString()}";
			}
			finally
			{
				progress.IsRunning = false;
				progressWindow.Closed -= closedEventHandler;
			}
		}

		public static void RegisterFileAssociations(string application)
		{
			string progId = "UnrealGameSync.Artifact";

			using (RegistryKey baseKey = Registry.CurrentUser.CreateSubKey("SOFTWARE\\Classes"))
			{
				using (RegistryKey extensionKey = baseKey.CreateSubKey(".uartifact"))
				{
					extensionKey.SetValue("", progId);
				}

				using (RegistryKey progKey = baseKey.CreateSubKey(progId))
				{
					progKey.SetValue("", "Horde artifact descriptor");

					using (RegistryKey defaultIconKey = progKey.CreateSubKey("DefaultIcon"))
					{
						defaultIconKey.SetValue("", $"\"{application}\",0");
					}

					using (RegistryKey shellKey = progKey.CreateSubKey("Shell"))
					{
						using (RegistryKey openKey = shellKey.CreateSubKey("open"))
						{
							using RegistryKey commandKey = openKey.CreateSubKey("command");
							commandKey.SetValue("", $"\"{application}\" -artifact=\"%1\"");
						}
					}
				}
			}
		}
	}
}
