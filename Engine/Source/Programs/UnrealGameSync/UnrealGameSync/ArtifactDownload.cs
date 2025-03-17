// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Nodes;
using EpicGames.OIDC;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Win32;
using UnrealGameSync.Forms;

namespace UnrealGameSync
{
	class ArtifactDownload
	{
		class CopyProgressAdapter : IProgress<IExtractStats>
		{
			readonly IProgress<string> _inner;

			public CopyProgressAdapter(IProgress<string> inner)
			{
				_inner = inner;
			}

			public void Report(IExtractStats value)
			{
				_inner.Report($"Copied {value.NumFiles} files ({value.ExtractSize / (1024.0 * 1024.0):n1}mb, {value.ExtractRate / (1024.0 * 1024.0):n1}mb/s)...");
			}
		}

		static async Task DoSyncAsync(Uri baseUri, RefName refName, DirectoryReference outputDir, IProgress<string> progress, CancellationToken cancellationToken)
		{
			DirectoryReference stateFolder = DirectoryReference.Combine(outputDir, ".ugs");
			DirectoryReference.CreateDirectory(stateFolder);

			using (ILoggerProvider loggerProvider = Logging.CreateLoggerProvider(FileReference.Combine(stateFolder, "sync.log")))
			{
				Uri serverUrl = new Uri(baseUri.GetLeftPart(UriPartial.Authority));

				ServiceCollection services = new ServiceCollection();
				services.AddLogging(builder =>
				{
					builder.AddProvider(loggerProvider);
					builder.SetMinimumLevel(LogLevel.Trace);
				});
				services.AddHorde(options =>
				{
					options.ServerUrl = serverUrl;
					options.AllowAuthPrompt = true;
				});

				await using ServiceProvider serviceProvider = services.BuildServiceProvider();

				IHordeClient hordeClient = serviceProvider.GetRequiredService<IHordeClient>();
				IStorageNamespace storageNamespace = hordeClient.GetStorageNamespace(baseUri.AbsolutePath);

				progress.Report("Connecting to server...");

				IBlobRef<DirectoryNode>? blobRef = await storageNamespace.ReadRefAsync<DirectoryNode>(refName, cancellationToken: cancellationToken);

				progress.Report("Starting...");
				ILogger logger = serviceProvider.GetRequiredService<ILogger<ArtifactDownload>>();

				ExtractOptions options = new ExtractOptions();
				options.Progress = new CopyProgressAdapter(progress);
				options.ProgressUpdateFrequency = TimeSpan.FromSeconds(0.2);

				await blobRef.ExtractAsync(outputDir.ToDirectoryInfo(), options, serviceProvider.GetRequiredService<ILogger<ArtifactDownload>>(), cancellationToken);

				logger.LogInformation("Download complete");
			}
		}

		static async Task DoSyncZenAsync(Uri baseUri, RefName _, DirectoryReference outputDir, IProgress<string> progress, CancellationToken cancellationToken)
		{
			DirectoryReference stateFolder = DirectoryReference.Combine(outputDir, ".ugs");
			DirectoryReference.CreateDirectory(stateFolder);

			using (ILoggerProvider loggerProvider = Logging.CreateLoggerProvider(FileReference.Combine(stateFolder, "sync.log")))
			{
				ILogger logger = loggerProvider.CreateLogger(nameof(ArtifactDownload));

				DirectoryReference dataFolder = DirectoryReference.Combine(DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.LocalApplicationData)!, "UnrealGameSync");
				// Read the user's settings
				UserSettings settings = UserSettings.Create(dataFolder, logger);

				DirectoryInfo? engineDir = null;
				DirectoryInfo? gameDir = null;
				if (settings.LastProject != null && settings.LastProject.LocalPath != null)
				{
					gameDir = new DirectoryInfo(Path.GetDirectoryName(settings.LastProject.LocalPath)!);

					string dir = settings.LastProject.LocalPath;
					// search for an "Engine" directory in the locations upwards from the uproject file
					// TODO: This does not work for external projects that use an installed engine build
					while (!String.IsNullOrEmpty(dir))
					{
						string? possibleDir = Path.GetDirectoryName(dir);
						if (possibleDir == null)
						{
							break;
						}
						string possiblyEngineDir = Path.Combine(possibleDir, "Engine");
						if (Directory.Exists(possiblyEngineDir))
						{
							engineDir = new DirectoryInfo(possiblyEngineDir);
							break;
						}

						// did not find an engine folder, continue the search upwards
						dir = possibleDir;
					}
				}
				else
				{
					logger.LogError("Unable to find a previous workspace, thus unable to locate your engine directory and can not download build");
					return;
				}

				if (engineDir == null)
				{
					logger.LogError("Unable to locate a Engine folder from project '{ProjectPath}'. Unable to download build", settings.LastProject.LocalPath);
					return;
				}
				string host = $"{baseUri.Scheme}://{baseUri.Host}";
				string path = baseUri.AbsolutePath;
				// remove api path if specified
				path = path.Replace("api/v2/builds/", "", StringComparison.OrdinalIgnoreCase);
				string[] components = path.Split('/', StringSplitOptions.RemoveEmptyEntries);
				if (components.Length != 3)
				{
					logger.LogError("Failed to base uri path {Uri}, did not match expected format of namespace/bucket/buildId", path);
					return;
				}

				string namespaceId = components[0];
				string bucketId = components[1];
				string buildId = components[2];

				using ITokenStore tokenStore = TokenStoreFactory.CreateTokenStore();
				IConfiguration config = ProviderConfigurationFactory.ReadConfiguration(engineDir, gameDir);

				OidcTokenManager tokenManager = OidcTokenManager.CreateTokenManager(config, tokenStore, null!);

				// TODO: temporary hard code our auth provider until we have moved this configuration away from the engine syn
				string providerName = "EpicGames-Okta";
				OidcTokenInfo tokenInfo = await tokenManager.GetAccessToken(providerName, cancellationToken);
				if (tokenInfo.AccessToken == null)
				{
					logger.LogError("Failed to get a access token");
					return;
				}

				string accessToken = tokenInfo.AccessToken;
				string accessTokenEnvVar = "UE-CloudDataCacheAccessToken";
				// pass the access token via environment variable to avoid showing it on the cli
				string cmdline = $"builds download --url {host} --namespace {namespaceId} --bucket {bucketId} --access-token-env {accessTokenEnvVar} --plain-progress \"{outputDir}\" {buildId}";

				progress.Report("Connecting to server...");

				FileInfo zenExe = new FileInfo(Path.Combine(engineDir.FullName, "Binaries/Win64/zen.exe"));

				// we need to propagate the environment while also adding the access token we want to override
				Dictionary<string, string> processEnv = new Dictionary<string, string>();
				foreach (DictionaryEntry entry in Environment.GetEnvironmentVariables())
				{
					if (entry is { Key: string k, Value: string v })
					{
						processEnv[k] = v;
					}
				}

				processEnv[accessTokenEnvVar] = accessToken;

				int exitCode = await Utility.ExecuteProcessAsync(zenExe.FullName, zenExe.DirectoryName, cmdline, s =>
				{
					logger.LogInformation("{Line}", s);

					progress.Report(s);
				}, processEnv, cancellationToken);
				if (exitCode != 0)
				{
					logger.LogError("Error running {App} {Args} shutdown with exitcode {ExitCode}", zenExe, cmdline, exitCode);
				}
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

		public static bool ProcessCommandLine(string[] args)
		{
			const string ArtifactArg = "-artifact=";

			string? artifactFile = args.FirstOrDefault(x => x.StartsWith(ArtifactArg, StringComparison.OrdinalIgnoreCase));
			if (artifactFile == null)
			{
				return false;
			}

			try
			{
				Download(artifactFile.Substring(ArtifactArg.Length));
			}
			catch (Exception ex)
			{
				MessageBox.Show(ex.ToString());
			}

			return true;
		}

		static void Download(string artifactFile)
		{
			byte[] data = File.ReadAllBytes(artifactFile);

			ArtifactDescriptor descriptor = ArtifactDescriptor.Deserialize(data);

			string defaultOutputDir = Directory.GetCurrentDirectory();

			DirectoryReference? outputDir;
			if (!DownloadSettingsWindow.Show(descriptor.BaseUrl.ToString(), defaultOutputDir, out outputDir))
			{
				return;
			}

			try
			{
				DownloadProgressWindow.Execute((p, ctx) =>
				{
					if (descriptor.Backend.Type == ArtifactBackend.BackendTypeEnum.Horde)
					{
						return DoSyncAsync(descriptor.BaseUrl, descriptor.RefName, outputDir, p, ctx);
					}
					else if (descriptor.Backend.Type == ArtifactBackend.BackendTypeEnum.Zen)
					{
						return DoSyncZenAsync(descriptor.BaseUrl, descriptor.RefName, outputDir, p, ctx);
					}
					else
					{
						throw new NotImplementedException($"Unknown backend type {descriptor.Backend.Type}");
					}
				}, CancellationToken.None);
			}
			catch (OperationCanceledException)
			{
				return;
			}
			catch (Exception ex)
			{
				MessageBox.Show($"An error occurred while downloading the specified item.\n\n{ex}");
				return;
			}

			ProcessStartInfo startInfo = new ProcessStartInfo();
			startInfo.FileName = "explorer.exe";
			startInfo.ArgumentList.Add(outputDir.ToString());
			startInfo.UseShellExecute = true;
			using Process? _ = Process.Start(startInfo);
		}
	}
}
