// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Nodes;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class HordeToolServiceTests
	{
		[Fact]
		public async Task Pinned_cache_directory_failure_uses_the_typed_service_error()
		{
			HordeToolService service = new HordeToolService(
				new NullHordeClientProvider(),
				new FailingAppDirectories(),
				NullLogger<HordeToolService>.Instance);

			HordeToolException exception = await Assert.ThrowsAsync<HordeToolException>(() =>
				service.ResolveAsync("deploy-tool-windows", "deployment", CancellationToken.None));

			Assert.IsType<IOException>(exception.InnerException);
		}

		[Fact]
		public async Task Pinned_cache_hit_with_an_unreadable_version_uses_the_deployment_identity()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows mandatory file locking.");
			using TempAppDirectories dirs = new TempAppDirectories();
			DirectoryReference pinned = DirectoryReference.Combine(dirs.GetCacheDirectory(), "deploy-tool-windows", "deployment");
			DirectoryReference.CreateDirectory(pinned);
			using FileStream lockedMarker = new FileStream(
				Path.Combine(pinned.FullName, ".horde-version"),
				FileMode.Create,
				FileAccess.ReadWrite,
				FileShare.None);
			HordeToolService service = new HordeToolService(
				new NullHordeClientProvider(),
				dirs,
				NullLogger<HordeToolService>.Instance);

			ResolvedTool resolved = await service.ResolveAsync("deploy-tool-windows", "deployment", CancellationToken.None);

			Assert.Equal("deployment", resolved.Version);
			Assert.Equal(pinned, resolved.Directory);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Cache_identifiers_cannot_escape_the_cache_root(bool deploymentTraversal)
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			string outsideRoot = dirs.GetCacheDirectory().FullName + "-outside";
			string outsideName = Path.GetFileName(outsideRoot);
			DirectoryReference escaped = new DirectoryReference(Path.Combine(outsideRoot, "deployment"));
			DirectoryReference.CreateDirectory(escaped);
			HordeToolService service = new HordeToolService(
				new NullHordeClientProvider(),
				dirs,
				NullLogger<HordeToolService>.Instance);
			string toolId = deploymentTraversal ? "deploy-tool-windows" : "../" + outsideName;
			string deploymentId = deploymentTraversal ? "../../" + outsideName + "/deployment" : "deployment";

			try
			{
				HordeToolException exception = await Assert.ThrowsAsync<HordeToolException>(() =>
					service.ResolveAsync(toolId, deploymentId, CancellationToken.None));
				Assert.Contains("invalid", exception.Message, StringComparison.OrdinalIgnoreCase);
			}
			finally
			{
				try
				{
					Directory.Delete(outsideRoot, recursive: true);
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
				}
			}
		}

		[Fact]
		public async Task Cache_identifiers_reject_directory_reference_absolute_syntax()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			HordeToolService service = new HordeToolService(
				new NullHordeClientProvider(),
				dirs,
				NullLogger<HordeToolService>.Instance);

			HordeToolException exception = await Assert.ThrowsAsync<HordeToolException>(() =>
				service.ResolveAsync("C:", "deployment", CancellationToken.None));

			Assert.Contains("invalid", exception.Message, StringComparison.OrdinalIgnoreCase);
		}

		[Theory]
		[InlineData(false, ".")]
		[InlineData(false, " ")]
		[InlineData(true, ".")]
		[InlineData(true, " ")]
		public async Task Cache_identifiers_reject_windows_normalization_aliases(bool deploymentAlias, string suffix)
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			HordeToolService service = new HordeToolService(
				new NullHordeClientProvider(),
				dirs,
				NullLogger<HordeToolService>.Instance);
			string toolId = "deploy-tool-windows" + (deploymentAlias ? "" : suffix);
			string? deploymentId = deploymentAlias ? "deployment" + suffix : null;

			HordeToolException exception = await Assert.ThrowsAsync<HordeToolException>(() =>
				service.ResolveAsync(toolId, deploymentId, CancellationToken.None));

			Assert.Contains("invalid", exception.Message, StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public async Task Reclaim_filesystem_failure_uses_the_typed_service_error()
		{
			HordeToolService service = new HordeToolService(
				new NullHordeClientProvider(),
				new FailingAppDirectories(),
				NullLogger<HordeToolService>.Instance);

			HordeToolException exception = await Assert.ThrowsAsync<HordeToolException>(() =>
				service.DeleteAsync("deploy-tool-windows", "deployment", CancellationToken.None));

			Assert.IsType<IOException>(exception.InnerException);
		}

		[Fact]
		public async Task Cache_listing_skips_an_unreadable_version_and_keeps_readable_entries()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows mandatory file locking.");
			using TempAppDirectories dirs = new TempAppDirectories();
			DirectoryReference readable = DirectoryReference.Combine(dirs.GetCacheDirectory(), "deploy-tool-windows", "readable");
			DirectoryReference.CreateDirectory(readable);
			File.WriteAllText(Path.Combine(readable.FullName, ".horde-version"), "1.2.3");
			DirectoryReference unreadable = DirectoryReference.Combine(dirs.GetCacheDirectory(), "other-tool", "unreadable");
			DirectoryReference.CreateDirectory(unreadable);
			using FileStream lockedMarker = new FileStream(
				Path.Combine(unreadable.FullName, ".horde-version"),
				FileMode.Create,
				FileAccess.ReadWrite,
				FileShare.None);
			HordeToolService service = new HordeToolService(
				new NullHordeClientProvider(),
				dirs,
				NullLogger<HordeToolService>.Instance);

			CachedTool cached = Assert.Single(await service.ListCachedAsync(CancellationToken.None));

			Assert.Equal("deploy-tool-windows", cached.ToolId);
			Assert.Equal("readable", cached.DeploymentId);
			Assert.Equal("1.2.3", cached.Version);
		}

		[Fact]
		public async Task Cache_listing_reclaims_abandoned_delete_staging_without_touching_active_extracts()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			DirectoryReference abandoned = DirectoryReference.Combine(dirs.GetCacheDirectory(), "deploy-tool-windows", "deployment.staging-del-abandoned");
			DirectoryReference.CreateDirectory(abandoned);
			File.WriteAllText(Path.Combine(abandoned.FullName, "tool.exe"), "stale");
			DirectoryReference active = DirectoryReference.Combine(dirs.GetCacheDirectory(), "deploy-tool-windows", "deployment.staging-active");
			DirectoryReference.CreateDirectory(active);
			HordeToolService service = new HordeToolService(
				new NullHordeClientProvider(),
				dirs,
				NullLogger<HordeToolService>.Instance);

			Assert.Empty(await service.ListCachedAsync(CancellationToken.None));
			Assert.False(DirectoryReference.Exists(abandoned));
			Assert.True(DirectoryReference.Exists(active));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Cleanup_access_failure_does_not_replace_the_provisioning_result(bool cancelled)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows read-only file deletion rules.");
			using TempAppDirectories dirs = new TempAppDirectories();
			DirectoryReference toolRoot = DirectoryReference.Combine(dirs.GetCacheDirectory(), "deploy-tool-windows");
			DirectoryReference toolDir = DirectoryReference.Combine(toolRoot, "0123456789abcdef01234567");
			Exception operationFailure = cancelled
				? new OperationCanceledException("Provisioning cancelled.")
				: new InvalidOperationException("Provisioning failed.");
			FailingBlobRef content = new FailingBlobRef(toolRoot, operationFailure);
			FakeToolDeployment deployment = new FakeToolDeployment(content);
			HordeToolService service = new HordeToolService(
				new NullHordeClientProvider(),
				dirs,
				NullLogger<HordeToolService>.Instance);

			try
			{
				if (cancelled)
				{
					OperationCanceledException exception = await Assert.ThrowsAsync<OperationCanceledException>(() =>
						service.ExtractAsync("deploy-tool-windows", deployment, toolRoot, toolDir, CancellationToken.None));
					Assert.Same(operationFailure, exception);
				}
				else
				{
					HordeToolException exception = await Assert.ThrowsAsync<HordeToolException>(() =>
						service.ExtractAsync("deploy-tool-windows", deployment, toolRoot, toolDir, CancellationToken.None));
					Assert.Same(operationFailure, exception.InnerException);
				}
			}
			finally
			{
				content.AllowCleanup();
			}
		}

		sealed class FakeToolDeployment : IToolDeployment
		{
			public ToolDeploymentId Id { get; } = ToolDeploymentId.Parse("0123456789abcdef01234567");
			public string Version => "1.2.3";
			public ToolDeploymentState State => ToolDeploymentState.Complete;
			public double Progress => 1.0;
			public DateTime? StartedAt => null;
			public TimeSpan Duration => TimeSpan.Zero;
			public NamespaceId NamespaceId => new NamespaceId("test");
			public RefName RefName => new RefName("test");
			public IBlobRef<DirectoryNode> Content { get; }

			public FakeToolDeployment(IBlobRef<DirectoryNode> content) => Content = content;

			public Task<IToolDeployment?> UpdateAsync(ToolDeploymentState state, CancellationToken cancellationToken = default) => throw new NotSupportedException();
			public Task<Stream> OpenZipStreamAsync(CancellationToken cancellationToken = default) => throw new NotSupportedException();
		}

		sealed class FailingBlobRef : IBlobRef<DirectoryNode>
		{
			readonly DirectoryReference _toolRoot;
			readonly Exception _failure;
			string? _lockedFile;

			public BlobSerializerOptions? SerializerOptions => null;
			public IBlobRef Innermost => this;

			public FailingBlobRef(DirectoryReference toolRoot, Exception failure)
			{
				_toolRoot = toolRoot;
				_failure = failure;
			}

			public ValueTask FlushAsync(CancellationToken cancellationToken = default) => ValueTask.CompletedTask;

			public ValueTask<BlobData> ReadBlobDataAsync(CancellationToken cancellationToken = default)
			{
				DirectoryInfo staging = Assert.Single(_toolRoot.ToDirectoryInfo().EnumerateDirectories("*.staging-*"));
				_lockedFile = Path.Combine(staging.FullName, "locked.txt");
				File.WriteAllText(_lockedFile, "locked");
				File.SetAttributes(_lockedFile, FileAttributes.ReadOnly);
				return ValueTask.FromException<BlobData>(_failure);
			}

			public bool TryGetLocator(out BlobLocator locator)
			{
				locator = default;
				return false;
			}

			public void AllowCleanup()
			{
				if (_lockedFile != null && File.Exists(_lockedFile))
				{
					File.SetAttributes(_lockedFile, FileAttributes.Normal);
				}
			}
		}

		sealed class FailingAppDirectories : IAppDirectories<UnrealOnboardPlugin>
		{
			public DirectoryReference GetDataDirectory() => throw new NotSupportedException();

			public DirectoryReference GetCacheDirectory() => throw new IOException("Cache unavailable.");
		}

		sealed class TempAppDirectories : IAppDirectories<UnrealOnboardPlugin>, IDisposable
		{
			readonly DirectoryReference _root;

			public TempAppDirectories()
			{
				_root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"uc-horde-tools-{Guid.NewGuid():N}"));
				DirectoryReference.CreateDirectory(_root);
			}

			public DirectoryReference GetDataDirectory() => _root;
			public DirectoryReference GetCacheDirectory() => _root;

			public void Dispose()
			{
				try
				{
					Directory.Delete(_root.FullName, recursive: true);
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
				}
			}
		}
	}
}
