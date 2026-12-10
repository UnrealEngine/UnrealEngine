// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class GitHubMarketplaceTests
	{
		static readonly byte[] s_pngIcon = new byte[] { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A };
		static readonly byte[] s_icoIcon = new byte[] { 0x00, 0x00, 0x01, 0x00 };

		[Fact]
		public async Task SilentTokenResolutionCachesSuccessfulToken()
		{
			int resolutionCount = 0;
			GitHubTokenResolver resolver = new GitHubTokenResolver(
				CreateTokenStore(),
				NullLogger<GitHubTokenResolver>.Instance,
				(hostname, allowInteractive, cancellationToken) =>
				{
					resolutionCount++;
					Assert.Equal("github.example", hostname);
					Assert.False(allowInteractive);
					return Task.FromResult<string?>("resolved-token");
				});

			string? first = await resolver.ResolveTokenAsync("github.example", allowInteractive: false, CancellationToken.None);
			string? second = await resolver.ResolveTokenAsync("github.example", allowInteractive: false, CancellationToken.None);

			Assert.Equal("resolved-token", first);
			Assert.Equal(first, second);
			Assert.Equal(1, resolutionCount);
		}

		[Fact]
		public async Task SilentTokenResolutionDoesNotCacheMiss()
		{
			int resolutionCount = 0;
			GitHubTokenResolver resolver = new GitHubTokenResolver(
				CreateTokenStore(),
				NullLogger<GitHubTokenResolver>.Instance,
				(hostname, allowInteractive, cancellationToken) =>
				{
					resolutionCount++;
					return Task.FromResult<string?>(null);
				});

			await resolver.ResolveTokenAsync("github.example", allowInteractive: false, CancellationToken.None);
			await resolver.ResolveTokenAsync("github.example", allowInteractive: false, CancellationToken.None);

			Assert.Equal(2, resolutionCount);
		}

		[Fact]
		public async Task ConcurrentSilentTokenResolutionSharesOneProbe()
		{
			TaskCompletionSource<object?> probeStarted = new TaskCompletionSource<object?>(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<string?> probeCompletion = new TaskCompletionSource<string?>(TaskCreationOptions.RunContinuationsAsynchronously);
			int resolutionCount = 0;
			GitHubTokenResolver resolver = new GitHubTokenResolver(
				CreateTokenStore(),
				NullLogger<GitHubTokenResolver>.Instance,
				(hostname, allowInteractive, cancellationToken) =>
				{
					Assert.Equal("github.example", hostname);
					Assert.False(allowInteractive);
					resolutionCount++;
					probeStarted.TrySetResult(null);
					return probeCompletion.Task;
				});

			Task<string?> first = resolver.ResolveTokenAsync("https://github.example", allowInteractive: false, CancellationToken.None);
			await probeStarted.Task;
			Task<string?> second = resolver.ResolveTokenAsync("github.example", allowInteractive: false, CancellationToken.None);

			try
			{
				Assert.Equal(1, resolutionCount);
			}
			finally
			{
				probeCompletion.TrySetResult("resolved-token");
			}

			string?[] tokens = await Task.WhenAll(first, second);
			Assert.Equal(new string?[] { "resolved-token", "resolved-token" }, tokens);
		}

		[Fact]
		public async Task SilentTokenResolutionDoesNotJoinInteractiveResolution()
		{
			TaskCompletionSource<object?> interactiveStarted = new TaskCompletionSource<object?>(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<string?> interactiveCompletion = new TaskCompletionSource<string?>(TaskCreationOptions.RunContinuationsAsynchronously);
			int interactiveResolutionCount = 0;
			int silentResolutionCount = 0;
			GitHubTokenResolver resolver = new GitHubTokenResolver(
				CreateTokenStore(),
				NullLogger<GitHubTokenResolver>.Instance,
				(hostname, allowInteractive, cancellationToken) =>
				{
					Assert.Equal("github.example", hostname);
					if (allowInteractive)
					{
						interactiveResolutionCount++;
						interactiveStarted.TrySetResult(null);
						return interactiveCompletion.Task;
					}

					silentResolutionCount++;
					return Task.FromResult<string?>("silent-token");
				});

			Task<string?> interactive = resolver.ResolveTokenAsync("https://github.example", allowInteractive: true, CancellationToken.None);
			await interactiveStarted.Task;
			Task<string?> silent = resolver.ResolveTokenAsync("github.example", allowInteractive: false, CancellationToken.None);

			try
			{
				Assert.True(silent.IsCompletedSuccessfully);
				Assert.Equal("silent-token", await silent);
				Assert.Equal(1, interactiveResolutionCount);
				Assert.Equal(1, silentResolutionCount);
			}
			finally
			{
				interactiveCompletion.TrySetResult("interactive-token");
			}

			Assert.Equal("interactive-token", await interactive);
		}

		[Fact]
		public void MarketplaceIconValidationKeepsSupportedPayloads()
		{
			Assert.Same(s_pngIcon, GitHubToolMarketplace.ValidateMarketplaceIcon(s_pngIcon));
			Assert.Same(s_icoIcon, GitHubToolMarketplace.ValidateMarketplaceIcon(s_icoIcon));
		}

		[Fact]
		public void MarketplaceIconValidationFallsBackForUnsupportedPayload()
		{
			byte[] unsupportedIcon = new byte[] { 0x01, 0x02, 0x03, 0x04 };

			Assert.Null(GitHubToolMarketplace.ValidateMarketplaceIcon(unsupportedIcon));
		}

		[Fact]
		public void MarketplaceIconValidationFallsBackForOversizedPayload()
		{
			byte[] oversizedIcon = new byte[GitHubToolMarketplace.MaxMarketplaceIconBytes + 1];
			oversizedIcon[0] = s_pngIcon[0];

			Assert.Null(GitHubToolMarketplace.ValidateMarketplaceIcon(oversizedIcon));
		}

		[Theory]
		[InlineData("tools/resources/LogViewIcon.ico", true)]
		[InlineData("tools/%2e%2e/private/icon.png", false)]
		[InlineData("tools/resources/100%25-icon.png", false)]
		public void MarketplaceIconPathRejectsPercentEncodedComponents(string iconPath, bool expectedValid)
		{
			Assert.Equal(expectedValid, GitHubToolMarketplace.IsValidIndexPath(iconPath));
		}

		[Fact]
		public async Task MarketplaceIconReadFailureFallsBackToNoIcon()
		{
			GitHubTokenResolver resolver = new GitHubTokenResolver(CreateTokenStore(), NullLogger<GitHubTokenResolver>.Instance);
			FileReference configFile = FileReference.Combine(new DirectoryReference(Path.GetTempPath()), $"GitHubMarketplaceTests-{Guid.NewGuid():N}.json");
			GitHubToolMarketplace marketplace = new GitHubToolMarketplace(resolver, configFile, NullLogger<GitHubToolMarketplace>.Instance);
			GitHubApiClient client = new GitHubApiClient(null, "token");
			client.Dispose();

			byte[]? iconData = await marketplace.GetIconDataAsync(client, "index-owner", "index-repo", "tools/resources/icon.png", CancellationToken.None);

			Assert.Null(iconData);
		}

		[Fact]
		public async Task MarketplaceIconReadRejectsDeclaredOversizeBeforeReadingBody()
		{
			long iconLength = GitHubToolMarketplace.MaxMarketplaceIconBytes + 1L;
			CountingGeneratedStream stream = new CountingGeneratedStream(iconLength);
			using GitHubApiClient client = CreateGitHubApiClient(stream, iconLength);
			GitHubToolMarketplace marketplace = CreateMarketplace();

			byte[]? iconData = await marketplace.GetIconDataAsync(client, "index-owner", "index-repo", "tools/resources/icon.png", CancellationToken.None);

			Assert.Null(iconData);
			Assert.Equal(0L, stream.BytesRead);
		}

		[Fact]
		public async Task MarketplaceIconReadRejectsOversizedChunkedResponseBeforeFullBuffering()
		{
			long generatedLength = GitHubToolMarketplace.MaxMarketplaceIconBytes * 4L;
			CountingGeneratedStream stream = new CountingGeneratedStream(generatedLength);
			using GitHubApiClient client = CreateGitHubApiClient(stream, contentLength: null);
			GitHubToolMarketplace marketplace = CreateMarketplace();

			byte[]? iconData = await marketplace.GetIconDataAsync(client, "index-owner", "index-repo", "tools/resources/icon.png", CancellationToken.None);

			Assert.Null(iconData);
			Assert.Equal(GitHubToolMarketplace.MaxMarketplaceIconBytes + 1L, stream.BytesRead);
			Assert.True(stream.BytesRead < generatedLength);
		}

		[Fact]
		public async Task MarketplaceRefreshPropagatesCallerCancellation()
		{
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			cancellationSource.Cancel();
			GitHubTokenResolver resolver = new GitHubTokenResolver(
				CreateTokenStore(),
				NullLogger<GitHubTokenResolver>.Instance,
				(hostname, allowInteractive, cancellationToken) => Task.FromCanceled<string?>(cancellationToken));
			FileReference configFile = FileReference.Combine(new DirectoryReference(Path.GetTempPath()), $"GitHubMarketplaceTests-{Guid.NewGuid():N}.json");
			GitHubToolMarketplace marketplace = new GitHubToolMarketplace(resolver, configFile, NullLogger<GitHubToolMarketplace>.Instance);
			GitHubMarketplaceSettings settings = new GitHubMarketplaceSettings();
			settings.Marketplaces.Add(new GitHubMarketplaceEntry { Name = "Test", ServerUrl = "https://github.example", IndexRepo = "index-owner/index-repo" });
			marketplace.UpdateSettings(settings);

			try
			{
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => marketplace.GetToolsAsync(cancellationSource.Token));
			}
			finally
			{
				if (File.Exists(configFile.FullName))
				{
					File.Delete(configFile.FullName);
				}
			}
		}

		[Fact]
		public async Task SilentUnauthenticatedMarketplaceRefreshIsNonAuthoritative()
		{
			int resolutionCount = 0;
			string? resolvedHostname = null;
			bool resolvedAllowInteractive = true;
			GitHubTokenResolver resolver = new GitHubTokenResolver(
				CreateTokenStore(),
				NullLogger<GitHubTokenResolver>.Instance,
				(hostname, allowInteractive, cancellationToken) =>
				{
					resolutionCount++;
					resolvedHostname = hostname;
					resolvedAllowInteractive = allowInteractive;
					return Task.FromResult<string?>(null);
				});
			FileReference configFile = FileReference.Combine(new DirectoryReference(Path.GetTempPath()), $"GitHubMarketplaceTests-{Guid.NewGuid():N}.json");
			GitHubToolMarketplace marketplace = new GitHubToolMarketplace(resolver, configFile, NullLogger<GitHubToolMarketplace>.Instance);
			GitHubMarketplaceSettings settings = new GitHubMarketplaceSettings();
			settings.Marketplaces.Add(new GitHubMarketplaceEntry { Name = "Test", ServerUrl = "https://github.example", IndexRepo = "index-owner/index-repo" });
			marketplace.UpdateSettings(settings);

			try
			{
				Assert.Empty(await marketplace.GetToolsAsync(CancellationToken.None));
				Assert.False(marketplace.LastRefreshWasAuthoritative);
				Assert.Equal(1, resolutionCount);
				Assert.Equal("github.example", resolvedHostname);
				Assert.False(resolvedAllowInteractive);
			}
			finally
			{
				if (File.Exists(configFile.FullName))
				{
					File.Delete(configFile.FullName);
				}
			}
		}

		[Fact]
		public async Task MarketplaceRefreshWithResolverFailureIsNonAuthoritative()
		{
			GitHubTokenResolver resolver = new GitHubTokenResolver(
				CreateTokenStore(),
				NullLogger<GitHubTokenResolver>.Instance,
				(hostname, allowInteractive, cancellationToken) => Task.FromException<string?>(new InvalidOperationException("Token resolver failed.")));
			FileReference configFile = FileReference.Combine(new DirectoryReference(Path.GetTempPath()), $"GitHubMarketplaceTests-{Guid.NewGuid():N}.json");
			GitHubToolMarketplace marketplace = new GitHubToolMarketplace(resolver, configFile, NullLogger<GitHubToolMarketplace>.Instance);
			GitHubMarketplaceSettings settings = new GitHubMarketplaceSettings();
			settings.Marketplaces.Add(new GitHubMarketplaceEntry { Name = "Test", ServerUrl = "https://github.example", IndexRepo = "index-owner/index-repo" });
			marketplace.UpdateSettings(settings);

			try
			{
				IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

				Assert.Empty(tools);
				Assert.False(marketplace.LastRefreshWasAuthoritative);
			}
			finally
			{
				if (File.Exists(configFile.FullName))
				{
					File.Delete(configFile.FullName);
				}
			}
		}

		[Theory]
		[InlineData(HttpStatusCode.Unauthorized, ToolCatalogRefreshResult.AuthenticationRequired)]
		[InlineData(HttpStatusCode.InternalServerError, ToolCatalogRefreshResult.Success)]
		public async Task IconAuthenticationFailureIsReportedWithoutDroppingToolInventory(HttpStatusCode iconStatus, ToolCatalogRefreshResult expected)
		{
			DirectoryReference root = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(GitHubMarketplaceTests), Guid.NewGuid().ToString("N")));
			SynchronizationContext? previousContext = SynchronizationContext.Current;
			SynchronizationContext.SetSynchronizationContext(null);
			try
			{
				GitHubTokenResolver resolver = new GitHubTokenResolver(
					new GitHubTokenStore(FileReference.Combine(root, "Tokens.dat"), NullLogger<GitHubTokenStore>.Instance), NullLogger<GitHubTokenResolver>.Instance,
					(hostname, allowInteractive, cancellationToken) => Task.FromResult<string?>("resolved-token"));
				GitHubToolMarketplace marketplace = new GitHubToolMarketplace(resolver, FileReference.Combine(root, "Marketplace.json"),
					NullLogger<GitHubToolMarketplace>.Instance, (serverUrl, token) => CreateGitHubApiClient(request =>
					{
						string path = request.RequestUri?.AbsolutePath ?? String.Empty;
						return path switch
						{
							"/repos/index-owner/index-repo/contents/tools" => CreateJsonResponse("[{\"name\":\"good-tool.json\",\"path\":\"tools/good-tool.json\",\"type\":\"file\"}]"),
							"/repos/index-owner/index-repo/contents/tools/good-tool.json" => CreateJsonResponse("{\"name\":\"Good Tool\",\"repo\":\"tool-owner/good-repo\",\"icon\":\"tools/icon.png\"}"),
							"/repos/index-owner/index-repo/contents/tools/icon.png" => new HttpResponseMessage(iconStatus),
							"/repos/tool-owner/good-repo/releases/latest" => CreateJsonResponse("{\"tag_name\":\"v1\",\"assets\":[]}"),
							_ => new HttpResponseMessage(HttpStatusCode.NotFound)
						};
					}));
				GitHubMarketplaceSettings settings = new GitHubMarketplaceSettings();
				settings.Marketplaces.Add(new GitHubMarketplaceEntry { Name = "Test", ServerUrl = "https://github.example", IndexRepo = "index-owner/index-repo" });
				marketplace.UpdateSettings(settings);
				IToolboxTelemetry telemetry = new NullToolboxTelemetry("github-icon-refresh");
				await using ToolCatalog catalog = new ToolCatalog(new[] { marketplace }, NullLogger<ToolCatalog>.Instance, telemetry,
					new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"), NullToolLaunchSettingsService.Instance, null, null,
					FileReference.Combine(root, "Tools.json"), DirectoryReference.Combine(root, "Tools"));
				catalog.AutoUpdate = false;
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5));

				ToolCatalogRefreshResult result = await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5));
				catalog.UpdateMainThread();
				IToolCatalogItem tool = Assert.Single(((IToolCatalog)catalog).Items);
				Assert.Equal("Good Tool", tool.Name);
				Assert.Null(tool.MarketplaceIcon);
				Assert.True(marketplace.LastRefreshWasAuthoritative);
				// Optional image failures keep the inventory usable, but HTTP 401 still needs sign-in guidance.
				Assert.Equal(expected, result);
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(previousContext);
				if (DirectoryReference.Exists(root))
				{
					Directory.Delete(root.FullName, recursive: true);
				}
			}
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public async Task ManualRefreshReportsGitHubAuthenticationAndRecovers(bool missingToken, bool authenticationFirst)
		{
			DirectoryReference root = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(GitHubMarketplaceTests), Guid.NewGuid().ToString("N")));
			SynchronizationContext? previousContext = SynchronizationContext.Current;
			SynchronizationContext.SetSynchronizationContext(null);
			try
			{
				bool recovered = false;
				GitHubTokenResolver resolver = new GitHubTokenResolver(
					new GitHubTokenStore(FileReference.Combine(root, "Tokens.dat"), NullLogger<GitHubTokenStore>.Instance),
					NullLogger<GitHubTokenResolver>.Instance,
					(hostname, allowInteractive, cancellationToken) =>
					{
						Assert.False(allowInteractive);
						return Task.FromResult<string?>(!recovered && missingToken && hostname == "auth.example" ? null : "resolved-token");
					});
				GitHubToolMarketplace marketplace = new GitHubToolMarketplace(resolver, FileReference.Combine(root, "Marketplace.json"),
					NullLogger<GitHubToolMarketplace>.Instance, (serverUrl, token) => CreateGitHubApiClient(request =>
						recovered ? CreateJsonResponse("[]") : new HttpResponseMessage(serverUrl == "https://auth.example" ? HttpStatusCode.Unauthorized : HttpStatusCode.InternalServerError)));
				GitHubMarketplaceEntry authEntry = new GitHubMarketplaceEntry { Name = "Authentication", ServerUrl = "https://auth.example", IndexRepo = "auth/index" };
				GitHubMarketplaceEntry failedEntry = new GitHubMarketplaceEntry { Name = "Unavailable", ServerUrl = "https://failed.example", IndexRepo = "failed/index" };
				GitHubMarketplaceSettings settings = new GitHubMarketplaceSettings();
				settings.Marketplaces.Add(authenticationFirst ? authEntry : failedEntry);
				settings.Marketplaces.Add(authenticationFirst ? failedEntry : authEntry);
				marketplace.UpdateSettings(settings);

				IToolboxTelemetry telemetry = new NullToolboxTelemetry("github-manual-refresh");
				await using ToolCatalog catalog = new ToolCatalog(new[] { marketplace }, NullLogger<ToolCatalog>.Instance, telemetry,
					new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"), NullToolLaunchSettingsService.Instance, null, null,
					FileReference.Combine(root, "Tools.json"), DirectoryReference.Combine(root, "Tools"));
				catalog.AutoUpdate = false;
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5));

				// A later generic failure must not hide the sign-in action needed for another entry.
				Assert.Equal(ToolCatalogRefreshResult.AuthenticationRequired,
					await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.False(marketplace.LastRefreshWasAuthoritative);

				recovered = true;
				Assert.Equal(ToolCatalogRefreshResult.Success,
					await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.True(marketplace.LastRefreshWasAuthoritative);
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(previousContext);
				if (DirectoryReference.Exists(root))
				{
					Directory.Delete(root.FullName, recursive: true);
				}
			}
		}

		[Fact]
		public async Task MarketplaceRefreshWithUnauthorizedDirectoryListingIsNonAuthoritative()
		{
			GitHubTokenResolver resolver = new GitHubTokenResolver(
				CreateTokenStore(),
				NullLogger<GitHubTokenResolver>.Instance,
				(hostname, allowInteractive, cancellationToken) => Task.FromResult<string?>("resolved-token"));
			FileReference configFile = FileReference.Combine(new DirectoryReference(Path.GetTempPath()), $"GitHubMarketplaceTests-{Guid.NewGuid():N}.json");
			GitHubToolMarketplace marketplace = new GitHubToolMarketplace(
				resolver,
				configFile,
				NullLogger<GitHubToolMarketplace>.Instance,
				(serverUrl, token) => CreateGitHubApiClient(request => new HttpResponseMessage(HttpStatusCode.Unauthorized)));
			GitHubMarketplaceSettings settings = new GitHubMarketplaceSettings();
			settings.Marketplaces.Add(new GitHubMarketplaceEntry { Name = "Test", ServerUrl = "https://github.example", IndexRepo = "index-owner/index-repo" });
			marketplace.UpdateSettings(settings);

			try
			{
				IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

				Assert.Empty(tools);
				Assert.False(marketplace.LastRefreshWasAuthoritative);
				Assert.Equal(ToolCatalogRefreshResult.AuthenticationRequired, marketplace.LastRefreshResult);
			}
			finally
			{
				if (File.Exists(configFile.FullName))
				{
					File.Delete(configFile.FullName);
				}
			}
		}

		[Theory]
		[InlineData(HttpStatusCode.InternalServerError, ToolCatalogRefreshResult.Failed)]
		[InlineData(HttpStatusCode.Unauthorized, ToolCatalogRefreshResult.AuthenticationRequired)]
		public async Task MarketplaceRefreshWithToolProcessingFailureKeepsParsedToolButIsNonAuthoritative(HttpStatusCode failure, ToolCatalogRefreshResult expected)
		{
			GitHubTokenResolver resolver = new GitHubTokenResolver(
				CreateTokenStore(),
				NullLogger<GitHubTokenResolver>.Instance,
				(hostname, allowInteractive, cancellationToken) => Task.FromResult<string?>("resolved-token"));
			FileReference configFile = FileReference.Combine(new DirectoryReference(Path.GetTempPath()), $"GitHubMarketplaceTests-{Guid.NewGuid():N}.json");
			GitHubToolMarketplace marketplace = new GitHubToolMarketplace(
				resolver,
				configFile,
				NullLogger<GitHubToolMarketplace>.Instance,
				(serverUrl, token) => CreateGitHubApiClient(request =>
				{
					string requestPath = request.RequestUri?.AbsolutePath ?? String.Empty;
					if (requestPath == "/repos/index-owner/index-repo/contents/tools")
					{
						return CreateJsonResponse("[{\"name\":\"good-tool.json\",\"path\":\"tools/good-tool.json\",\"type\":\"file\"},{\"name\":\"broken-tool.json\",\"path\":\"tools/broken-tool.json\",\"type\":\"file\"}]");
					}
					if (requestPath == "/repos/index-owner/index-repo/contents/tools/good-tool.json")
					{
						return CreateJsonResponse("{\"name\":\"Good Tool\",\"repo\":\"tool-owner/good-repo\"}");
					}
					if (requestPath == "/repos/index-owner/index-repo/contents/tools/broken-tool.json")
					{
						return CreateJsonResponse("{\"name\":\"Broken Tool\",\"repo\":\"tool-owner/broken-repo\"}");
					}
					if (requestPath == "/repos/tool-owner/good-repo/releases/latest")
					{
						return CreateJsonResponse("{\"tag_name\":\"v1\",\"assets\":[]}");
					}
					if (requestPath == "/repos/tool-owner/broken-repo/releases/latest")
					{
						return new HttpResponseMessage(failure);
					}
					return new HttpResponseMessage(HttpStatusCode.NotFound);
				}));
			GitHubMarketplaceSettings settings = new GitHubMarketplaceSettings();
			settings.Marketplaces.Add(new GitHubMarketplaceEntry { Name = "Test", ServerUrl = "https://github.example", IndexRepo = "index-owner/index-repo" });
			marketplace.UpdateSettings(settings);

			try
			{
				IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

				MarketplaceTool tool = Assert.Single(tools);
				Assert.Equal("Good Tool", tool.Name);
				Assert.False(marketplace.LastRefreshWasAuthoritative);
				Assert.Equal(expected, marketplace.LastRefreshResult);
			}
			finally
			{
				if (File.Exists(configFile.FullName))
				{
					File.Delete(configFile.FullName);
				}
			}
		}

		[Theory]
		[InlineData(null, null)]
		[InlineData("", null)]
		[InlineData("sha512:0123456789abcdef", null)]
		[InlineData("sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef", "0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF")]
		[InlineData("SHA256:0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF", "0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF")]
		public void AssetDigestParsingReadsOnlySha256(string? digest, string? expected)
		{
			byte[]? sha256 = GitHubToolMarketplace.ParseSha256Digest(digest);

			Assert.Equal(expected, sha256 == null ? null : Convert.ToHexString(sha256));
		}

		[Theory]
		[InlineData("sha256:")]
		[InlineData("sha256:0123456789abcdef")]
		[InlineData("sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdeg")]
		[InlineData("sha256: 123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef")]
		public void MalformedSha256AssetDigestIsRefusedWithItsMessage(string digest)
		{
			DownloadVerificationException exception = Assert.Throws<DownloadVerificationException>(() => GitHubToolMarketplace.ParseSha256Digest(digest));

			Assert.Equal(exception.Message, ToolCatalog.GetDeploymentFailureMessage("Good Tool", exception));
		}

		// The download is checked against the digest GitHub published before anything is extracted, then each extracted MSI is hashed.
		[Theory]
		[InlineData("match", true)]
		[InlineData("mismatch", true)]
		[InlineData("none", true)]
		[InlineData("none", false)]
		public async Task ReleaseDownloadIsCheckedAgainstTheGitHubDigestBeforeExtraction(string digest, bool containsMsi)
		{
			byte[] archive = containsMsi ? CreateZip(("Toolbox.json", "{}"), ("pkg/LaunchIt.msi", "package")) : CreateZip(("Toolbox.json", "{}"));
			string digestProperty = digest switch
			{
				"match" => $",\"digest\":\"sha256:{Convert.ToHexString(SHA256.HashData(archive)).ToLowerInvariant()}\"",
				"mismatch" => $",\"digest\":\"sha256:{Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes("another release"))).ToLowerInvariant()}\"",
				_ => String.Empty,
			};
			GitHubTokenResolver resolver = new GitHubTokenResolver(
				CreateTokenStore(),
				NullLogger<GitHubTokenResolver>.Instance,
				(hostname, allowInteractive, cancellationToken) => Task.FromResult<string?>("resolved-token"));
			FileReference configFile = FileReference.Combine(new DirectoryReference(Path.GetTempPath()), $"GitHubMarketplaceTests-{Guid.NewGuid():N}.json");
			ListLogger<GitHubToolMarketplace> logger = new ListLogger<GitHubToolMarketplace>();
			GitHubToolMarketplace marketplace = new GitHubToolMarketplace(resolver, configFile, logger, (serverUrl, token) => CreateGitHubApiClient(request =>
			{
				string path = request.RequestUri?.AbsolutePath ?? String.Empty;
				return path switch
				{
					"/repos/index-owner/index-repo/contents/tools" => CreateJsonResponse("[{\"name\":\"good-tool.json\",\"path\":\"tools/good-tool.json\",\"type\":\"file\"}]"),
					"/repos/index-owner/index-repo/contents/tools/good-tool.json" => CreateJsonResponse("{\"name\":\"Good Tool\",\"repo\":\"tool-owner/good-repo\",\"assetPattern\":\"tool.zip\"}"),
					"/repos/tool-owner/good-repo/releases/latest" => CreateJsonResponse($"{{\"tag_name\":\"v1\",\"assets\":[{{\"id\":7,\"name\":\"tool.zip\"{digestProperty}}}]}}"),
					"/repos/tool-owner/good-repo/releases/assets/7" => new HttpResponseMessage(HttpStatusCode.OK) { Content = new ByteArrayContent(archive) },
					_ => new HttpResponseMessage(HttpStatusCode.NotFound),
				};
			}));
			GitHubMarketplaceSettings settings = new GitHubMarketplaceSettings();
			settings.Marketplaces.Add(new GitHubMarketplaceEntry { Name = "Test", ServerUrl = "https://github.example", IndexRepo = "index-owner/index-repo" });
			marketplace.UpdateSettings(settings);
			DirectoryInfo target = Directory.CreateDirectory(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(GitHubMarketplaceTests), Guid.NewGuid().ToString("N")));
			try
			{
				MarketplaceToolDeployment deployment = Assert.IsType<MarketplaceToolDeployment>(Assert.Single(await marketplace.GetToolsAsync(CancellationToken.None)).LatestDeployment);
				Assert.NotNull(deployment.ExtractWithMsiHashesAsync);

				if (digest == "mismatch")
				{
					DownloadVerificationException exception = await Assert.ThrowsAsync<DownloadVerificationException>(() => deployment.ExtractWithMsiHashesAsync(target, CancellationToken.None));
					Assert.Empty(target.EnumerateFileSystemInfos());
					Assert.Equal(exception.Message, ToolCatalog.GetDeploymentFailureMessage("Good Tool", exception));
					Assert.Equal(ToolboxTelemetryErrorKind.DownloadHashMismatch, ToolCatalog.ClassifyErrorKind(exception));
					return;
				}

				IReadOnlyDictionary<string, string> hashes = await deployment.ExtractWithMsiHashesAsync(target, CancellationToken.None);

				Assert.Equal("{}", File.ReadAllText(Path.Combine(target.FullName, "Toolbox.json")));
				// Only a download that carries an MSI says its hash came from the download alone.
				Assert.Equal(digest == "none" && containsMsi, logger.Entries.Any(entry => entry.Level == LogLevel.Information && entry.Message.StartsWith("MSI hash recorded from the download (no GitHub digest)", StringComparison.Ordinal)));
				if (!containsMsi)
				{
					Assert.Empty(hashes);
					return;
				}
				KeyValuePair<string, string> package = Assert.Single(hashes);
				Assert.Equal(Path.Combine("pkg", "LaunchIt.msi"), package.Key);
				Assert.Equal(Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes("package"))), package.Value);
			}
			finally
			{
				target.Delete(recursive: true);
				if (File.Exists(configFile.FullName))
				{
					File.Delete(configFile.FullName);
				}
			}
		}

		static GitHubTokenStore CreateTokenStore()
		{
			string fileName = $"GitHubMarketplaceTests-{Guid.NewGuid():N}.dat";
			FileReference storeFile = FileReference.Combine(new DirectoryReference(Path.GetTempPath()), fileName);
			return new GitHubTokenStore(storeFile, NullLogger<GitHubTokenStore>.Instance);
		}

		static GitHubToolMarketplace CreateMarketplace()
		{
			GitHubTokenResolver resolver = new GitHubTokenResolver(CreateTokenStore(), NullLogger<GitHubTokenResolver>.Instance);
			FileReference configFile = FileReference.Combine(new DirectoryReference(Path.GetTempPath()), $"GitHubMarketplaceTests-{Guid.NewGuid():N}.json");
			return new GitHubToolMarketplace(resolver, configFile, NullLogger<GitHubToolMarketplace>.Instance);
		}

		static GitHubApiClient CreateGitHubApiClient(Stream stream, long? contentLength)
		{
			HttpClient httpClient = new HttpClient(new StreamResponseHandler(stream, contentLength));
			httpClient.BaseAddress = new Uri("https://github.example/");
			return new GitHubApiClient(httpClient);
		}

		static GitHubApiClient CreateGitHubApiClient(Func<HttpRequestMessage, HttpResponseMessage> responseFactory)
		{
			HttpClient httpClient = new HttpClient(new ResponseHandler(responseFactory));
			httpClient.BaseAddress = new Uri("https://github.example/");
			return new GitHubApiClient(httpClient);
		}

		static HttpResponseMessage CreateJsonResponse(string json)
		{
			return new HttpResponseMessage(HttpStatusCode.OK)
			{
				Content = new StringContent(json)
			};
		}

		static byte[] CreateZip(params (string Name, string Contents)[] entries)
		{
			using MemoryStream stream = new MemoryStream();
			using (ZipArchive archive = new ZipArchive(stream, ZipArchiveMode.Create, leaveOpen: true))
			{
				foreach ((string name, string contents) in entries)
				{
					using StreamWriter writer = new StreamWriter(archive.CreateEntry(name).Open());
					writer.Write(contents);
				}
			}
			return stream.ToArray();
		}

		sealed class ListLogger<T> : ILogger<T>
		{
			readonly List<(LogLevel Level, string Message)> _entries = new List<(LogLevel Level, string Message)>();

			public IReadOnlyList<(LogLevel Level, string Message)> Entries
			{
				get
				{
					lock (_entries)
					{
						return _entries.ToArray();
					}
				}
			}

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;

			public bool IsEnabled(LogLevel logLevel) => true;

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				lock (_entries)
				{
					_entries.Add((logLevel, formatter(state, exception)));
				}
			}
		}

		sealed class ResponseHandler : HttpMessageHandler
		{
			readonly Func<HttpRequestMessage, HttpResponseMessage> _responseFactory;

			public ResponseHandler(Func<HttpRequestMessage, HttpResponseMessage> responseFactory)
			{
				_responseFactory = responseFactory;
			}

			protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				return Task.FromResult(_responseFactory(request));
			}
		}

		sealed class StreamResponseHandler : HttpMessageHandler
		{
			readonly Stream _stream;
			readonly long? _contentLength;

			public StreamResponseHandler(Stream stream, long? contentLength)
			{
				_stream = stream;
				_contentLength = contentLength;
			}

			protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			{
				HttpResponseMessage response = new HttpResponseMessage(HttpStatusCode.OK)
				{
					Content = new StreamContent(_stream)
				};
				if (_contentLength.HasValue)
				{
					response.Content.Headers.ContentLength = _contentLength.Value;
				}
				return Task.FromResult(response);
			}
		}

		sealed class CountingGeneratedStream : Stream
		{
			readonly long _length;
			long _position;

			public long BytesRead { get; private set; }

			public CountingGeneratedStream(long length)
			{
				_length = length;
			}

			public override bool CanRead => true;
			public override bool CanSeek => false;
			public override bool CanWrite => false;
			public override long Length => throw new NotSupportedException();
			public override long Position
			{
				get => throw new NotSupportedException();
				set => throw new NotSupportedException();
			}

			public override void Flush()
			{
			}

			public override int Read(byte[] buffer, int offset, int count)
			{
				return Read(buffer.AsSpan(offset, count));
			}

			public override int Read(Span<byte> buffer)
			{
				int bytesRead = (int)Math.Min(buffer.Length, _length - _position);
				if (bytesRead == 0)
				{
					return 0;
				}

				Span<byte> readBuffer = buffer.Slice(0, bytesRead);
				readBuffer.Clear();
				if (_position < s_pngIcon.Length)
				{
					int signatureLength = (int)Math.Min(s_pngIcon.Length - _position, bytesRead);
					s_pngIcon.AsSpan((int)_position, signatureLength).CopyTo(readBuffer);
				}

				_position += bytesRead;
				BytesRead += bytesRead;
				return bytesRead;
			}

			public override Task<int> ReadAsync(byte[] buffer, int offset, int count, CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				return Task.FromResult(Read(buffer, offset, count));
			}

			public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
			{
				cancellationToken.ThrowIfCancellationRequested();
				return new ValueTask<int>(Read(buffer.Span));
			}

			public override long Seek(long offset, SeekOrigin origin)
			{
				throw new NotSupportedException();
			}

			public override void SetLength(long value)
			{
				throw new NotSupportedException();
			}

			public override void Write(byte[] buffer, int offset, int count)
			{
				throw new NotSupportedException();
			}
		}
	}
}
