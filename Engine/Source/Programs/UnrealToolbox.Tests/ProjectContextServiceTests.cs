// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ProjectContextServiceTests
	{
		[Fact]
		public async Task GetSnapshotIsLazyAndCachesSuccessfulDiscovery()
		{
			FakeProvider provider = new FakeProvider("fake", _ => Task.FromResult(CreateProviderContexts("fake", "one")));
			ProjectContextService service = CreateService(provider);

			Assert.Equal(0, provider.DiscoveryCount);
			ProjectContextSnapshot first = await service.GetSnapshotAsync();
			ProjectContextSnapshot second = await service.GetSnapshotAsync();

			Assert.Single(first.Contexts);
			Assert.Same(first, second);
			Assert.Equal(1, provider.DiscoveryCount);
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
			ProjectContextService service = CreateService(provider);

			Task<ProjectContextSnapshot> first = service.RefreshAsync();
			Task<ProjectContextSnapshot> second = service.RefreshAsync();

			await providerStarted.Task.WaitAsync(TimeSpan.FromSeconds(1.0));
			Assert.Equal(1, provider.DiscoveryCount);
			pending.SetResult(CreateProviderContexts("fake", "one"));
			await Task.WhenAll(first, second);
			Assert.Same(first.Result, second.Result);
		}

		[Fact]
		public async Task SnapshotRequestReturnsBeforeSynchronousProviderStartupCompletes()
		{
			using ManualResetEventSlim releaseProvider = new ManualResetEventSlim();
			TaskCompletionSource providerStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			FakeProvider provider = new FakeProvider("fake", _ =>
			{
				providerStarted.TrySetResult();
				releaseProvider.Wait();
				return Task.FromResult(CreateProviderContexts("fake", "one"));
			});
			ProjectContextService service = CreateService(provider);
			TaskCompletionSource<Task<ProjectContextSnapshot>> requestReturned = new TaskCompletionSource<Task<ProjectContextSnapshot>>(TaskCreationOptions.RunContinuationsAsynchronously);
			Task requestCaller = Task.Run(() => requestReturned.TrySetResult(service.GetSnapshotAsync()));

			Task<ProjectContextSnapshot>? snapshotTask = null;
			try
			{
				await providerStarted.Task.WaitAsync(TimeSpan.FromSeconds(1.0));
				snapshotTask = await requestReturned.Task.WaitAsync(TimeSpan.FromSeconds(1.0));
				Assert.False(snapshotTask.IsCompleted);
			}
			finally
			{
				releaseProvider.Set();
				await requestCaller.WaitAsync(TimeSpan.FromSeconds(1.0));
			}

			Assert.Single((await snapshotTask!).Contexts);
		}

		[Fact]
		public async Task SnapshotOrderingUsesStableWorkspaceIdentityWhenDisplayNamesMatch()
		{
			ProjectContext workspaceA = Assert.Single(CreateProviderContexts("fake", "a"));
			ProjectContext workspaceB = Assert.Single(CreateProviderContexts("fake", "b"));
			workspaceA = workspaceA with { Workspace = workspaceA.Workspace with { DisplayName = "Shared" } };
			workspaceB = workspaceB with { Workspace = workspaceB.Workspace with { DisplayName = "Shared" } };
			FakeProvider provider = new FakeProvider("fake", _ => Task.FromResult<IReadOnlyList<ProjectContext>>(new[] { workspaceB, workspaceA }));

			ProjectContextSnapshot snapshot = await CreateService(provider).GetSnapshotAsync();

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
			ProjectContextService service = CreateService(firstProvider, secondProvider);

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
			ProjectContextService service = CreateService(healthy, failing);

			ProjectContextSnapshot snapshot = await service.GetSnapshotAsync();

			ProjectContext context = Assert.Single(snapshot.Contexts);
			Assert.Equal("healthy", context.Id.WorkspaceId.ProviderId);
		}

		[Fact]
		public async Task ProviderCannotReturnContextOwnedByAnotherProvider()
		{
			FakeProvider healthy = new FakeProvider("healthy", _ => Task.FromResult(CreateProviderContexts("healthy", "one")));
			FakeProvider invalid = new FakeProvider("invalid", _ => Task.FromResult(CreateProviderContexts("other", "wrong")));
			ProjectContextService service = CreateService(healthy, invalid);

			ProjectContextSnapshot snapshot = await service.GetSnapshotAsync();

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
			ProjectContextService service = CreateService(healthy, invalid);

			ProjectContextSnapshot snapshot = await service.GetSnapshotAsync();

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
			ProjectContextService service = CreateService(provider);
			using CancellationTokenSource cancellation = new CancellationTokenSource();

			Task<ProjectContextSnapshot> cancelledWait = service.GetSnapshotAsync(cancellation.Token);
			await providerStarted.Task.WaitAsync(TimeSpan.FromSeconds(1.0));
			cancellation.Cancel();
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => cancelledWait);
			Assert.False(providerToken.IsCancellationRequested);

			Task<ProjectContextSnapshot> survivingWait = service.GetSnapshotAsync();
			pending.SetResult(CreateProviderContexts("fake", "one"));
			Assert.Single((await survivingWait).Contexts);
			Assert.Equal(1, provider.DiscoveryCount);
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
			ProjectContextService service = new ProjectContextService(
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
			ProjectContextService service = CreateService(provider);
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
			ProjectContextService service = new ProjectContextService(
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

		static ProjectContextService CreateService(params IProjectContextProvider[] providers)
		{
			return new ProjectContextService(providers, NullLogger<ProjectContextService>.Instance, TimeSpan.FromSeconds(1.0));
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

		sealed class FakeProvider : IProjectContextProvider
		{
			readonly Func<CancellationToken, Task<IReadOnlyList<ProjectContext>>> _discover;

			public string ProviderId { get; }
			public int DiscoveryCount { get; private set; }

			public FakeProvider(string providerId, Func<CancellationToken, Task<IReadOnlyList<ProjectContext>>> discover)
			{
				ProviderId = providerId;
				_discover = discover;
			}

			public Task<IReadOnlyList<ProjectContext>> DiscoverAsync(CancellationToken cancellationToken)
			{
				DiscoveryCount++;
				return _discover(cancellationToken);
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
