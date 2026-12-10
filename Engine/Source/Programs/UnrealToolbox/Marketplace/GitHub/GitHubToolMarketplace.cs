// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;
#nullable enable

namespace UnrealToolbox
{
	/// <summary>
	/// <see cref="IToolMarketplace"/> implementation that discovers tools from a GitHub index repository.
	/// The index repo contains per-tool JSON files under a tools/ directory. Each tool points to another
	/// GitHub repo whose latest release provides the installable artifact.
	/// Authentication is resolved via git credential manager or a manually entered PAT.
	/// </summary>
	class GitHubToolMarketplace : IToolMarketplace, IToolMarketplaceRefreshState
	{
		public const string NotAuthenticatedError = "Not authenticated. Configure authentication in Settings.";

		readonly GitHubTokenResolver _tokenResolver;
		readonly JsonConfig<GitHubMarketplaceSettings> _config;
		readonly ILogger _logger;
		readonly Func<string?, string, GitHubApiClient> _clientFactory;
		bool _lastRefreshRequiresAuthentication;

		internal const int MaxMarketplaceIconBytes = 512 * 1024;

		static readonly JsonSerializerOptions s_toolEntryJsonOptions = CreateToolEntryJsonOptions();
		static readonly byte[] s_pngSignature = new byte[] { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A };
		static readonly byte[] s_jpegSignature = new byte[] { 0xFF, 0xD8, 0xFF };
		static readonly byte[] s_gif87aSignature = "GIF87a"u8.ToArray();
		static readonly byte[] s_gif89aSignature = "GIF89a"u8.ToArray();
		static readonly byte[] s_icoSignature = new byte[] { 0x00, 0x00, 0x01, 0x00 };
		static readonly byte[] s_bmpSignature = new byte[] { 0x42, 0x4D };

		/// <inheritdoc/>
		public event Action? OnStateChanged;

		/// <inheritdoc/>
		public bool IsConfigured => Settings.Marketplaces.Count > 0;

		/// <inheritdoc/>
		public bool LastRefreshWasAuthoritative { get; private set; }

		/// <inheritdoc/>
		public ToolCatalogRefreshResult LastRefreshResult => _lastRefreshRequiresAuthentication
			? ToolCatalogRefreshResult.AuthenticationRequired
			: LastRefreshWasAuthoritative ? ToolCatalogRefreshResult.Success : ToolCatalogRefreshResult.Failed;

		/// <summary>
		/// Current marketplace settings.
		/// </summary>
		public GitHubMarketplaceSettings Settings => _config.Current;

		public GitHubToolMarketplace(GitHubTokenResolver tokenResolver, ILogger<GitHubToolMarketplace> logger)
			: this(tokenResolver, FileReference.Combine(Program.DataDir, "GitHubMarketplace.json"), logger)
		{
		}

		internal GitHubToolMarketplace(GitHubTokenResolver tokenResolver, FileReference configFile, ILogger<GitHubToolMarketplace> logger, Func<string?, string, GitHubApiClient>? clientFactory = null)
		{
			_tokenResolver = tokenResolver;
			_logger = logger;
			_clientFactory = clientFactory ?? ((serverUrl, token) => new GitHubApiClient(serverUrl, token));
			_config = new JsonConfig<GitHubMarketplaceSettings>(configFile);
			_config.LoadSettings();

			MigrateLegacySettings(configFile);
		}

		/// <summary>
		/// Updates the marketplace settings, writes to disk, and fires <see cref="OnStateChanged"/>.
		/// </summary>
		public void UpdateSettings(GitHubMarketplaceSettings settings)
		{
			if (_config.UpdateSettings(settings))
			{
				OnStateChanged?.Invoke();
			}
		}

		public void InvalidateAuth(string? serverUrl)
		{
			_tokenResolver.Invalidate(serverUrl);
		}

		/// <summary>
		/// Migrates legacy single-entry JSON format (with root-level indexRepo/token) to the new list format.
		/// </summary>
		void MigrateLegacySettings(FileReference configFile)
		{
			if (!FileReference.Exists(configFile))
			{
				return;
			}

			try
			{
				byte[] data = FileReference.ReadAllBytes(configFile);
				using JsonDocument doc = JsonDocument.Parse(data, new JsonDocumentOptions { AllowTrailingCommas = true, CommentHandling = JsonCommentHandling.Skip });

				JsonElement root = doc.RootElement;
				if (root.TryGetProperty("marketplaces", out _))
				{
					// Already in new format
					return;
				}

				string? indexRepo = null;

				if (root.TryGetProperty("indexRepo", out JsonElement indexRepoEl))
				{
					indexRepo = indexRepoEl.GetString();
				}

				if (!String.IsNullOrEmpty(indexRepo))
				{
					GitHubMarketplaceSettings newSettings = new GitHubMarketplaceSettings();
					GitHubMarketplaceEntry entry = new GitHubMarketplaceEntry();
					entry.Name = indexRepo;
					entry.IndexRepo = indexRepo;
					newSettings.Marketplaces.Add(entry);

					_config.UpdateSettings(newSettings);
					_logger.LogInformation("Migrated legacy GitHub marketplace settings to new format.");
				}
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to migrate legacy GitHub marketplace settings: {Message}", ex.Message);
			}
		}

		static JsonSerializerOptions CreateToolEntryJsonOptions()
		{
			JsonSerializerOptions options = new JsonSerializerOptions();
			options.PropertyNamingPolicy = JsonNamingPolicy.CamelCase;
			options.PropertyNameCaseInsensitive = true;
			options.AllowTrailingCommas = true;
			return options;
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
		{
			LastRefreshWasAuthoritative = false;
			_lastRefreshRequiresAuthentication = false;

			if (_config.LoadSettings())
			{
				OnStateChanged?.Invoke();
			}

			GitHubMarketplaceSettings settings = _config.Current;
			if (settings.Marketplaces.Count == 0)
			{
				return Array.Empty<MarketplaceTool>();
			}

			List<MarketplaceTool> result = new List<MarketplaceTool>();
			bool refreshWasAuthoritative = true;
			foreach (GitHubMarketplaceEntry entry in settings.Marketplaces)
			{
				try
				{
					(IReadOnlyList<MarketplaceTool> Tools, bool IsAuthoritative) entryResult = await GetToolsForEntryAsync(entry, cancellationToken);
					result.AddRange(entryResult.Tools);
					refreshWasAuthoritative &= entryResult.IsAuthoritative;
				}
				catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
				{
					throw;
				}
				catch (Exception ex)
				{
					refreshWasAuthoritative = false;
					_lastRefreshRequiresAuthentication |= ex is GitHubUnauthorizedException;
					_logger.LogWarning(ex, "Error fetching tools from marketplace '{Name}' ({IndexRepo}): {Message}", entry.Name, entry.IndexRepo, ex.Message);
				}
			}

			LastRefreshWasAuthoritative = refreshWasAuthoritative;
			return result;
		}

		async Task<(IReadOnlyList<MarketplaceTool> Tools, bool IsAuthoritative)> GetToolsForEntryAsync(GitHubMarketplaceEntry entry, CancellationToken cancellationToken)
		{
			if (String.IsNullOrEmpty(entry.IndexRepo))
			{
				return (Array.Empty<MarketplaceTool>(), true);
			}

			string? token = await _tokenResolver.ResolveTokenAsync(entry.ServerUrl, allowInteractive: false, cancellationToken);
			if (String.IsNullOrEmpty(token))
			{
				_logger.LogWarning("No authentication token available for marketplace '{Name}'. Configure authentication in Settings.", entry.Name);
				_lastRefreshRequiresAuthentication = true;
				return (Array.Empty<MarketplaceTool>(), false);
			}

			string[] repoParts = entry.IndexRepo.Split('/');
			if (repoParts.Length != 2)
			{
				_logger.LogWarning("Invalid indexRepo format '{IndexRepo}'. Expected 'owner/repo'.", entry.IndexRepo);
				return (Array.Empty<MarketplaceTool>(), true);
			}

			string indexOwner = repoParts[0];
			string indexRepo = repoParts[1];

			using GitHubApiClient client = _clientFactory(entry.ServerUrl, token);

			// Read the tools/ directory from the index repo
			List<GitHubContentItem> contents;
			try
			{
				contents = await client.GetDirectoryContentsAsync(indexOwner, indexRepo, "tools", cancellationToken);
			}
			catch (GitHubNotFoundException)
			{
				_logger.LogWarning("Index repo '{IndexRepo}' has no tools/ directory.", entry.IndexRepo);
				return (Array.Empty<MarketplaceTool>(), true);
			}
			catch (GitHubUnauthorizedException)
			{
				_logger.LogWarning("Authentication invalidated for marketplace '{Name}'. Will re-resolve on next poll.", entry.Name);
				_tokenResolver.Invalidate(entry.ServerUrl);
				_lastRefreshRequiresAuthentication = true;
				return (Array.Empty<MarketplaceTool>(), false);
			}

			List<MarketplaceTool> result = new List<MarketplaceTool>();
			bool entryWasAuthoritative = true;
			foreach (GitHubContentItem content in contents)
			{
				if (content.Type != "file" || !content.Name.EndsWith(".json", StringComparison.OrdinalIgnoreCase))
				{
					continue;
				}

				try
				{
					MarketplaceTool? tool = await ProcessToolEntryAsync(client, indexOwner, indexRepo, content, entry, token, cancellationToken);
					if (tool != null)
					{
						result.Add(tool);
					}
				}
				catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
				{
					throw;
				}
				catch (Exception ex)
				{
					entryWasAuthoritative = false;
					_lastRefreshRequiresAuthentication |= ex is GitHubUnauthorizedException;
					_logger.LogWarning(ex, "Error processing tool entry '{FileName}': {Message}", content.Name, ex.Message);
				}
			}

			return (result, entryWasAuthoritative);
		}

		async Task<MarketplaceTool?> ProcessToolEntryAsync(GitHubApiClient client, string indexOwner, string indexRepo, GitHubContentItem content, GitHubMarketplaceEntry entry, string token, CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();

			// Derive tool ID from filename (minus .json extension)
			string toolIdStr = Path.GetFileNameWithoutExtension(content.Name);
			ToolId toolId;
			try
			{
				toolId = new ToolId(toolIdStr);
			}
			catch
			{
				_logger.LogWarning("Skipping tool entry '{FileName}': invalid tool ID.", content.Name);
				return null;
			}

			// Fetch the file content
			string jsonContent;
			if (!String.IsNullOrEmpty(content.Content))
			{
				jsonContent = content.Content;
			}
			else
			{
				byte[] rawContent = await client.GetRawContentAsync(indexOwner, indexRepo, content.Path, cancellationToken);
				jsonContent = Encoding.UTF8.GetString(rawContent);
			}

			GitHubToolEntry? toolEntry = JsonSerializer.Deserialize<GitHubToolEntry>(jsonContent, s_toolEntryJsonOptions);
			if (toolEntry == null || String.IsNullOrEmpty(toolEntry.Name) || String.IsNullOrEmpty(toolEntry.Repo))
			{
				_logger.LogWarning("Skipping tool entry '{FileName}': missing required fields.", content.Name);
				return null;
			}

			// Platform filtering
			if (toolEntry.Platforms != null && !toolEntry.Platforms.Any(x => PlatformRidHelper.HostPlatformRids.Contains(x)))
			{
				return null;
			}

			// Split the tool repo
			string[] toolRepoParts = toolEntry.Repo.Split('/');
			if (toolRepoParts.Length != 2)
			{
				_logger.LogWarning("Skipping tool entry '{FileName}': invalid repo format '{Repo}'.", content.Name, toolEntry.Repo);
				return null;
			}

			string toolOwner = toolRepoParts[0];
			string toolRepo = toolRepoParts[1];

			string sourceDetail = !String.IsNullOrEmpty(entry.Name) ? $"{entry.Name} ({entry.IndexRepo})" : entry.IndexRepo ?? "GitHub";
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.GitHub, sourceDetail);
			byte[]? iconData = await GetIconDataAsync(client, indexOwner, indexRepo, toolEntry.Icon, cancellationToken);

			// Get the latest release
			GitHubRelease release;
			try
			{
				release = await client.GetLatestReleaseAsync(toolOwner, toolRepo, cancellationToken);
			}
			catch (GitHubNotFoundException)
			{
				_logger.LogInformation("No releases found for tool '{ToolId}' in repo '{Repo}'.", toolIdStr, toolEntry.Repo);
				return new MarketplaceTool(toolId, toolEntry.Name, toolEntry.Description, toolEntry.MsiProductId, null, source, IconData: iconData);
			}

			// Match the asset
			GitHubReleaseAsset? matchedAsset = MatchReleaseAsset(release, toolEntry);
			if (matchedAsset == null)
			{
				_logger.LogInformation("No matching asset found in release '{Tag}' for tool '{ToolId}'.", release.TagName, toolIdStr);
				return new MarketplaceTool(toolId, toolEntry.Name, toolEntry.Description, toolEntry.MsiProductId, null, source, IconData: iconData);
			}

			ToolDeploymentId deploymentId = SynthesizeDeploymentId(toolEntry.Repo, release.TagName);

			// Capture values for the closure
			GitHubReleaseAsset capturedAsset = matchedAsset;
			string? capturedServerUrl = entry.ServerUrl;
			string capturedToken = token;

			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(deploymentId, release.TagName)
			{
				ExtractAsync = (DirectoryInfo targetDir, CancellationToken ct) =>
					DownloadAndExtractAssetAsync(capturedServerUrl, capturedToken, toolOwner, toolRepo, capturedAsset, targetDir, ct),
				ExtractWithMsiHashesAsync = (DirectoryInfo targetDir, CancellationToken ct) =>
					DownloadAndExtractAssetAsync(capturedServerUrl, capturedToken, toolOwner, toolRepo, capturedAsset, targetDir, ct),
			};

			return new MarketplaceTool(toolId, toolEntry.Name, toolEntry.Description, toolEntry.MsiProductId, deployment, source, IconData: iconData);
		}

		internal async Task<byte[]?> GetIconDataAsync(GitHubApiClient client, string indexOwner, string indexRepo, string? iconPath, CancellationToken cancellationToken)
		{
			if (String.IsNullOrWhiteSpace(iconPath))
			{
				return null;
			}

			string trimmedIconPath = iconPath.Trim();
			if (!IsValidIndexPath(trimmedIconPath))
			{
				_logger.LogWarning("Skipping GitHub marketplace icon with invalid path '{IconPath}'.", trimmedIconPath);
				return null;
			}

			try
			{
				byte[]? iconData = await client.GetRawIconContentAsync(indexOwner, indexRepo, trimmedIconPath, MaxMarketplaceIconBytes, cancellationToken);
				if (iconData == null || ValidateMarketplaceIcon(iconData) == null)
				{
					_logger.LogWarning("Skipping GitHub marketplace icon '{IconPath}' because it is not a supported image under {MaxIconBytes} bytes.", trimmedIconPath, MaxMarketplaceIconBytes);
					return null;
				}
				return iconData;
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				throw;
			}
			catch (Exception ex) when (ex is not OutOfMemoryException)
			{
				_lastRefreshRequiresAuthentication |= ex is GitHubUnauthorizedException;
				_logger.LogWarning(ex, "Unable to read GitHub marketplace icon '{IconPath}'.", trimmedIconPath);
				return null;
			}
		}

		internal static byte[]? ValidateMarketplaceIcon(byte[] iconData)
		{
			if (iconData.Length > MaxMarketplaceIconBytes || !HasSupportedImageSignature(iconData))
			{
				return null;
			}
			return iconData;
		}

		static bool HasSupportedImageSignature(byte[] iconData)
		{
			ReadOnlySpan<byte> data = iconData;
			return data.StartsWith(s_pngSignature)
				|| data.StartsWith(s_jpegSignature)
				|| data.StartsWith(s_gif87aSignature)
				|| data.StartsWith(s_gif89aSignature)
				|| data.StartsWith(s_icoSignature)
				|| data.StartsWith(s_bmpSignature);
		}

		internal static bool IsValidIndexPath(string path)
		{
			if (path.StartsWith("/", StringComparison.Ordinal) || path.IndexOfAny(new[] { '\\', '?', '#', '%', '\r', '\n' }) >= 0)
			{
				return false;
			}

			foreach (string segment in path.Split('/'))
			{
				if (String.IsNullOrWhiteSpace(segment) || segment == "." || segment == "..")
				{
					return false;
				}
			}
			return true;
		}

		static GitHubReleaseAsset? MatchReleaseAsset(GitHubRelease release, GitHubToolEntry entry)
		{
			if (entry.Assets != null)
			{
				// Look up the host platform RID in the assets map
				foreach (string rid in PlatformRidHelper.HostPlatformRids)
				{
					if (entry.Assets.TryGetValue(rid, out string? assetFileName))
					{
						return release.Assets.FirstOrDefault(a => String.Equals(a.Name, assetFileName, StringComparison.OrdinalIgnoreCase));
					}
				}
			}
			else if (!String.IsNullOrEmpty(entry.AssetPattern))
			{
				return release.Assets.FirstOrDefault(a => String.Equals(a.Name, entry.AssetPattern, StringComparison.OrdinalIgnoreCase));
			}

			return null;
		}

		static ToolDeploymentId SynthesizeDeploymentId(string repo, string tagName)
		{
			byte[] input = Encoding.UTF8.GetBytes($"{repo}\n{tagName}");
#pragma warning disable CA5351 // MD5 is used here for ID synthesis, not for security
			byte[] hash = MD5.HashData(input);
#pragma warning restore CA5351
			return new ToolDeploymentId(new BinaryId(hash.AsSpan(0, BinaryId.NumBytes)));
		}

		/// <summary>
		/// Gets the SHA-256 that GitHub published for a release asset as "sha256:&lt;hex&gt;", or null when it published none.
		/// A digest in another algorithm counts as none. A malformed SHA-256 digest is refused.
		/// </summary>
		internal static byte[]? ParseSha256Digest(string? digest)
		{
			const string Prefix = "sha256:";
			if (String.IsNullOrEmpty(digest) || !digest.StartsWith(Prefix, StringComparison.OrdinalIgnoreCase))
			{
				return null;
			}
			string hex = digest.Substring(Prefix.Length);
			if (hex.Length != SHA256.HashSizeInBytes * 2 || !hex.All(Uri.IsHexDigit))
			{
				throw new DownloadVerificationException("GitHub published a malformed SHA-256 digest for this release download, so Toolbox did not install it. Ask the tool maintainer to check the release.");
			}
			return Convert.FromHexString(hex);
		}

		async Task<IReadOnlyDictionary<string, string>> DownloadAndExtractAssetAsync(string? serverUrl, string token, string owner, string repo, GitHubReleaseAsset asset, DirectoryInfo targetDir, CancellationToken cancellationToken)
		{
			byte[]? expectedSha256 = ParseSha256Digest(asset.Digest);
			string tempFile = Path.Combine(Path.GetTempPath(), $"toolbox-gh-{Guid.NewGuid():N}.zip");
			try
			{
				using (GitHubApiClient client = _clientFactory(serverUrl, token))
				{
					await client.DownloadReleaseAssetAsync(owner, repo, asset.Id, tempFile, cancellationToken);
				}

				// Hold the download with read-only sharing while it is checked and extracted, so the checked bytes are the extracted bytes.
				await using (FileStream download = new FileStream(tempFile, FileMode.Open, FileAccess.Read, FileShare.Read, 81920, useAsync: true))
				{
					if (expectedSha256 != null)
					{
						byte[] actualSha256 = await SHA256.HashDataAsync(download, cancellationToken);
						if (!actualSha256.AsSpan().SequenceEqual(expectedSha256))
						{
							_logger.LogWarning("GitHub release asset {AssetName} in {Owner}/{Repo} has SHA-256 {ActualSha256}, but GitHub published {ExpectedSha256}", asset.Name, owner, repo, Convert.ToHexString(actualSha256), Convert.ToHexString(expectedSha256));
							throw new DownloadVerificationException("The download does not match the SHA-256 digest GitHub published for this release, so Toolbox did not install it. Retry, and if it fails again, ask the tool maintainer to check the release.");
						}
						download.Position = 0;
					}

					await ZipFile.ExtractToDirectoryAsync(download, targetDir.FullName, overwriteFiles: true, cancellationToken);

					// Hash the MSI packages from the held download, not the extracted copies, which another process could replace before they are read.
					download.Position = 0;
					IReadOnlyDictionary<string, string> msiSha256 = await MsiPackageHashes.ComputeFromArchiveAsync(download, targetDir, cancellationToken);
					if (expectedSha256 == null && msiSha256.Count > 0)
					{
						_logger.LogInformation("MSI hash recorded from the download (no GitHub digest) for release asset {AssetName} in {Owner}/{Repo}", asset.Name, owner, repo);
					}
					return msiSha256;
				}
			}
			finally
			{
				if (File.Exists(tempFile))
				{
					try
					{
						File.Delete(tempFile);
					}
					catch
					{
						// Best-effort cleanup
					}
				}
			}
		}

		/// <summary>
		/// Checks whether the current authentication can access the given index repo on the given server.
		/// Automatic callers can disable the interactive Git Credential Manager prompt.
		/// Returns null on success, or an error message on failure.
		/// </summary>
		public virtual async Task<string?> CheckAccessAsync(string? serverUrl, string indexRepo, bool allowInteractive = true)
		{
			string? token = await _tokenResolver.ResolveTokenAsync(serverUrl, allowInteractive, CancellationToken.None);
			if (String.IsNullOrEmpty(token))
			{
				return NotAuthenticatedError;
			}

			string[] repoParts = indexRepo.Split('/');
			if (repoParts.Length != 2)
			{
				return "Invalid repository format. Expected 'owner/repo'.";
			}

			try
			{
				using GitHubApiClient client = new GitHubApiClient(serverUrl, token);
				await client.GetDirectoryContentsAsync(repoParts[0], repoParts[1], "tools", CancellationToken.None);
				return null;
			}
			catch (GitHubNotFoundException)
			{
				return "Repository not found or no 'tools/' directory. Check the repo path and your permissions.";
			}
			catch (GitHubUnauthorizedException)
			{
				_tokenResolver.Invalidate(serverUrl);
				return "Authentication failed. Re-enter your token in Settings or re-authenticate via the OAuth prompt.";
			}
			catch (Exception ex)
			{
				return $"Access check failed: {ex.Message}";
			}
		}
	}
}
