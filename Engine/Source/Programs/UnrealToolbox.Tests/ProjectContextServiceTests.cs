// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Collections.Concurrent;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ProjectContextServiceTests
	{
		[Fact]
		public async Task FastProviderCompletionDoesNotLoseDiscoveryResultsDuringCleanup()
		{
			IReadOnlyList<ProjectContext> contexts = CreateProviderContexts("fast", "fast-completion");
			FakeProvider provider = new FakeProvider("fast", _ => Task.FromResult(contexts));
			DiscoveryExceptionLogger logger = new DiscoveryExceptionLogger();
			await using ProjectContextService service = new ProjectContextService(new[] { provider }, logger, TimeSpan.FromSeconds(5));
			for (int iteration = 0; iteration < 10000; iteration++)
			{
				ProjectContextSnapshot snapshot = await service.RefreshAsync(TestContext.Current.CancellationToken);
				Assert.True(snapshot.IsComplete, $"Fast discovery {iteration} lost its result: {String.Join(Environment.NewLine, logger.Exceptions)}");
				Assert.Single(snapshot.Contexts);
			}
		}

		sealed class DiscoveryExceptionLogger : ILogger<ProjectContextService>
		{
			public ConcurrentQueue<Exception> Exceptions { get; } = new ConcurrentQueue<Exception>();
			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => true;
			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (exception != null)
				{
					Exceptions.Enqueue(exception);
				}
			}
		}

		[Fact]
		public async Task ChangingConnectionsDropsOldCacheEvenWhenNewConnectionFails()
		{
			bool fail = false;
			FakeProvider provider = new FakeProvider("fake", _ => fail
				? throw new IOException("Offline")
				: Task.FromResult(CreateProviderContexts("fake", "old-server"))) { ConfigurationKey = "old" };
			await using ProjectContextService service = CreateService(provider);
			Assert.Single((await service.RefreshAsync()).Contexts);

			provider.ConfigurationKey = "new";
			fail = true;

			Assert.Empty((await service.GetSnapshotAsync()).Contexts);
			ProjectContextSnapshot snapshot = await service.RefreshAsync();
			Assert.Empty(snapshot.Contexts);
			Assert.False(snapshot.IsComplete);
			Assert.Null(snapshot.LastAuthoritativeRefreshTime);
		}

		[Fact]
		public async Task ConnectionChangeDuringDiscoveryCannotPublishOldConnectionResults()
		{
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int calls = 0;
			FakeProvider provider = new FakeProvider("fake", async token =>
			{
				if (Interlocked.Increment(ref calls) == 1)
				{
					started.TrySetResult();
					await release.Task.WaitAsync(token);
					return CreateProviderContexts("fake", "old-server");
				}
				return CreateProviderContexts("fake", "new-server");
			}) { ConfigurationKey = "old" };
			await using ProjectContextService service = CreateService(provider);
			try
			{
				Task<ProjectContextSnapshot> refresh = service.RefreshAsync();
				await started.Task.WaitAsync(TimeSpan.FromSeconds(5));
				provider.ConfigurationKey = "new";
				release.TrySetResult();

				ProjectContextSnapshot snapshot = await refresh.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.Equal("new-server", Assert.Single(snapshot.Contexts).Workspace.DisplayName);
				Assert.Equal(2, calls);
			}
			finally
			{
				release.TrySetResult();
			}
		}

		[Fact]
		public async Task RestartUsesOnlyCacheFromTheSameConnectionConfiguration()
		{
			FileReference cacheFile = CreateTemporaryCacheFile();
			try
			{
				FakeProvider provider = new FakeProvider("fake", _ => Task.FromResult(CreateProviderContexts("fake", "saved"))) { ConfigurationKey = "saved-connection" };
				await using (ProjectContextService first = CreateService(provider, cacheFile))
				{
					Assert.Single((await first.RefreshAsync()).Contexts);
				}
				await using (ProjectContextService restarted = CreateService(provider, cacheFile))
				{
					Assert.Single((await restarted.GetSnapshotAsync()).Contexts);
				}
				provider.ConfigurationKey = "different-connection";
				await using ProjectContextService changed = CreateService(provider, cacheFile);
				Assert.Empty((await changed.GetSnapshotAsync()).Contexts);
			}
			finally
			{
				File.Delete(cacheFile.FullName);
			}
		}

		[Fact]
		public async Task GetSnapshotReturnsCurrentSnapshotWithoutStartingDiscovery()
		{
			FakeProvider provider = new FakeProvider("fake", _ => Task.FromResult(CreateProviderContexts("fake", "one")));
			await using ProjectContextService service = CreateService(provider);

			ProjectContextSnapshot snapshot = await service.GetSnapshotAsync();

			Assert.Empty(snapshot.Contexts);
			Assert.Null(snapshot.LastAuthoritativeRefreshTime);
			Assert.Equal(0, provider.DiscoveryCount);

			ProjectContextSnapshot refreshedSnapshot = await service.RefreshAsync();

			Assert.Single(refreshedSnapshot.Contexts);
			Assert.Equal(1, provider.DiscoveryCount);
		}

		[Fact]
		public async Task CacheLoadingDoesNotBlockServiceConstruction()
		{
			ProjectContext expectedContext = Assert.Single(CreateProviderContexts("fake", "async-cache"));
			using BlockingProjectContextCache cache = new BlockingProjectContextCache(expectedContext);
			FakeProvider provider = new FakeProvider("fake", _ => throw new InvalidOperationException("Discovery should not run before the cache is loaded."));
			Task<ProjectContextService> construction = Task.Run(() => new ProjectContextService(
				new IProjectContextProvider[] { provider },
				NullLogger<ProjectContextService>.Instance,
				TimeSpan.FromSeconds(1.0),
				(FileReference?)null,
				cache));
			ProjectContextService? service = null;

			try
			{
				await cache.Started.WaitAsync(TimeSpan.FromSeconds(5.0));
				Task winner = await Task.WhenAny(construction, Task.Delay(TimeSpan.FromSeconds(1.0)));
				Assert.Same(construction, winner);

				cache.Release();
				service = await construction;
				Assert.Equal(expectedContext.Id, Assert.Single((await service.GetSnapshotAsync()).Contexts).Id);
			}
			finally
			{
				cache.Release();
				ProjectContextService completedService = service ?? await construction;
				await completedService.DisposeAsync();
			}
		}

		[Fact]
		public async Task CacheLoadFailureDoesNotPreventSnapshotReadsOrRefreshes()
		{
			using ThrowingProjectContextCache cache = new ThrowingProjectContextCache();
			FakeProvider provider = new FakeProvider("fake", _ => Task.FromResult(CreateProviderContexts("fake", "recovered")));
			await using ProjectContextService service = new ProjectContextService(
				new IProjectContextProvider[] { provider },
				NullLogger<ProjectContextService>.Instance,
				TimeSpan.FromSeconds(1.0),
				(FileReference?)null,
				cache);

			Assert.Empty((await service.GetSnapshotAsync()).Contexts);
			ProjectContextSnapshot firstSnapshot = await service.RefreshAsync();
			ProjectContextSnapshot secondSnapshot = await service.RefreshAsync();

			Assert.Single(firstSnapshot.Contexts);
			Assert.Single(secondSnapshot.Contexts);
			Assert.Equal(2, provider.DiscoveryCount);
		}

		[Fact]
		public async Task SuccessfulEmptyRefreshRecordsAuthoritativeRefreshTime()
		{
			FakeProvider provider = new FakeProvider("fake", _ => Task.FromResult<IReadOnlyList<ProjectContext>>(Array.Empty<ProjectContext>()));
			await using ProjectContextService service = CreateService(provider);

			ProjectContextSnapshot snapshot = await service.RefreshAsync();

			Assert.Empty(snapshot.Contexts);
			Assert.True(snapshot.IsComplete);
			Assert.True(snapshot.LastAuthoritativeRefreshTime.HasValue);
			Assert.True(ProjectContextCache.IsFresh(snapshot.LastAuthoritativeRefreshTime.Value));
			Assert.Equal(1, provider.DiscoveryCount);
		}

		[Fact]
		public async Task GetSnapshotHonorsAlreadyCancelledToken()
		{
			await using ProjectContextService service = CreateService(new FakeProvider("fake", _ => Task.FromResult(CreateProviderContexts("fake", "one"))));
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			cancellation.Cancel();

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => service.GetSnapshotAsync(cancellation.Token));
		}

		[Fact]
		public async Task GetSnapshotLoadsCachedContextsWithoutDiscovery()
		{
			string cacheDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ProjectContextServiceTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(cacheDirectory);
			FileReference cacheFile = new FileReference(Path.Combine(cacheDirectory, "ProjectContexts.json"));
			try
			{
				ProjectContext cachedContext = Assert.Single(CreateProviderContexts("fake", "cached"));
				WriteCache(cacheFile, cachedContext);
				FakeProvider provider = new FakeProvider("fake", _ => throw new InvalidOperationException("Discovery should not run for a warm cache."));
				await using ProjectContextService service = CreateService(provider, cacheFile);

				ProjectContextSnapshot snapshot = await service.GetSnapshotAsync();

				ProjectContext context = Assert.Single(snapshot.Contexts);
				Assert.Equal(cachedContext.Id, context.Id);
				Assert.Equal(cachedContext.ProjectFile, context.ProjectFile);
				Assert.True(snapshot.LastAuthoritativeRefreshTime.HasValue);
				Assert.True(ProjectContextCache.IsFresh(snapshot.LastAuthoritativeRefreshTime.Value));
				Assert.Equal(0, provider.DiscoveryCount);
			}
			finally
			{
				if (Directory.Exists(cacheDirectory))
				{
					Directory.Delete(cacheDirectory, recursive: true);
				}
			}
		}

		[Fact]
		public async Task SuccessfulRefreshReplacesProjectContextCache()
		{
			string cacheDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ProjectContextServiceTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(cacheDirectory);
			FileReference cacheFile = new FileReference(Path.Combine(cacheDirectory, "ProjectContexts.json"));
			try
			{
				ProjectContext cachedContext = Assert.Single(CreateProviderContexts("fake", "old"));
				ProjectContext refreshedContext = Assert.Single(CreateProviderContexts("fake", "new")) with
				{
					Workspace = Assert.Single(CreateProviderContexts("fake", "new")).Workspace with
					{
						SourceControlLine = "stream",
						Revision = "revision",
						Properties = new Dictionary<string, string> { ["workspace-key"] = "workspace-value" }
					},
					Properties = new Dictionary<string, string> { ["context-key"] = "context-value" }
				};
				WriteCache(cacheFile, cachedContext);
				FakeProvider provider = new FakeProvider("fake", _ => Task.FromResult<IReadOnlyList<ProjectContext>>(new[] { refreshedContext }));

				await using ProjectContextService service = CreateService(provider, cacheFile);
				ProjectContextSnapshot snapshot = await service.RefreshAsync();
				Assert.Equal(refreshedContext.Id, Assert.Single(snapshot.Contexts).Id);
				Assert.True(snapshot.LastAuthoritativeRefreshTime.HasValue);
				Assert.True(ProjectContextCache.IsFresh(snapshot.LastAuthoritativeRefreshTime.Value));

				FakeProvider reloadProvider = new FakeProvider("fake", _ => throw new InvalidOperationException("Discovery should not run for a warm cache."));
				await using ProjectContextService reloadService = CreateService(reloadProvider, cacheFile);
				ProjectContextSnapshot reloadedSnapshot = await reloadService.GetSnapshotAsync();

				Assert.Equal(refreshedContext.Id, Assert.Single(reloadedSnapshot.Contexts).Id);
				Assert.Equal("stream", reloadedSnapshot.Contexts[0].Workspace.SourceControlLine);
				Assert.Equal("revision", reloadedSnapshot.Contexts[0].Workspace.Revision);
				Assert.Equal("workspace-value", reloadedSnapshot.Contexts[0].Workspace.Properties["workspace-key"]);
				Assert.Equal("context-value", reloadedSnapshot.Contexts[0].Properties["context-key"]);
			}
			finally
			{
				if (Directory.Exists(cacheDirectory))
				{
					Directory.Delete(cacheDirectory, recursive: true);
				}
			}
		}

		[Fact]
		public async Task ProjectContextCacheRoundTripsCaseDistinctProperties()
		{
			string cacheDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ProjectContextServiceTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(cacheDirectory);
			FileReference cacheFile = new FileReference(Path.Combine(cacheDirectory, "ProjectContexts.json"));
			try
			{
				ProjectContext baseContext = Assert.Single(CreateProviderContexts("fake", "case-distinct"));
				ProjectContext context = baseContext with
				{
					Workspace = baseContext.Workspace with
					{
						Properties = new Dictionary<string, string>(StringComparer.Ordinal)
						{
							["WorkspaceKey"] = "workspace-upper",
							["workspacekey"] = "workspace-lower"
						}
					},
					Properties = new Dictionary<string, string>(StringComparer.Ordinal)
					{
						["ContextKey"] = "context-upper",
						["contextkey"] = "context-lower"
					}
				};
				FakeProvider provider = new FakeProvider("fake", _ => Task.FromResult<IReadOnlyList<ProjectContext>>(new[] { context }));

				await using ProjectContextService service = CreateService(provider, cacheFile);
				ProjectContextSnapshot snapshot = await service.RefreshAsync();
				Assert.Same(context, Assert.Single(snapshot.Contexts));

				FakeProvider reloadProvider = new FakeProvider("fake", _ => throw new InvalidOperationException("Discovery should not run for a warm cache."));
				await using ProjectContextService reloadService = CreateService(reloadProvider, cacheFile);
				ProjectContext reloadedContext = Assert.Single((await reloadService.GetSnapshotAsync()).Contexts);

				Assert.Equal("workspace-upper", reloadedContext.Workspace.Properties["WorkspaceKey"]);
				Assert.Equal("workspace-lower", reloadedContext.Workspace.Properties["workspacekey"]);
				Assert.Equal("context-upper", reloadedContext.Properties["ContextKey"]);
				Assert.Equal("context-lower", reloadedContext.Properties["contextkey"]);
				Assert.Equal(0, reloadProvider.DiscoveryCount);
			}
			finally
			{
				if (Directory.Exists(cacheDirectory))
				{
					Directory.Delete(cacheDirectory, recursive: true);
				}
			}
		}

		[Fact]
		public void IncompleteProjectContextCacheDoesNotRestoreAuthority()
		{
			string cacheDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ProjectContextServiceTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(cacheDirectory);
			FileReference cacheFile = new FileReference(Path.Combine(cacheDirectory, "ProjectContexts.json"));
			try
			{
				ProjectContext context = Assert.Single(CreateProviderContexts("fake", "partial"));
				ProjectContextCache cache = new ProjectContextCache(cacheFile);
				DateTimeOffset savedAt = DateTimeOffset.UtcNow;
				cache.Save(new ProjectContextSnapshot
				{
					Contexts = new[] { context },
					IsComplete = false,
					LastAuthoritativeRefreshTime = savedAt
				}, savedAt);

				Assert.True(cache.TryLoad(out ProjectContextSnapshot snapshot, out DateTimeOffset loadedAt, out string? failureReason));
				Assert.Null(failureReason);
				Assert.Equal(savedAt, loadedAt);
				Assert.False(snapshot.IsComplete);
				Assert.Null(snapshot.LastAuthoritativeRefreshTime);
				Assert.Equal(context.Id, Assert.Single(snapshot.Contexts).Id);
			}
			finally
			{
				if (Directory.Exists(cacheDirectory))
				{
					Directory.Delete(cacheDirectory, recursive: true);
				}
			}
		}

		[Fact]
		public async Task FailedRefreshPreservesCachedProjectContexts()
		{
			string cacheDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ProjectContextServiceTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(cacheDirectory);
			FileReference cacheFile = new FileReference(Path.Combine(cacheDirectory, "ProjectContexts.json"));
			try
			{
				ProjectContext cachedContext = Assert.Single(CreateProviderContexts("fake", "cached"));
				WriteCache(cacheFile, cachedContext);
				FakeProvider provider = new FakeProvider("fake", _ => throw new InvalidOperationException("Perforce is temporarily unavailable."));
				await using ProjectContextService service = CreateService(provider, cacheFile);

				ProjectContextSnapshot snapshot = await service.RefreshAsync();

				Assert.Equal(cachedContext.Id, Assert.Single(snapshot.Contexts).Id);
				FakeProvider reloadProvider = new FakeProvider("fake", _ => throw new InvalidOperationException("Discovery should not run for a warm cache."));
				await using ProjectContextService reloadService = CreateService(reloadProvider, cacheFile);
				ProjectContextSnapshot reloadedSnapshot = await reloadService.GetSnapshotAsync();
				Assert.Equal(cachedContext.Id, Assert.Single(reloadedSnapshot.Contexts).Id);
			}
			finally
			{
				if (Directory.Exists(cacheDirectory))
				{
					Directory.Delete(cacheDirectory, recursive: true);
				}
			}
		}

		[Fact]
		public void InvalidJsonNullProjectContextCacheReportsFailure()
		{
			string cacheDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ProjectContextServiceTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(cacheDirectory);
			FileReference cacheFile = new FileReference(Path.Combine(cacheDirectory, "ProjectContexts.json"));
			try
			{
				File.WriteAllText(cacheFile.FullName, "null");

				ProjectContextCache cache = new ProjectContextCache(cacheFile);

				Assert.False(cache.TryLoad(out _, out string? failureReason));
				Assert.False(String.IsNullOrWhiteSpace(failureReason));
			}
			finally
			{
				if (Directory.Exists(cacheDirectory))
				{
					Directory.Delete(cacheDirectory, recursive: true);
				}
			}
		}

		[Theory]
		[InlineData("{\"version\":1,\"contexts\":null}")]
		[InlineData("{\"version\":1}")]
		[InlineData("{\"version\":1,\"contexts\":[null]}")]
		public void InvalidJsonNullProjectContextEntriesReportStructuredFailure(string json)
		{
			string cacheDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ProjectContextServiceTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(cacheDirectory);
			FileReference cacheFile = new FileReference(Path.Combine(cacheDirectory, "ProjectContexts.json"));
			try
			{
				File.WriteAllText(cacheFile.FullName, json);

				ProjectContextCache cache = new ProjectContextCache(cacheFile);

				Assert.False(cache.TryLoad(out _, out string? failureReason));
				Assert.Equal("The cache contains an invalid project context.", failureReason);
			}
			finally
			{
				if (Directory.Exists(cacheDirectory))
				{
					Directory.Delete(cacheDirectory, recursive: true);
				}
			}
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public void InvalidJsonNullProjectContextPropertyValuesReportStructuredFailure(bool useWorkspaceProperties)
		{
			string cacheDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ProjectContextServiceTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(cacheDirectory);
			FileReference cacheFile = new FileReference(Path.Combine(cacheDirectory, "ProjectContexts.json"));
			try
			{
				ProjectContext context = Assert.Single(CreateProviderContexts("fake", "invalid"));
				if (useWorkspaceProperties)
				{
					context = context with
					{
						Workspace = context.Workspace with
						{
							Properties = new Dictionary<string, string> { ["invalid"] = null! }
						}
					};
				}
				else
				{
					context = context with
					{
						Properties = new Dictionary<string, string> { ["invalid"] = null! }
					};
				}
				WriteCache(cacheFile, context);

				ProjectContextCache cache = new ProjectContextCache(cacheFile);

				Assert.False(cache.TryLoad(out _, out string? failureReason));
				Assert.Equal("The cache contains an invalid project context.", failureReason);
			}
			finally
			{
				if (Directory.Exists(cacheDirectory))
				{
					Directory.Delete(cacheDirectory, recursive: true);
				}
			}
		}

		[Fact]
		public void InvalidJsonRelativeWorkspaceRootReportsStructuredFailure()
		{
			string cacheDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ProjectContextServiceTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(cacheDirectory);
			FileReference cacheFile = new FileReference(Path.Combine(cacheDirectory, "ProjectContexts.json"));
			try
			{
				ProjectContext context = Assert.Single(CreateProviderContexts("fake", "invalid-root"));
				WriteCache(cacheFile, context);
				UpdateCacheEntry(cacheFile, "workspaceRootDirectory", "relative-workspace");

				ProjectContextCache cache = new ProjectContextCache(cacheFile);

				Assert.False(cache.TryLoad(out _, out string? failureReason));
				Assert.Equal("The cache contains an invalid project context.", failureReason);
			}
			finally
			{
				if (Directory.Exists(cacheDirectory))
				{
					Directory.Delete(cacheDirectory, recursive: true);
				}
			}
		}

		[Fact]
		public void InvalidJsonProjectOutsideWorkspaceReportsStructuredFailure()
		{
			string cacheDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ProjectContextServiceTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(cacheDirectory);
			FileReference cacheFile = new FileReference(Path.Combine(cacheDirectory, "ProjectContexts.json"));
			try
			{
				ProjectContext context = Assert.Single(CreateProviderContexts("fake", "outside-project"));
				WriteCache(cacheFile, context);
				UpdateCacheEntry(cacheFile, "projectFile", Path.Combine(Path.GetTempPath(), "Outside", "Game.uproject"));

				ProjectContextCache cache = new ProjectContextCache(cacheFile);

				Assert.False(cache.TryLoad(out _, out string? failureReason));
				Assert.Equal("The cache contains an invalid project context.", failureReason);
			}
			finally
			{
				if (Directory.Exists(cacheDirectory))
				{
					Directory.Delete(cacheDirectory, recursive: true);
				}
			}
		}

		[Fact]
		public void InvalidJsonProjectPathMismatchReportsStructuredFailure()
		{
			string cacheDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ProjectContextServiceTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(cacheDirectory);
			FileReference cacheFile = new FileReference(Path.Combine(cacheDirectory, "ProjectContexts.json"));
			try
			{
				ProjectContext context = Assert.Single(CreateProviderContexts("fake", "mismatched-project"));
				WriteCache(cacheFile, context);
				UpdateCacheEntry(cacheFile, "projectPath", "Other/Other.uproject");

				ProjectContextCache cache = new ProjectContextCache(cacheFile);

				Assert.False(cache.TryLoad(out _, out string? failureReason));
				Assert.Equal("The cache contains an invalid project context.", failureReason);
			}
			finally
			{
				if (Directory.Exists(cacheDirectory))
				{
					Directory.Delete(cacheDirectory, recursive: true);
				}
			}
		}

		[Theory]
		[InlineData("properties")]
		[InlineData("workspaceProperties")]
		public void InvalidJsonProjectContextPropertyValuesReportStructuredFailure(string propertyContainer)
		{
			string cacheDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ProjectContextServiceTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(cacheDirectory);
			FileReference cacheFile = new FileReference(Path.Combine(cacheDirectory, "ProjectContexts.json"));
			try
			{
				ProjectContext context = Assert.Single(CreateProviderContexts("fake", "invalid-property"));
				WriteCache(cacheFile, context);
				UpdateCacheProperty(cacheFile, propertyContainer, "invalid", "bad\0value");

				ProjectContextCache cache = new ProjectContextCache(cacheFile);

				Assert.False(cache.TryLoad(out _, out string? failureReason));
				Assert.Equal("The cache contains an invalid project context.", failureReason);
			}
			finally
			{
				if (Directory.Exists(cacheDirectory))
				{
					Directory.Delete(cacheDirectory, recursive: true);
				}
			}
		}

		[Theory]
		[InlineData("providerId")]
		[InlineData("workspaceKey")]
		[InlineData("workspaceRootDirectory")]
		[InlineData("workspaceDisplayName")]
		[InlineData("workspaceSourceControlLine")]
		[InlineData("workspaceRevision")]
		[InlineData("projectPath")]
		[InlineData("projectFile")]
		[InlineData("unavailableReason")]
		public void InvalidJsonProjectContextScalarValuesReportStructuredFailure(string propertyName)
		{
			string cacheDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ProjectContextServiceTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(cacheDirectory);
			FileReference cacheFile = new FileReference(Path.Combine(cacheDirectory, "ProjectContexts.json"));
			try
			{
				ProjectContext context = Assert.Single(CreateProviderContexts("fake", "invalid-scalar"));
				WriteCache(cacheFile, context);
				UpdateCacheEntry(cacheFile, propertyName, "bad\0value");

				ProjectContextCache cache = new ProjectContextCache(cacheFile);

				Assert.False(cache.TryLoad(out _, out string? failureReason));
				Assert.Equal("The cache contains an invalid project context.", failureReason);
			}
			finally
			{
				if (Directory.Exists(cacheDirectory))
				{
					Directory.Delete(cacheDirectory, recursive: true);
				}
			}
		}

		[Fact]
		public void DuplicateProjectContextCacheEntriesReportStructuredFailure()
		{
			string cacheDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ProjectContextServiceTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(cacheDirectory);
			FileReference cacheFile = new FileReference(Path.Combine(cacheDirectory, "ProjectContexts.json"));
			try
			{
				ProjectContext context = Assert.Single(CreateProviderContexts("fake", "duplicate"));
				WriteCache(cacheFile, context, context);

				ProjectContextCache cache = new ProjectContextCache(cacheFile);

				Assert.False(cache.TryLoad(out _, out string? failureReason));
				Assert.Equal("The cache contains duplicate project contexts.", failureReason);
			}
			finally
			{
				if (Directory.Exists(cacheDirectory))
				{
					Directory.Delete(cacheDirectory, recursive: true);
				}
			}
		}

		[Fact]
		public async Task ExpiredProjectContextCacheIsLoadedForLocalValidation()
		{
			string cacheDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ProjectContextServiceTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(cacheDirectory);
			FileReference cacheFile = new FileReference(Path.Combine(cacheDirectory, "ProjectContexts.json"));
			try
			{
				ProjectContext cachedContext = Assert.Single(CreateProviderContexts("fake", "expired"));
				WriteCache(cacheFile, DateTimeOffset.UtcNow - TimeSpan.FromDays(2.0), cachedContext);
				FakeProvider provider = new FakeProvider("fake", _ => throw new InvalidOperationException("Reading an expired cache should not start discovery."));

				await using ProjectContextService service = CreateService(provider, cacheFile);
				ProjectContextSnapshot snapshot = await service.GetSnapshotAsync();

				Assert.Equal(cachedContext.Id, Assert.Single(snapshot.Contexts).Id);
				Assert.True(snapshot.LastAuthoritativeRefreshTime.HasValue);
				Assert.False(ProjectContextCache.IsFresh(snapshot.LastAuthoritativeRefreshTime.Value));
				Assert.Equal(0, provider.DiscoveryCount);
			}
			finally
			{
				if (Directory.Exists(cacheDirectory))
				{
					Directory.Delete(cacheDirectory, recursive: true);
				}
			}
		}

		[Fact]
		public void FutureProjectContextCacheIsNotFresh()
		{
			Assert.False(ProjectContextCache.IsFresh(DateTimeOffset.UtcNow.AddDays(1.0)));
		}

		[Fact]
		public async Task IncompleteRefreshMergesNewContextsWithoutSavingPartialSnapshot()
		{
			string cacheDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ProjectContextServiceTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(cacheDirectory);
			FileReference cacheFile = new FileReference(Path.Combine(cacheDirectory, "ProjectContexts.json"));
			try
			{
				ProjectContext expiredContext = Assert.Single(CreateProviderContexts("fake", "expired"));
				ProjectContext partialContext = Assert.Single(CreateProviderContexts("fake", "partial"));
				WriteCache(cacheFile, DateTimeOffset.UtcNow - TimeSpan.FromDays(2.0), expiredContext);
				FakeProvider provider = new FakeProvider("fake", _ => Task.FromResult<IReadOnlyList<ProjectContext>>(new[] { partialContext }), isComplete: false);

				await using ProjectContextService service = CreateService(provider, cacheFile);
				ProjectContextSnapshot snapshot = await service.RefreshAsync();

				Assert.Equal(new[] { expiredContext.Id, partialContext.Id }, snapshot.Contexts.Select(context => context.Id));
				Assert.False(snapshot.IsComplete);
				Assert.True(snapshot.LastAuthoritativeRefreshTime.HasValue);
				Assert.False(ProjectContextCache.IsFresh(snapshot.LastAuthoritativeRefreshTime.Value));
				FakeProvider reloadProvider = new FakeProvider("fake", _ => throw new InvalidOperationException("An incomplete refresh must not save a replacement cache."));
				await using ProjectContextService reloadService = CreateService(reloadProvider, cacheFile);
				ProjectContextSnapshot reloadedSnapshot = await reloadService.GetSnapshotAsync();
				Assert.Equal(expiredContext.Id, Assert.Single(reloadedSnapshot.Contexts).Id);
			}
			finally
			{
				if (Directory.Exists(cacheDirectory))
				{
					Directory.Delete(cacheDirectory, recursive: true);
				}
			}
		}

		[Fact]
		public async Task ConsecutiveIncompleteRefreshesPreserveExistingPartialProjectContexts()
		{
			ProjectContext partialContext = Assert.Single(CreateProviderContexts("fake", "partial"));
			int discoveryCount = 0;
			FakeProvider provider = new FakeProvider("fake", _ =>
			{
				if (Interlocked.Increment(ref discoveryCount) == 1)
				{
					return Task.FromResult<IReadOnlyList<ProjectContext>>(new[] { partialContext });
				}
				return Task.FromResult<IReadOnlyList<ProjectContext>>(Array.Empty<ProjectContext>());
			}, isComplete: false);
			await using ProjectContextService service = CreateService(provider);

			ProjectContextSnapshot firstSnapshot = await service.RefreshAsync();
			ProjectContextSnapshot secondSnapshot = await service.RefreshAsync();

			Assert.Equal(partialContext.Id, Assert.Single(firstSnapshot.Contexts).Id);
			Assert.Equal(partialContext.Id, Assert.Single(secondSnapshot.Contexts).Id);
		}

		[Fact]
		public async Task IncompleteRefreshPreservesCachedProjectContexts()
		{
			string cacheDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ProjectContextServiceTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(cacheDirectory);
			FileReference cacheFile = new FileReference(Path.Combine(cacheDirectory, "ProjectContexts.json"));
			try
			{
				ProjectContext cachedContext = Assert.Single(CreateProviderContexts("fake", "cached"));
				ProjectContext partialContext = Assert.Single(CreateProviderContexts("fake", "partial"));
				WriteCache(cacheFile, cachedContext);
				FakeProvider provider = new FakeProvider("fake", _ => Task.FromResult<IReadOnlyList<ProjectContext>>(new[] { partialContext }), isComplete: false);
				await using ProjectContextService service = CreateService(provider, cacheFile);

				ProjectContextSnapshot snapshot = await service.RefreshAsync();

				Assert.Equal(new[] { cachedContext.Id, partialContext.Id }, snapshot.Contexts.Select(context => context.Id));
				FakeProvider reloadProvider = new FakeProvider("fake", _ => throw new InvalidOperationException("Discovery should not run for a warm cache."));
				await using ProjectContextService reloadService = CreateService(reloadProvider, cacheFile);
				ProjectContextSnapshot reloadedSnapshot = await reloadService.GetSnapshotAsync();
				Assert.Equal(cachedContext.Id, Assert.Single(reloadedSnapshot.Contexts).Id);
			}
			finally
			{
				if (Directory.Exists(cacheDirectory))
				{
					Directory.Delete(cacheDirectory, recursive: true);
				}
			}
		}

		[Fact]
		public async Task InvalidProjectContextCacheFallsBackToDiscovery()
		{
			string cacheDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ProjectContextServiceTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(cacheDirectory);
			FileReference cacheFile = new FileReference(Path.Combine(cacheDirectory, "ProjectContexts.json"));
			try
			{
				File.WriteAllText(cacheFile.FullName, "{\"version\":999,\"contexts\":[]}");
				ProjectContext expectedContext = Assert.Single(CreateProviderContexts("fake", "recovered"));
				FakeProvider provider = new FakeProvider("fake", _ => Task.FromResult<IReadOnlyList<ProjectContext>>(new[] { expectedContext }));

				await using ProjectContextService service = CreateService(provider, cacheFile);
				ProjectContextSnapshot snapshot = await service.RefreshAsync();

				Assert.Equal(expectedContext.Id, Assert.Single(snapshot.Contexts).Id);
				Assert.Equal(1, provider.DiscoveryCount);
			}
			finally
			{
				if (Directory.Exists(cacheDirectory))
				{
					Directory.Delete(cacheDirectory, recursive: true);
				}
			}
		}

		[Fact]
		public async Task ConcurrentRefreshesShareOneProviderDiscovery()
		{
			TaskCompletionSource<IReadOnlyList<ProjectContext>> pending = new TaskCompletionSource<IReadOnlyList<ProjectContext>>(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource providerStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			FakeProvider provider = new FakeProvider("fake", _ =>
			{
				providerStarted.TrySetResult();
				return pending.Task;
			});
			await using ProjectContextService service = CreateService(provider);

			Task<ProjectContextSnapshot> first = service.RefreshAsync();
			Task<ProjectContextSnapshot> second = service.RefreshAsync();

			await providerStarted.Task.WaitAsync(TimeSpan.FromSeconds(1.0));
			Assert.Equal(1, provider.DiscoveryCount);
			pending.SetResult(CreateProviderContexts("fake", "one"));
			await Task.WhenAll(first, second);
			Assert.Same(first.Result, second.Result);
		}

		[Fact]
		public async Task SnapshotOrderingUsesStableWorkspaceIdentityWhenDisplayNamesMatch()
		{
			ProjectContext workspaceA = Assert.Single(CreateProviderContexts("fake", "a"));
			ProjectContext workspaceB = Assert.Single(CreateProviderContexts("fake", "b"));
			workspaceA = workspaceA with { Workspace = workspaceA.Workspace with { DisplayName = "Shared" } };
			workspaceB = workspaceB with { Workspace = workspaceB.Workspace with { DisplayName = "Shared" } };
			FakeProvider provider = new FakeProvider("fake", _ => Task.FromResult<IReadOnlyList<ProjectContext>>(new[] { workspaceB, workspaceA }));

			await using ProjectContextService service = CreateService(provider);
			ProjectContextSnapshot snapshot = await service.RefreshAsync();

			Assert.Equal(new[] { "a", "b" }, snapshot.Contexts.Select(x => x.Workspace.Id.WorkspaceKey));
		}

		[Fact]
		public async Task ProvidersDiscoverConcurrently()
		{
			TaskCompletionSource firstStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource secondStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			FakeProvider firstProvider = new FakeProvider("first", async _ =>
			{
				firstStarted.TrySetResult();
				await release.Task;
				return CreateProviderContexts("first", "one");
			});
			FakeProvider secondProvider = new FakeProvider("second", async _ =>
			{
				secondStarted.TrySetResult();
				await release.Task;
				return CreateProviderContexts("second", "two");
			});
			await using ProjectContextService service = CreateService(firstProvider, secondProvider);

			Task<ProjectContextSnapshot> refresh = service.RefreshAsync();
			await Task.WhenAll(firstStarted.Task, secondStarted.Task).WaitAsync(TimeSpan.FromSeconds(1.0));
			Assert.Equal(1, firstProvider.DiscoveryCount);
			Assert.Equal(1, secondProvider.DiscoveryCount);
			release.SetResult();

			Assert.Equal(2, (await refresh).Contexts.Count);
		}

		[Fact]
		public async Task FailedProviderDoesNotHideHealthyProviderContexts()
		{
			FakeProvider healthy = new FakeProvider("healthy", _ => Task.FromResult(CreateProviderContexts("healthy", "one")));
			FakeProvider failing = new FakeProvider("failing", _ => throw new InvalidOperationException("offline"));
			await using ProjectContextService service = CreateService(healthy, failing);

			ProjectContextSnapshot snapshot = await service.RefreshAsync();

			ProjectContext context = Assert.Single(snapshot.Contexts);
			Assert.Equal("healthy", context.Id.WorkspaceId.ProviderId);
			Assert.False(snapshot.IsComplete);
		}

		[Fact]
		public async Task ProviderCannotReturnContextOwnedByAnotherProvider()
		{
			FakeProvider healthy = new FakeProvider("healthy", _ => Task.FromResult(CreateProviderContexts("healthy", "one")));
			FakeProvider invalid = new FakeProvider("invalid", _ => Task.FromResult(CreateProviderContexts("other", "wrong")));
			await using ProjectContextService service = CreateService(healthy, invalid);

			ProjectContextSnapshot snapshot = await service.RefreshAsync();

			ProjectContext context = Assert.Single(snapshot.Contexts);
			Assert.Equal("healthy", context.Id.WorkspaceId.ProviderId);
		}

		[Fact]
		public async Task ProviderCannotReturnContextWithMismatchedWorkspaceIdentity()
		{
			FakeProvider healthy = new FakeProvider("healthy", _ => Task.FromResult(CreateProviderContexts("healthy", "one")));
			ProjectContext invalidContext = Assert.Single(CreateProviderContexts("invalid", "context-workspace"));
			SourceWorkspaceId differentWorkspaceId = new SourceWorkspaceId { ProviderId = "invalid", WorkspaceKey = "source-workspace" };
			invalidContext = invalidContext with { Workspace = invalidContext.Workspace with { Id = differentWorkspaceId } };
			FakeProvider invalid = new FakeProvider("invalid", _ => Task.FromResult<IReadOnlyList<ProjectContext>>(new[] { invalidContext }));
			await using ProjectContextService service = CreateService(healthy, invalid);

			ProjectContextSnapshot snapshot = await service.RefreshAsync();

			ProjectContext context = Assert.Single(snapshot.Contexts);
			Assert.Equal("healthy", context.Id.WorkspaceId.ProviderId);
		}

		[Fact]
		public async Task CallerCancellationDoesNotCancelSharedDiscovery()
		{
			TaskCompletionSource<IReadOnlyList<ProjectContext>> pending = new TaskCompletionSource<IReadOnlyList<ProjectContext>>(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource providerStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			CancellationToken providerToken = default;
			FakeProvider provider = new FakeProvider("fake", cancellationToken =>
			{
				providerToken = cancellationToken;
				providerStarted.TrySetResult();
				return pending.Task;
			});
			await using ProjectContextService service = CreateService(provider);
			using CancellationTokenSource cancellation = new CancellationTokenSource();

			Task<ProjectContextSnapshot> cancelledWait = service.RefreshAsync(cancellation.Token);
			await providerStarted.Task.WaitAsync(TimeSpan.FromSeconds(1.0));
			cancellation.Cancel();
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => cancelledWait);
			Assert.False(providerToken.IsCancellationRequested);

			Task<ProjectContextSnapshot> survivingWait = service.RefreshAsync();
			pending.SetResult(CreateProviderContexts("fake", "one"));
			Assert.Single((await survivingWait).Contexts);
			Assert.Equal(1, provider.DiscoveryCount);
		}

		[Fact]
		public async Task ProjectContextServiceStopAwaitsProviderCompletion()
		{
			TaskCompletionSource providerStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource cancellationObserved = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<IReadOnlyList<ProjectContext>> releaseProvider = new TaskCompletionSource<IReadOnlyList<ProjectContext>>(TaskCreationOptions.RunContinuationsAsynchronously);
			FakeProvider provider = new FakeProvider("fake", cancellationToken =>
			{
				providerStarted.TrySetResult();
				cancellationToken.Register(() => cancellationObserved.TrySetResult());
				return releaseProvider.Task;
			});
			await using ProjectContextService service = new ProjectContextService(
				new IProjectContextProvider[] { provider },
				NullLogger<ProjectContextService>.Instance,
				TimeSpan.FromSeconds(30.0));

			try
			{
				Task<ProjectContextSnapshot> refresh = service.RefreshAsync();
				await providerStarted.Task.WaitAsync(TimeSpan.FromSeconds(1.0));

				MethodInfo? stopMethod = typeof(ProjectContextService).GetMethod("StopAsync", BindingFlags.Instance | BindingFlags.Public);
				Assert.NotNull(stopMethod);
				Task stop = (Task)stopMethod!.Invoke(service, new object[] { CancellationToken.None })!;

				await cancellationObserved.Task.WaitAsync(TimeSpan.FromSeconds(1.0));
				Assert.False(stop.IsCompleted);
				releaseProvider.TrySetResult(CreateProviderContexts("fake", "stopped"));

				await stop.WaitAsync(TimeSpan.FromSeconds(1.0));
				await refresh.WaitAsync(TimeSpan.FromSeconds(1.0));
			}
			finally
			{
				releaseProvider.TrySetResult(CreateProviderContexts("fake", "released"));
			}
		}

		[Fact]
		public async Task ProjectContextServiceStopCancelsCacheGatedRefreshAndSkipsLateCachePublication()
		{
			ProjectContext cachedContext = Assert.Single(CreateProviderContexts("fake", "late-cache"));
			using BlockingProjectContextCache cache = new BlockingProjectContextCache(cachedContext);
			FakeProvider provider = new FakeProvider("fake", _ => throw new InvalidOperationException("Provider discovery should not start after shutdown."));
			await using ProjectContextService service = new ProjectContextService(
				new IProjectContextProvider[] { provider },
				NullLogger<ProjectContextService>.Instance,
				TimeSpan.FromSeconds(1.0),
				(FileReference?)null,
				cache);

			try
			{
				await cache.Started.WaitAsync(TimeSpan.FromSeconds(1.0));
				Task<ProjectContextSnapshot> refresh = service.RefreshAsync();
				Task stop = service.StopAsync();

				await stop.WaitAsync(TimeSpan.FromSeconds(1.0));
				Assert.Equal(0, provider.DiscoveryCount);
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => refresh);

				cache.Release();
				await cache.Completed.WaitAsync(TimeSpan.FromSeconds(1.0));
				Assert.Empty((await service.GetSnapshotAsync()).Contexts);
			}
			finally
			{
				cache.Release();
				await cache.Completed.WaitAsync(TimeSpan.FromSeconds(1.0));
			}
		}

		[Fact]
		public async Task ProjectContextServiceDisposeCancelsAndAwaitsProviderCompletion()
		{
			TaskCompletionSource providerStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource cancellationObserved = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<IReadOnlyList<ProjectContext>> releaseProvider = new TaskCompletionSource<IReadOnlyList<ProjectContext>>(TaskCreationOptions.RunContinuationsAsynchronously);
			FakeProvider provider = new FakeProvider("fake", cancellationToken =>
			{
				providerStarted.TrySetResult();
				cancellationToken.Register(() => cancellationObserved.TrySetResult());
				return releaseProvider.Task;
			});
			await using ProjectContextService service = CreateService(provider);
			try
			{
				Task<ProjectContextSnapshot> refresh = service.RefreshAsync();
				await providerStarted.Task.WaitAsync(TimeSpan.FromSeconds(1.0));

				Task dispose = service.DisposeAsync().AsTask();
				await cancellationObserved.Task.WaitAsync(TimeSpan.FromSeconds(1.0));
				Assert.False(dispose.IsCompleted);
				releaseProvider.TrySetResult(CreateProviderContexts("fake", "disposed"));

				await dispose.WaitAsync(TimeSpan.FromSeconds(1.0));
				await refresh.WaitAsync(TimeSpan.FromSeconds(1.0));
				await service.StopAsync().WaitAsync(TimeSpan.FromSeconds(1.0));
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => service.RefreshAsync());
				await service.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(1.0));
			}
			finally
			{
				releaseProvider.TrySetResult(CreateProviderContexts("fake", "released"));
			}
		}

		[Fact]
		public async Task ProjectContextServiceShutdownContinuesAfterCancellationCallbackFailure()
		{
			TaskCompletionSource providerStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource callbackInvoked = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<IReadOnlyList<ProjectContext>> releaseProvider = new TaskCompletionSource<IReadOnlyList<ProjectContext>>(TaskCreationOptions.RunContinuationsAsynchronously);
			FakeProvider provider = new FakeProvider("fake", cancellationToken =>
			{
				providerStarted.TrySetResult();
				cancellationToken.Register(() =>
				{
					callbackInvoked.TrySetResult();
					throw new InvalidOperationException("Cancellation callback failed.");
				});
				return releaseProvider.Task;
			});
			await using ProjectContextService service = CreateService(provider);
			try
			{
				Task<ProjectContextSnapshot> refresh = service.RefreshAsync();
				await providerStarted.Task.WaitAsync(TimeSpan.FromSeconds(1.0));

				Task dispose = service.DisposeAsync().AsTask();
				await callbackInvoked.Task.WaitAsync(TimeSpan.FromSeconds(1.0));
				Assert.False(dispose.IsCompleted);
				releaseProvider.TrySetResult(CreateProviderContexts("fake", "shutdown"));

				await dispose.WaitAsync(TimeSpan.FromSeconds(1.0));
				await refresh.WaitAsync(TimeSpan.FromSeconds(1.0));
				await service.StopAsync().WaitAsync(TimeSpan.FromSeconds(1.0));
				await service.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(1.0));
			}
			finally
			{
				releaseProvider.TrySetResult(CreateProviderContexts("fake", "released"));
				await service.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(1.0));
			}
		}

		[Fact]
		public async Task TimedOutProviderRetriesOnlyAfterThePreviousOperationFinishes()
		{
			TaskCompletionSource firstAttemptStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseFirstAttempt = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource secondHealthyAttemptStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int attempt = 0;
			FakeProvider timed = new FakeProvider("timed", async cancellationToken =>
			{
				if (Interlocked.Increment(ref attempt) == 1)
				{
					firstAttemptStarted.TrySetResult();
					await releaseFirstAttempt.Task;
					cancellationToken.ThrowIfCancellationRequested();
				}
				return CreateProviderContexts("timed", "recovered");
			});
			int healthyAttempt = 0;
			FakeProvider healthy = new FakeProvider("healthy", _ =>
			{
				if (Interlocked.Increment(ref healthyAttempt) == 2)
				{
					secondHealthyAttemptStarted.TrySetResult();
				}
				return Task.FromResult(CreateProviderContexts("healthy", "one"));
			});
			await using ProjectContextService service = new ProjectContextService(
				new IProjectContextProvider[] { timed, healthy },
				NullLogger<ProjectContextService>.Instance,
				TimeSpan.FromMilliseconds(100.0));

			try
			{
				Task<ProjectContextSnapshot> firstRefresh = service.RefreshAsync();
				await firstAttemptStarted.Task.WaitAsync(TimeSpan.FromSeconds(1.0));
				ProjectContextSnapshot first = await firstRefresh;
				Assert.Single(first.Contexts);
				Assert.Equal(1, timed.DiscoveryCount);

				Task<ProjectContextSnapshot> secondRefresh = service.RefreshAsync();
				await secondHealthyAttemptStarted.Task.WaitAsync(TimeSpan.FromSeconds(1.0));
				Assert.Equal(1, timed.DiscoveryCount);
				releaseFirstAttempt.TrySetResult();

				ProjectContextSnapshot second = await secondRefresh;
				Assert.Single(second.Contexts);
				Assert.Equal(1, timed.DiscoveryCount);

				ProjectContextSnapshot third = await service.RefreshAsync();
				Assert.Equal(2, third.Contexts.Count);
				Assert.Equal(2, timed.DiscoveryCount);
			}
			finally
			{
				releaseFirstAttempt.TrySetResult();
			}
		}

		[Fact]
		public async Task CompletedRefreshAllowsImmediateRetry()
		{
			TaskCompletionSource providerStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseProvider = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int attempt = 0;
			FakeProvider provider = new FakeProvider("fake", async _ =>
			{
				attempt++;
				if (attempt == 1)
				{
					providerStarted.TrySetResult();
					await releaseProvider.Task;
				}
				return CreateProviderContexts("fake", $"attempt-{attempt}");
			});
			await using ProjectContextService service = CreateService(provider);
			Task<ProjectContextSnapshot> first = service.RefreshAsync();
			await providerStarted.Task.WaitAsync(TimeSpan.FromSeconds(1.0));

			Task retryAfterCompletion;
			SynchronizationContext? originalContext = SynchronizationContext.Current;
			try
			{
				SynchronizationContext.SetSynchronizationContext(new InlineSynchronizationContext());
				retryAfterCompletion = RefreshAfterCompletionAsync(service, first);
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(originalContext);
			}
			releaseProvider.SetResult();
			await retryAfterCompletion;

			Assert.Equal(2, provider.DiscoveryCount);
		}

		[Fact]
		public async Task TimedOutProviderThatIgnoresCancellationDoesNotOverlapRetry()
		{
			TaskCompletionSource<IReadOnlyList<ProjectContext>> pending = new TaskCompletionSource<IReadOnlyList<ProjectContext>>(TaskCreationOptions.RunContinuationsAsynchronously);
			FakeProvider provider = new FakeProvider("timed", _ => pending.Task);
			await using ProjectContextService service = new ProjectContextService(
				new[] { provider },
				NullLogger<ProjectContextService>.Instance,
				TimeSpan.FromMilliseconds(50.0));

			ProjectContextSnapshot first = await service.RefreshAsync();
			Assert.Empty(first.Contexts);

			Task<ProjectContextSnapshot> retry = service.RefreshAsync();
			Assert.Equal(1, provider.DiscoveryCount);
			pending.SetResult(CreateProviderContexts("timed", "recovered"));

			Assert.Single((await retry).Contexts);
		}

		[Fact]
		public async Task TimedOutProviderCanUseCancellationTokenUntilDiscoveryCompletes()
		{
			TaskCompletionSource providerStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseProvider = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<Exception?> providerCompleted = new TaskCompletionSource<Exception?>(TaskCreationOptions.RunContinuationsAsynchronously);
			FakeProvider provider = new FakeProvider("timed", async cancellationToken =>
			{
				try
				{
					providerStarted.TrySetResult();
					await releaseProvider.Task;
					using WaitHandle waitHandle = cancellationToken.WaitHandle;
					providerCompleted.TrySetResult(null);
				}
				catch (Exception ex)
				{
					providerCompleted.TrySetResult(ex);
					throw;
				}
				return CreateProviderContexts("timed", "completed");
			});
			await using ProjectContextService service = new ProjectContextService(
				new[] { provider },
				NullLogger<ProjectContextService>.Instance,
				TimeSpan.FromMilliseconds(50.0));

			try
			{
				Task<ProjectContextSnapshot> refresh = service.RefreshAsync();
				await providerStarted.Task.WaitAsync(TimeSpan.FromSeconds(1.0));

				ProjectContextSnapshot first = await refresh;
				Assert.Empty(first.Contexts);
				releaseProvider.TrySetResult();

				Exception? providerException = await providerCompleted.Task.WaitAsync(TimeSpan.FromSeconds(1.0));
				Assert.Null(providerException);
			}
			finally
			{
				releaseProvider.TrySetResult();
			}
		}

		static ProjectContextService CreateService(params IProjectContextProvider[] providers)
		{
			return new ProjectContextService(providers, NullLogger<ProjectContextService>.Instance, TimeSpan.FromSeconds(1.0));
		}

		static ProjectContextService CreateService(FakeProvider provider, FileReference cacheFile)
		{
			return new ProjectContextService(
				new IProjectContextProvider[] { provider },
				NullLogger<ProjectContextService>.Instance,
				TimeSpan.FromSeconds(1.0),
				cacheFile);
		}

		static void WriteCache(FileReference cacheFile, params ProjectContext[] contexts)
		{
			WriteCache(cacheFile, DateTimeOffset.UtcNow, contexts);
		}

		static void WriteCache(FileReference cacheFile, DateTimeOffset savedAt, params ProjectContext[] contexts)
		{
			JsonSerializerOptions options = new JsonSerializerOptions
			{
				PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
				DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull
			};
			options.Converters.Add(new JsonStringEnumConverter());
			object state = new
			{
				Version = 1,
				SavedAt = savedAt,
				Contexts = contexts.Select(context => new
				{
					ProviderId = context.Id.WorkspaceId.ProviderId,
					WorkspaceKey = context.Id.WorkspaceId.WorkspaceKey,
					WorkspaceRootDirectory = context.Workspace.RootDirectory,
					WorkspaceDisplayName = context.Workspace.DisplayName,
					WorkspaceSourceControlLine = context.Workspace.SourceControlLine,
					WorkspaceRevision = context.Workspace.Revision,
					WorkspaceProperties = context.Workspace.Properties,
					ProjectPath = context.Id.ProjectPath,
					ProjectFile = context.ProjectFile,
					Availability = context.Availability,
					UnavailableReason = context.UnavailableReason,
					Properties = context.Properties
				}).ToArray()
			};
			File.WriteAllText(cacheFile.FullName, JsonSerializer.Serialize(state, options));
		}

		static void UpdateCacheEntry(FileReference cacheFile, string propertyName, string value)
		{
			JsonNode? parsed = JsonNode.Parse(File.ReadAllText(cacheFile.FullName));
			System.Text.Json.Nodes.JsonObject root = Assert.IsType<System.Text.Json.Nodes.JsonObject>(parsed);
			System.Text.Json.Nodes.JsonArray contexts = Assert.IsType<System.Text.Json.Nodes.JsonArray>(root["contexts"]);
			System.Text.Json.Nodes.JsonObject context = Assert.IsType<System.Text.Json.Nodes.JsonObject>(contexts[0]);
			context[propertyName] = value;
			File.WriteAllText(cacheFile.FullName, root.ToJsonString());
		}

		static void UpdateCacheProperty(FileReference cacheFile, string propertyContainer, string propertyName, string value)
		{
			JsonNode? parsed = JsonNode.Parse(File.ReadAllText(cacheFile.FullName));
			System.Text.Json.Nodes.JsonObject root = Assert.IsType<System.Text.Json.Nodes.JsonObject>(parsed);
			System.Text.Json.Nodes.JsonArray contexts = Assert.IsType<System.Text.Json.Nodes.JsonArray>(root["contexts"]);
			System.Text.Json.Nodes.JsonObject context = Assert.IsType<System.Text.Json.Nodes.JsonObject>(contexts[0]);
			System.Text.Json.Nodes.JsonObject properties = Assert.IsType<System.Text.Json.Nodes.JsonObject>(context[propertyContainer]);
			properties[propertyName] = value;
			File.WriteAllText(cacheFile.FullName, root.ToJsonString());
		}

		static async Task RefreshAfterCompletionAsync(ProjectContextService service, Task<ProjectContextSnapshot> firstRefresh)
		{
			await firstRefresh;
			await service.RefreshAsync();
		}

		static IReadOnlyList<ProjectContext> CreateProviderContexts(string providerId, string workspaceKey)
		{
			SourceWorkspaceId workspaceId = new SourceWorkspaceId { ProviderId = providerId, WorkspaceKey = workspaceKey };
			SourceWorkspace workspace = new SourceWorkspace
			{
				Id = workspaceId,
				RootDirectory = Path.Combine(Path.GetTempPath(), "Workspace"),
				DisplayName = workspaceKey,
				Properties = new Dictionary<string, string>()
			};
			ProjectContext context = new ProjectContext
			{
				Id = new ProjectContextId { WorkspaceId = workspaceId, ProjectPath = "Game/Game.uproject" },
				Workspace = workspace,
				ProjectFile = Path.Combine(workspace.RootDirectory, "Game", "Game.uproject"),
				Availability = ProjectContextAvailability.Available,
				Properties = new Dictionary<string, string>()
			};
			return new[] { context };
		}

		static FileReference CreateTemporaryCacheFile()
		{
			return new FileReference(Path.Combine(Path.GetTempPath(), $"UnrealToolbox.ProjectContexts.{Guid.NewGuid():N}.json"));
		}

		sealed class FakeProvider : IProjectContextProvider
		{
			readonly Func<CancellationToken, Task<IReadOnlyList<ProjectContext>>> _discover;
			readonly bool _isComplete;

			public string ProviderId { get; }
			public string? ConfigurationKey { get; set; }
			public int DiscoveryCount { get; private set; }

			public FakeProvider(string providerId, Func<CancellationToken, Task<IReadOnlyList<ProjectContext>>> discover, bool isComplete = true)
			{
				ProviderId = providerId;
				_discover = discover;
				_isComplete = isComplete;
			}

			public async Task<ProjectContextDiscoveryResult> DiscoverAsync(CancellationToken cancellationToken)
			{
				DiscoveryCount++;
				IReadOnlyList<ProjectContext> contexts = await _discover(cancellationToken);
				return new ProjectContextDiscoveryResult(contexts, _isComplete);
			}
		}

		sealed class BlockingProjectContextCache : ProjectContextCache, IDisposable
		{
			readonly ProjectContext _context;
			readonly FileReference _file;
			readonly TaskCompletionSource _started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _completed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public BlockingProjectContextCache(ProjectContext context)
				: this(context, CreateTemporaryCacheFile())
			{
			}

			BlockingProjectContextCache(ProjectContext context, FileReference file)
				: base(file)
			{
				_context = context;
				_file = file;
			}

			public Task Started => _started.Task;
			public Task Completed => _completed.Task;

			public override bool TryLoad(out ProjectContextSnapshot snapshot, out DateTimeOffset savedAt, out string? failureReason)
			{
				try
				{
					_started.TrySetResult();
					_release.Task.GetAwaiter().GetResult();
					snapshot = new ProjectContextSnapshot
					{
						Contexts = new[] { _context },
						LastAuthoritativeRefreshTime = DateTimeOffset.UtcNow
					};
					savedAt = snapshot.LastAuthoritativeRefreshTime!.Value;
					failureReason = null;
					return true;
				}
				finally
				{
					_completed.TrySetResult();
				}
			}

			public void Release()
			{
				_release.TrySetResult();
			}

			public void Dispose()
			{
				File.Delete(_file.FullName);
			}
		}

		sealed class ThrowingProjectContextCache : ProjectContextCache, IDisposable
		{
			readonly FileReference _file;

			public ThrowingProjectContextCache()
				: this(CreateTemporaryCacheFile())
			{
			}

			ThrowingProjectContextCache(FileReference file)
				: base(file)
			{
				_file = file;
			}

			public override bool TryLoad(out ProjectContextSnapshot snapshot, out DateTimeOffset savedAt, out string? failureReason)
			{
				throw new InvalidOperationException("Cache load failed.");
			}

			public void Dispose()
			{
				File.Delete(_file.FullName);
			}
		}

		sealed class InlineSynchronizationContext : SynchronizationContext
		{
			public override void Post(SendOrPostCallback callback, object? state)
			{
				callback(state);
			}
		}
	}
}
