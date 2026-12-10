// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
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
			await using HordeToolService service = new HordeToolService(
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
			await using HordeToolService service = new HordeToolService(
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
			await using HordeToolService service = new HordeToolService(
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
			await using HordeToolService service = new HordeToolService(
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
			await using HordeToolService service = new HordeToolService(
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
			await using HordeToolService service = new HordeToolService(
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
			await using HordeToolService service = new HordeToolService(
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
			await using HordeToolService service = new HordeToolService(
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
			using CancellationTokenSource caller = new CancellationTokenSource();
			Exception operationFailure = cancelled
				? new OperationCanceledException("Provisioning cancelled.", caller.Token)
				: new InvalidOperationException("Provisioning failed.");
			FailingBlobRef content = new FailingBlobRef(toolRoot, operationFailure, cancelled ? caller.Cancel : null);
			FakeToolDeployment deployment = new FakeToolDeployment(content);
			await using HordeToolService service = new HordeToolService(
				new NullHordeClientProvider(),
				dirs,
				NullLogger<HordeToolService>.Instance);

			try
			{
				if (cancelled)
				{
					OperationCanceledException exception = await Assert.ThrowsAsync<OperationCanceledException>(() =>
						service.ExtractAsync("deploy-tool-windows", deployment, toolRoot, toolDir, caller.Token));
					Assert.Same(operationFailure, exception);
				}
				else
				{
					HordeToolException exception = await Assert.ThrowsAsync<HordeToolException>(() =>
						service.ExtractAsync("deploy-tool-windows", deployment, toolRoot, toolDir, CancellationToken.None));
					Assert.Same(operationFailure, exception.InnerException);
				}
				Assert.Equal(cancelled, caller.IsCancellationRequested);
			}
			finally
			{
				content.AllowCleanup();
			}
		}

		[Theory]
		[InlineData("cancelled", (int)HordeToolFailureKind.Unavailable)]
		[InlineData("timeout", (int)HordeToolFailureKind.Unavailable)]
		[InlineData("unauthorized", (int)HordeToolFailureKind.AuthenticationRequired)]
		[InlineData("forbidden", (int)HordeToolFailureKind.AuthorizationDenied)]
		public async Task Download_provider_failures_keep_their_typed_classification(string failureName, int expectedKind)
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			DirectoryReference toolRoot = DirectoryReference.Combine(dirs.GetCacheDirectory(), "deploy-tool-windows");
			DirectoryReference toolDir = DirectoryReference.Combine(toolRoot, "0123456789abcdef01234567");
			Exception failure = failureName switch
			{
				"cancelled" => new OperationCanceledException("Provider timeout"),
				"timeout" => new TimeoutException("Provider timeout"),
				_ => new HttpRequestException("Request failed", null,
					failureName == "unauthorized" ? HttpStatusCode.Unauthorized : HttpStatusCode.Forbidden),
			};
			FailingBlobRef content = new FailingBlobRef(toolRoot, failure);
			FakeToolDeployment deployment = new FakeToolDeployment(content);
			await using HordeToolService service = new HordeToolService(new NullHordeClientProvider(), dirs, NullLogger<HordeToolService>.Instance);
			try
			{
				HordeToolException exception = await Assert.ThrowsAsync<HordeToolException>(() =>
					service.ExtractAsync("deploy-tool-windows", deployment, toolRoot, toolDir, CancellationToken.None));
				Assert.Equal((HordeToolFailureKind)expectedKind, exception.Kind);
				Assert.Same(failure, exception.InnerException);
				Assert.DoesNotContain("Provider timeout", exception.Message, StringComparison.Ordinal);
			}
			finally
			{
				content.AllowCleanup();
			}
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public async Task Caller_cancellation_during_a_transport_failure_remains_cancelled(bool resolving, bool timeout)
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			using CancellationTokenSource caller = new CancellationTokenSource();
			CancellationToken operationToken = default;
			Exception failure = timeout ? new TimeoutException("Transport timed out during cancellation.") : new HttpRequestException("Transport failed during cancellation.");
			HordeToolMarketplaceTests.FakeHordeClient client = new HordeToolMarketplaceTests.FakeHordeClient(true)
			{
				AccessTokenRequest = ct =>
				{
					operationToken = ct;
					caller.Cancel();
					return Task.FromException<string?>(failure);
				}
			};
			RecordingHordeClientProvider provider = new RecordingHordeClientProvider(client);
			await using HordeToolService service = new HordeToolService(provider, dirs, NullLogger<HordeToolService>.Instance);
			Task request = resolving ? service.ResolveAsync("deploy-tool-windows", null, caller.Token) : service.CheckAvailabilityAsync("deploy-tool-windows", null, caller.Token);

			OperationCanceledException exception = await Assert.ThrowsAnyAsync<OperationCanceledException>(() => request);

			Assert.Equal(resolving ? operationToken : caller.Token, exception.CancellationToken);
			if (resolving)
			{
				Assert.Same(failure, exception.InnerException);
			}
			Assert.True(request.IsCanceled);
			await service.StopAsync().WaitAsync(TimeSpan.FromSeconds(5));
			Assert.Equal(1, provider.DisposedReferenceCount);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Caller_cancellation_during_a_download_transport_failure_remains_cancelled(bool timeout)
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			DirectoryReference toolRoot = DirectoryReference.Combine(dirs.GetCacheDirectory(), "deploy-tool-windows");
			DirectoryReference toolDir = DirectoryReference.Combine(toolRoot, "0123456789abcdef01234567");
			using CancellationTokenSource caller = new CancellationTokenSource();
			Exception failure = timeout ? new TimeoutException("Download timed out during cancellation.") : new HttpRequestException("Download failed during cancellation.");
			FailingBlobRef content = new FailingBlobRef(toolRoot, failure, caller.Cancel);
			await using HordeToolService service = new HordeToolService(new NullHordeClientProvider(), dirs, NullLogger<HordeToolService>.Instance);
			try
			{
				Task download = service.ExtractAsync("deploy-tool-windows", new FakeToolDeployment(content), toolRoot, toolDir, caller.Token);
				OperationCanceledException exception = await Assert.ThrowsAnyAsync<OperationCanceledException>(() => download);
				Assert.Equal(caller.Token, exception.CancellationToken);
				Assert.Same(failure, exception.InnerException);
				Assert.True(download.IsCanceled);
				Assert.False(DirectoryReference.Exists(toolDir));
			}
			finally
			{
				content.AllowCleanup();
			}
		}

		[Fact]
		public async Task Pinned_cache_hits_do_not_acquire_a_horde_reference()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			DirectoryReference pinned = DirectoryReference.Combine(dirs.GetCacheDirectory(), "deploy-tool-windows", "deployment");
			DirectoryReference.CreateDirectory(pinned);
			File.WriteAllText(Path.Combine(pinned.FullName, ".horde-version"), "1.2.3");
			RecordingHordeClientProvider provider = new RecordingHordeClientProvider();
			await using HordeToolService service = new HordeToolService(provider, dirs, NullLogger<HordeToolService>.Instance);

			await service.CheckAvailabilityAsync("deploy-tool-windows", "deployment", CancellationToken.None);
			ResolvedTool resolved = await service.ResolveAsync("deploy-tool-windows", "deployment", CancellationToken.None);

			Assert.Equal(pinned, resolved.Directory);
			Assert.Equal("deployment", resolved.DeploymentId);
			Assert.Equal("1.2.3", resolved.Version);
			Assert.Equal(0, provider.NonInteractiveReferenceCount);
			Assert.Equal(0, provider.AttendedReferenceCount);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Remote_tool_requests_use_only_noninteractive_token_acquisition(bool resolving)
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			HordeToolMarketplaceTests.FakeHordeClient client = new HordeToolMarketplaceTests.FakeHordeClient(true);
			RecordingHordeClientProvider provider = new RecordingHordeClientProvider(client);
			await using HordeToolService service = new HordeToolService(provider, dirs, NullLogger<HordeToolService>.Instance);

			HordeToolException exception = await Assert.ThrowsAsync<HordeToolException>(() => RequestAsync(service, resolving));

			Assert.Equal(HordeToolFailureKind.MissingTool, exception.Kind);
			Assert.False(Assert.Single(client.LoginInteractiveValues));
			Assert.Equal(1, provider.NonInteractiveReferenceCount);
			Assert.Equal(0, provider.AttendedReferenceCount);
			Assert.Equal(1, provider.DisposedReferenceCount);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task An_absent_horde_connection_is_reported_as_unavailable(bool resolving)
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using HordeToolService service = new HordeToolService(new NullHordeClientProvider(), dirs, NullLogger<HordeToolService>.Instance);

			HordeToolException exception = await Assert.ThrowsAsync<HordeToolException>(() => RequestAsync(service, resolving));

			Assert.Equal(HordeToolFailureKind.Unavailable, exception.Kind);
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public async Task Unexpected_horde_client_failures_remain_typed_and_release_the_reference(bool resolving, bool invalidJson)
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			Exception failure = invalidJson ? new JsonException("Fixture response contents.") : new InvalidOperationException("Fixture client failure.");
			HordeToolMarketplaceTests.FakeHordeClient client = new HordeToolMarketplaceTests.FakeHordeClient(true)
			{
				AccessTokenRequest = _ => Task.FromException<string?>(failure),
			};
			RecordingHordeClientProvider provider = new RecordingHordeClientProvider(client);
			await using HordeToolService service = new HordeToolService(provider, dirs, NullLogger<HordeToolService>.Instance);

			HordeToolException exception = await Assert.ThrowsAsync<HordeToolException>(() => RequestAsync(service, resolving));

			Assert.Equal(HordeToolFailureKind.Failure, exception.Kind);
			Assert.Same(failure, exception.InnerException);
			Assert.DoesNotContain(failure.Message, exception.Message);
			Assert.Equal(1, provider.DisposedReferenceCount);
		}

		[Theory]
		[InlineData(HttpStatusCode.Unauthorized, (int)HordeToolFailureKind.AuthenticationRequired)]
		[InlineData(HttpStatusCode.Forbidden, (int)HordeToolFailureKind.AuthorizationDenied)]
		[InlineData(HttpStatusCode.NotFound, (int)HordeToolFailureKind.MissingTool)]
		[InlineData(HttpStatusCode.RequestTimeout, (int)HordeToolFailureKind.Unavailable)]
		[InlineData(HttpStatusCode.TooManyRequests, (int)HordeToolFailureKind.Unavailable)]
		[InlineData(null, (int)HordeToolFailureKind.Unavailable)]
		[InlineData(HttpStatusCode.InternalServerError, (int)HordeToolFailureKind.Unavailable)]
		[InlineData(HttpStatusCode.ServiceUnavailable, (int)HordeToolFailureKind.Unavailable)]
		[InlineData(HttpStatusCode.BadRequest, (int)HordeToolFailureKind.Failure)]
		public async Task Verified_http_failures_preserve_their_service_classification(HttpStatusCode? status, int expectedKind)
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			HttpRequestException failure = new HttpRequestException("Fixture request failed.", null, status);
			HordeToolMarketplaceTests.FakeHordeClient client = new HordeToolMarketplaceTests.FakeHordeClient(true)
			{
				AccessTokenRequest = _ => Task.FromException<string?>(failure)
			};
			RecordingHordeClientProvider provider = new RecordingHordeClientProvider(client);
			await using HordeToolService service = new HordeToolService(provider, dirs, NullLogger<HordeToolService>.Instance);

			HordeToolException exception = await Assert.ThrowsAsync<HordeToolException>(() =>
				service.CheckAvailabilityAsync("deploy-tool-windows", null, CancellationToken.None));

			Assert.Equal((HordeToolFailureKind)expectedKind, exception.Kind);
			Assert.Same(failure, exception.InnerException);
			Assert.Equal(1, provider.DisposedReferenceCount);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Request_timeouts_return_unavailable_without_becoming_caller_cancellation(bool resolving)
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			Exception failure = new TaskCanceledException("Fixture timeout", new TimeoutException());
			HordeToolMarketplaceTests.FakeHordeClient client = new HordeToolMarketplaceTests.FakeHordeClient(true)
			{
				AccessTokenRequest = _ => Task.FromException<string?>(failure)
			};
			RecordingHordeClientProvider provider = new RecordingHordeClientProvider(client);
			await using HordeToolService service = new HordeToolService(provider, dirs, NullLogger<HordeToolService>.Instance);

			HordeToolException exception = await Assert.ThrowsAsync<HordeToolException>(() => RequestAsync(service, resolving));

			Assert.Equal(HordeToolFailureKind.Unavailable, exception.Kind);
			Assert.Same(failure, exception.InnerException);
			Assert.Equal(1, provider.DisposedReferenceCount);
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public async Task Shutdown_retains_underlying_horde_work_and_disposes_its_reference(bool resolving, bool cancelCaller)
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			using CancellationTokenSource caller = new CancellationTokenSource();
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource cancelled = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource cleanup = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			HordeToolMarketplaceTests.FakeHordeClient client = new HordeToolMarketplaceTests.FakeHordeClient(true)
			{
				AccessTokenRequest = async ct =>
				{
					using CancellationTokenRegistration registration = ct.Register(() => cancelled.TrySetResult());
					entered.TrySetResult();
					await cleanup.Task;
					ct.ThrowIfCancellationRequested();
					return "fixture-token";
				}
			};
			RecordingHordeClientProvider provider = new RecordingHordeClientProvider(client);
			await using HordeToolService service = new HordeToolService(provider, dirs, NullLogger<HordeToolService>.Instance);
			Task request = resolving
				? service.ResolveAsync("deploy-tool-windows", null, caller.Token)
				: service.CheckAvailabilityAsync("deploy-tool-windows", null, caller.Token);
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
			if (cancelCaller)
			{
				caller.Cancel();
			}
			Task stopping = service.StopAsync();
			try
			{
				await cancelled.Task.WaitAsync(TimeSpan.FromSeconds(5));
				if (cancelCaller && !resolving)
				{
					await Assert.ThrowsAnyAsync<OperationCanceledException>(() => request.WaitAsync(TimeSpan.FromSeconds(5)));
				}
				else
				{
					Assert.False(request.IsCompleted);
				}
				Assert.False(stopping.IsCompleted);
				Assert.Equal(0, provider.DisposedReferenceCount);
				await Assert.ThrowsAsync<ObjectDisposedException>(() => service.CheckAvailabilityAsync("deploy-tool-windows", null, CancellationToken.None));
			}
			finally
			{
				cleanup.TrySetResult();
			}
			await stopping.WaitAsync(TimeSpan.FromSeconds(5));
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => request.WaitAsync(TimeSpan.FromSeconds(5)));
			Assert.Equal(1, provider.DisposedReferenceCount);
			Assert.Equal(1, provider.NonInteractiveReferenceCount);
			Assert.Equal(0, provider.AttendedReferenceCount);
			Assert.Same(stopping, service.StopAsync());
		}

		static Task RequestAsync(HordeToolService service, bool resolving)
			=> resolving
				? service.ResolveAsync("deploy-tool-windows", null, CancellationToken.None)
				: service.CheckAvailabilityAsync("deploy-tool-windows", null, CancellationToken.None);

		sealed class RecordingHordeClientProvider : IHordeClientProvider
		{
			readonly IHordeClient? _client;
			int _attendedReferences;
			int _nonInteractiveReferences;
			int _disposedReferences;

			public int AttendedReferenceCount => Volatile.Read(ref _attendedReferences);
			public int NonInteractiveReferenceCount => Volatile.Read(ref _nonInteractiveReferences);
			public int DisposedReferenceCount => Volatile.Read(ref _disposedReferences);
			public event Action? OnStateChanged { add { } remove { } }
			public event Action? OnAccessTokenStateChanged { add { } remove { } }

			public RecordingHordeClientProvider(IHordeClient? client = null) => _client = client;

			public void Reset() => throw new InvalidOperationException("Tool requests must not reset attended authentication.");

			public IHordeClientRef GetClientRef()
			{
				Interlocked.Increment(ref _attendedReferences);
				return CreateReference();
			}

			public IHordeClientRef GetNonInteractiveClientRef()
			{
				Interlocked.Increment(ref _nonInteractiveReferences);
				return CreateReference();
			}

			IHordeClientRef CreateReference()
				=> new RecordingClientRef(_client ?? throw new InvalidOperationException("Unexpected Horde acquisition for a cached deployment."), this);

			sealed class RecordingClientRef : IHordeClientRef
			{
				readonly RecordingHordeClientProvider _owner;
				int _disposed;
				public IHordeClient Client { get; }

				public RecordingClientRef(IHordeClient client, RecordingHordeClientProvider owner)
				{
					Client = client;
					_owner = owner;
				}

				public void Dispose()
				{
					if (Interlocked.Exchange(ref _disposed, 1) == 0)
					{
						Interlocked.Increment(ref _owner._disposedReferences);
					}
				}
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
			readonly Action? _beforeFailure;
			string? _lockedFile;

			public BlobSerializerOptions? SerializerOptions => null;
			public IBlobRef Innermost => this;

			public FailingBlobRef(DirectoryReference toolRoot, Exception failure, Action? beforeFailure = null)
			{
				_toolRoot = toolRoot;
				_failure = failure;
				_beforeFailure = beforeFailure;
			}

			public ValueTask FlushAsync(CancellationToken cancellationToken = default) => ValueTask.CompletedTask;

			public ValueTask<BlobData> ReadBlobDataAsync(CancellationToken cancellationToken = default)
			{
				DirectoryInfo staging = Assert.Single(_toolRoot.ToDirectoryInfo().EnumerateDirectories("*.staging-*"));
				_lockedFile = Path.Combine(staging.FullName, "locked.txt");
				File.WriteAllText(_lockedFile, "locked");
				File.SetAttributes(_lockedFile, FileAttributes.ReadOnly);
				_beforeFailure?.Invoke();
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
