// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Security.Authentication;
using EpicGames.Core;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Nodes;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

#nullable enable

namespace UnrealToolbox
{
	/// <summary>
	/// <see cref="IToolMarketplace"/> implementation that discovers tools from a Horde server.
	/// </summary>
	class HordeToolMarketplace : IToolMarketplace, IToolMarketplaceRefreshState
	{
		readonly IHordeClientProvider _hordeClientProvider;
		readonly ILogger _logger;

		Uri? _serverUri;
		bool _interactiveLoginAttempted;

		/// <inheritdoc/>
		public bool LastRefreshWasAuthoritative { get; private set; }

		/// <inheritdoc/>
		public event Action? OnStateChanged;

		/// <inheritdoc/>
		public bool IsConfigured => true;

		public HordeToolMarketplace(IHordeClientProvider hordeClientProvider, ILogger<HordeToolMarketplace> logger)
		{
			_hordeClientProvider = hordeClientProvider;
			_logger = logger;

			_hordeClientProvider.OnStateChanged += OnHordeStateChanged;
		}

		void OnHordeStateChanged()
		{
			_interactiveLoginAttempted = false;
			OnStateChanged?.Invoke();
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
		{
			LastRefreshWasAuthoritative = false;

			using IHordeClientRef? hordeClientRef = _hordeClientProvider.GetClientRef();
			if (hordeClientRef == null)
			{
				return Array.Empty<MarketplaceTool>();
			}

			if (_serverUri != hordeClientRef.Client.ServerUrl)
			{
				bool serverChanged = _serverUri != null;
				_serverUri = hordeClientRef.Client.ServerUrl;
				_interactiveLoginAttempted = false;
				if (serverChanged)
				{
					return Array.Empty<MarketplaceTool>();
				}
			}

			if (!hordeClientRef.Client.HasValidAccessToken())
			{
				await hordeClientRef.Client.GetAccessTokenAsync(false, cancellationToken);
			}

			if (!hordeClientRef.Client.HasValidAccessToken() && !_interactiveLoginAttempted)
			{
				_interactiveLoginAttempted = true;
				await hordeClientRef.Client.GetAccessTokenAsync(true, cancellationToken);
			}

			if (!hordeClientRef.Client.HasValidAccessToken())
			{
				throw new InvalidCredentialException("No access token available. Auth via Toolbox UI is required.");
			}

			IEnumerable<ITool> tools = await hordeClientRef.Client.Tools.GetAllAsync(cancellationToken);
			LastRefreshWasAuthoritative = true;

			List<MarketplaceTool> result = new List<MarketplaceTool>();
			foreach (ITool tool in tools)
			{
				if (ShouldIncludeTool(tool))
				{
					if (!tool.Metadata.TryGetValue("msi-product-id", out string? msiProductId))
					{
						msiProductId = null;
					}

					MarketplaceToolDeployment? latestDeployment = null;
					IToolDeployment? deployment = tool.Deployments.LastOrDefault(x => x.State == ToolDeploymentState.Complete);
					if (deployment != null)
					{
						latestDeployment = CreateDeployment(deployment, _logger);
					}

					ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, hordeClientRef.Client.ServerUrl?.Host ?? "Horde");
					result.Add(new MarketplaceTool(tool.Id, tool.Name, tool.Description, msiProductId, latestDeployment, source));
				}
			}

			return result;
		}

		const string VerificationFailureMessage = "The download did not match the content Horde published for this version, so Toolbox did not install it. Retry, and if it fails again, ask the tool maintainer to check the deployment.";

		static MarketplaceToolDeployment CreateDeployment(IToolDeployment deployment, ILogger logger)
		{
			// Check each extracted file against the hash in the content-addressed tree as it is written.
			async Task<DirectoryNode> ExtractVerifiedAsync(DirectoryInfo directory, CancellationToken cancellationToken)
			{
				DirectoryNode content;
				try
				{
					content = await deployment.Content.ReadBlobAsync(cancellationToken);
					await content.ExtractAsync(directory, new ExtractOptions { VerifyOutput = true }, logger, cancellationToken);
				}
				// The output writer wraps a file that does not match its tree hash. The reader throws a blob or chunk that does not match its address unwrapped.
				catch (Exception ex) when (ex is InvalidDataException || (ex is StorageException && ex.InnerException is InvalidDataException))
				{
					throw new DownloadVerificationException(VerificationFailureMessage, ex);
				}
				// An extraction worker can cancel its pipeline before its original failure is surfaced.
				catch (OperationCanceledException ex) when (!cancellationToken.IsCancellationRequested)
				{
					throw new IOException("The Horde download could not be extracted. Retry, and if it fails again, check the Toolbox log.", ex);
				}
				return content;
			}

			return new MarketplaceToolDeployment(deployment.Id, deployment.Version)
			{
				ExtractAsync = async (directory, cancellationToken) => await ExtractVerifiedAsync(directory, cancellationToken),
				ExtractWithMsiHashesAsync = async (directory, cancellationToken) =>
				{
					DirectoryNode content = await ExtractVerifiedAsync(directory, cancellationToken);
					try
					{
						return await ComputeMsiHashesAsync(content, directory, cancellationToken);
					}
					catch (InvalidDataException ex)
					{
						throw new DownloadVerificationException(VerificationFailureMessage, ex);
					}
				},
			};
		}

		/// <summary>
		/// Hashes the MSI packages extracted from a tree, checking each against its tree entry in the same read, so the hashes come from verified bytes
		/// even though the extracted files stay writable after extraction checks them.
		/// </summary>
		internal static async Task<IReadOnlyDictionary<string, string>> ComputeMsiHashesAsync(DirectoryNode content, DirectoryInfo directory, CancellationToken cancellationToken)
		{
			string root = Path.GetFullPath(directory.FullName);
			Dictionary<string, IoHash> contentHashes = new Dictionary<string, IoHash>(MsiPackageHashes.KeyComparer);
			await AddMsiContentHashesAsync(content, root, root, contentHashes, cancellationToken);
			return await MsiPackageHashes.ComputeVerifiedAsync(directory, contentHashes, cancellationToken);
		}

		static async Task AddMsiContentHashesAsync(DirectoryNode node, string root, string nodeDirectory, Dictionary<string, IoHash> contentHashes, CancellationToken cancellationToken)
		{
			foreach (FileEntry file in node.Files.Where(file => MsiPackageHashes.IsMsiPackage(file.Name)))
			{
				contentHashes[MsiPackageHashes.GetKey(root, Path.Combine(nodeDirectory, file.Name))] = file.Hash;
			}
			foreach (DirectoryEntry child in node.Directories)
			{
				using BlobData data = await child.Handle.ReadBlobDataAsync(cancellationToken);
				if (IoHash.Compute(data.Data.Span) != child.Handle.Hash)
				{
					throw new InvalidDataException("The Horde package directory does not match its parent reference.");
				}
				DirectoryNode childNode = BlobSerializer.Deserialize<DirectoryNode>(data, child.Handle.SerializerOptions);
				await AddMsiContentHashesAsync(childNode, root, Path.Combine(nodeDirectory, child.Name), contentHashes, cancellationToken);
			}
		}

		static bool ShouldIncludeTool(ITool tool)
		{
			if (!tool.ShowInToolbox)
			{
				return false;
			}
			if (tool.Platforms != null && !tool.Platforms.Any(x => PlatformRidHelper.HostPlatformRids.Contains(x)))
			{
				return false;
			}
			return true;
		}
	}
}
