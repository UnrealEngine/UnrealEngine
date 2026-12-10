// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Security.Authentication;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection("Sentry")]
	public class ToolCatalogRefreshStateTests : IDisposable
	{
		readonly SynchronizationContext? _previousContext = SynchronizationContext.Current;
		readonly DirectoryReference _root = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ToolCatalogRefreshStateTests), Guid.NewGuid().ToString("N")));

		public ToolCatalogRefreshStateTests()
		{
			SynchronizationContext.SetSynchronizationContext(null);
		}

		public void Dispose()
		{
			SynchronizationContext.SetSynchronizationContext(_previousContext);
			if (DirectoryReference.Exists(_root))
			{
				Directory.Delete(_root.FullName, recursive: true);
			}
		}

		ToolCatalog CreateCatalog(params IToolMarketplace[] marketplaces) => CreateCatalog(null, marketplaces);

		ToolCatalog CreateCatalog(CatalogStateWriter? stateWriter, params IToolMarketplace[] marketplaces)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("refresh-state-test");
			return new ToolCatalog(marketplaces, NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"),
				NullToolLaunchSettingsService.Instance, null, null,
				FileReference.Combine(_root, "Tools.json"), DirectoryReference.Combine(_root, "Tools"),
				stateWriter: stateWriter ?? ((_, _, _) => Task.CompletedTask));
		}

		sealed class TestMarketplace : IToolMarketplace, IToolMarketplaceRefreshState
		{
			int _pollCount;
			public bool IsConfigured { get; set; } = true;
			public ToolCatalogRefreshResult LastRefreshResult { get; set; } = ToolCatalogRefreshResult.Success;
			public bool LastRefreshWasAuthoritative => LastRefreshResult == ToolCatalogRefreshResult.Success;
			public int PollCount => Volatile.Read(ref _pollCount);
			public Func<int, CancellationToken, Task<IReadOnlyList<MarketplaceTool>>> Poll { get; set; } = (_, _) => Task.FromResult<IReadOnlyList<MarketplaceTool>>(Array.Empty<MarketplaceTool>());
			public event Action? OnStateChanged;
			public void RaiseStateChanged() => OnStateChanged?.Invoke();
			public Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
				=> Poll(Interlocked.Increment(ref _pollCount), cancellationToken);
		}

		sealed class SignInTestMarketplace(string name) : IToolMarketplace, IToolMarketplaceRefreshState, IToolMarketplaceSignIn
		{
			public int SignInCount { get; private set; }
			public bool IsConfigured => true;
			public bool LastRefreshWasAuthoritative => false;
			public ToolCatalogRefreshResult LastRefreshResult => ToolCatalogRefreshResult.AuthenticationRequired;
			public string SignInName => name;
			public bool IsSignInRequired => true;
			public event Action? OnStateChanged { add { } remove { } }
			public Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
				=> Task.FromResult<IReadOnlyList<MarketplaceTool>>(Array.Empty<MarketplaceTool>());
			public Task SignInAsync(CancellationToken cancellationToken)
			{
				SignInCount++;
				return Task.CompletedTask;
			}
		}

		[Fact]
		public async Task SourcesWaitingForSignInArePublishedWithTheResult()
		{
			SignInTestMarketplace source = new SignInTestMarketplace("Example Tools");
			await using ToolCatalog catalog = CreateCatalog(source, new TestMarketplace());
			Task<ToolCatalogRefreshResult> check = catalog.RequestUpdateAsync(CancellationToken.None);
			catalog.Start();

			Assert.Equal(ToolCatalogRefreshResult.AuthenticationRequired, await check.WaitAsync(TimeSpan.FromSeconds(10)));
			ToolSourceSignIn signIn = Assert.Single(catalog.RefreshState.SignInRequired ?? Array.Empty<ToolSourceSignIn>());
			Assert.Equal("Example Tools", signIn.Name);

			await signIn.SignInAsync(CancellationToken.None);
			Assert.Equal(1, source.SignInCount);
		}

		sealed class QueuedSynchronizationContext : SynchronizationContext
		{
			readonly Channel<(SendOrPostCallback Callback, object? State)> _callbacks = Channel.CreateUnbounded<(SendOrPostCallback, object?)>();

			public override void Post(SendOrPostCallback d, object? state) => _callbacks.Writer.TryWrite((d, state));

			public async Task RunUntilAsync(Func<bool> completed)
			{
				while (!completed())
				{
					(SendOrPostCallback callback, object? state) = await _callbacks.Reader.ReadAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(10)).ConfigureAwait(false);
					SynchronizationContext? previous = Current;
					SetSynchronizationContext(this);
					try
					{
						callback(state);
					}
					finally
					{
						SetSynchronizationContext(previous);
					}
				}
			}
		}

		static TaskCompletionSource NewSignal() => new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		static TaskCompletionSource<IReadOnlyList<MarketplaceTool>> NewPoll()
			=> new TaskCompletionSource<IReadOnlyList<MarketplaceTool>>(TaskCreationOptions.RunContinuationsAsynchronously);

		static async Task WaitForStateAsync(IToolCatalogRefreshState source, Func<ToolCatalogRefreshState, bool> matches)
		{
			TaskCompletionSource completion = NewSignal();
			void Observe()
			{
				if (matches(source.RefreshState))
				{
					completion.TrySetResult();
				}
			}
			source.OnRefreshStateChanged += Observe;
			try
			{
				Observe();
				await completion.Task.WaitAsync(TimeSpan.FromSeconds(10));
			}
			finally
			{
				source.OnRefreshStateChanged -= Observe;
			}
		}

		[Fact]
		public async Task StartPublishesActivitySynchronouslyAndSuccessfulEmptyCompletion()
		{
			TaskCompletionSource started = NewSignal();
			TaskCompletionSource completed = NewSignal();
			TaskCompletionSource<IReadOnlyList<MarketplaceTool>> poll = NewPoll();
			TestMarketplace marketplace = new TestMarketplace
			{
				Poll = (_, token) =>
				{
					started.TrySetResult();
					return poll.Task.WaitAsync(token);
				},
			};
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			IToolCatalogRefreshState source = catalog;
			ConcurrentQueue<ToolCatalogRefreshState> observed = new ConcurrentQueue<ToolCatalogRefreshState>();
			source.OnRefreshStateChanged += () =>
			{
				ToolCatalogRefreshState state = source.RefreshState;
				observed.Enqueue(state);
				if (!state.IsRefreshing)
				{
					completed.TrySetResult();
				}
			};

			Assert.Equal(new ToolCatalogRefreshState(false), source.RefreshState);
			catalog.Start();
			Assert.Equal(new ToolCatalogRefreshState(true), Assert.Single(observed));
			Assert.True(source.RefreshState.IsRefreshing);
			await started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			poll.SetResult(Array.Empty<MarketplaceTool>());
			await completed.Task.WaitAsync(TimeSpan.FromSeconds(10));

			Assert.Equal(new ToolCatalogRefreshState(false, ToolCatalogRefreshResult.Success), source.RefreshState);
			Assert.Equal(2, observed.Count);
			Assert.Empty(((IToolCatalog)catalog).Items);
			Assert.True(catalog.InitialRefreshCompletedTask.IsCompletedSuccessfully);
		}

		[Theory]
		[InlineData(ToolCatalogRefreshResult.Success)]
		[InlineData(ToolCatalogRefreshResult.Failed)]
		[InlineData(ToolCatalogRefreshResult.AuthenticationRequired)]
		[InlineData(ToolCatalogRefreshResult.Unavailable)]
		public async Task UnchangedInventoryStillPublishesTheAggregateSourceOutcome(ToolCatalogRefreshResult expected)
		{
			TestMarketplace marketplace = new TestMarketplace
			{
				IsConfigured = expected != ToolCatalogRefreshResult.Unavailable,
				LastRefreshResult = expected,
			};
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			Task<ToolCatalogRefreshResult> check = catalog.RequestUpdateAsync(CancellationToken.None);
			catalog.Start();

			Assert.Equal(expected, await check.WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.Equal(new ToolCatalogRefreshState(false, expected), catalog.RefreshState);
			Assert.Empty(((IToolCatalog)catalog).Items);
			Assert.Equal(expected == ToolCatalogRefreshResult.Unavailable ? 0 : 1, marketplace.PollCount);
		}

		[Theory]
		[InlineData(false, ToolCatalogRefreshResult.Failed)]
		[InlineData(true, ToolCatalogRefreshResult.AuthenticationRequired)]
		public async Task SourceExceptionsPublishFailureOrAuthenticationInsteadOfSuccess(bool authenticationRequired, ToolCatalogRefreshResult expected)
		{
			TestMarketplace failed = new TestMarketplace
			{
				Poll = (_, _) => throw new HttpRequestException("Unavailable", null, HttpStatusCode.ServiceUnavailable),
			};
			TestMarketplace other = new TestMarketplace
			{
				Poll = (_, _) => Task.FromException<IReadOnlyList<MarketplaceTool>>(authenticationRequired
					? new InvalidCredentialException("Authentication required.") : new IOException("Source failed.")),
			};
			await using ToolCatalog catalog = CreateCatalog(failed, other);
			Task<ToolCatalogRefreshResult> check = catalog.RequestUpdateAsync(CancellationToken.None);
			catalog.Start();

			Assert.Equal(expected, await check.WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.Equal(new ToolCatalogRefreshState(false, expected), catalog.RefreshState);
			Assert.True(catalog.InitialRefreshCompletedTask.IsCompletedSuccessfully);
		}

		[Fact]
		public async Task AutomaticSourceChangePublishesAnotherActivityAndUnchangedCompletion()
		{
			TaskCompletionSource started = NewSignal();
			TaskCompletionSource<IReadOnlyList<MarketplaceTool>> poll = NewPoll();
			TestMarketplace marketplace = new TestMarketplace
			{
				Poll = (count, token) =>
				{
					if (count == 1)
					{
						return Task.FromResult<IReadOnlyList<MarketplaceTool>>(Array.Empty<MarketplaceTool>());
					}
					started.TrySetResult();
					return poll.Task.WaitAsync(token);
				},
			};
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			catalog.Start();
			await WaitForStateAsync(catalog, state => !state.IsRefreshing && state.Result == ToolCatalogRefreshResult.Success);

			marketplace.RaiseStateChanged();
			await started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(new ToolCatalogRefreshState(true, ToolCatalogRefreshResult.Success), catalog.RefreshState);
			poll.SetResult(Array.Empty<MarketplaceTool>());
			await WaitForStateAsync(catalog, state => !state.IsRefreshing && state.Result == ToolCatalogRefreshResult.Success);
			Assert.False(catalog.RefreshState.IsCancelled);
			Assert.Equal(2, marketplace.PollCount);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task SupersededCompletionOrFailureCannotPublishIdleBeforeItsReplacement(bool failSupersededSave)
		{
			int supersedeNextSave = 0;
			TaskCompletionSource initialCompleted = NewSignal();
			TaskCompletionSource replacementStarted = NewSignal();
			TaskCompletionSource<IReadOnlyList<MarketplaceTool>> replacement = NewPoll();
			TestMarketplace marketplace = new TestMarketplace
			{
				Poll = (count, token) =>
				{
					if (count <= 2)
					{
						return Task.FromResult<IReadOnlyList<MarketplaceTool>>(Array.Empty<MarketplaceTool>());
					}
					replacementStarted.TrySetResult();
					return replacement.Task.WaitAsync(token);
				},
			};
			ToolCatalog? sharedCatalog = null;
			await using ToolCatalog catalog = CreateCatalog((_, _, _) =>
			{
				if (Interlocked.Exchange(ref supersedeNextSave, 0) != 0)
				{
					(sharedCatalog ?? throw new InvalidOperationException("The catalog has not been assigned.")).RequestUpdate();
					if (failSupersededSave)
					{
						throw new IOException("Superseded refresh could not save.");
					}
				}
				return Task.CompletedTask;
			}, marketplace);
			sharedCatalog = catalog;
			ConcurrentQueue<ToolCatalogRefreshState> observed = new ConcurrentQueue<ToolCatalogRefreshState>();
			catalog.OnRefreshStateChanged += () =>
			{
				ToolCatalogRefreshState state = catalog.RefreshState;
				observed.Enqueue(state);
				if (!state.IsRefreshing)
				{
					initialCompleted.TrySetResult();
				}
			};
			catalog.Start();
			await initialCompleted.Task.WaitAsync(TimeSpan.FromSeconds(10));
			observed.Clear();
			Interlocked.Exchange(ref supersedeNextSave, 1);
			Task<ToolCatalogRefreshResult> check = catalog.RequestUpdateAsync(CancellationToken.None);
			await replacementStarted.Task.WaitAsync(TimeSpan.FromSeconds(10));

			Assert.True(catalog.RefreshState.IsRefreshing);
			Assert.False(check.IsCompleted);
			Assert.NotEmpty(observed);
			Assert.All(observed, state => Assert.True(state.IsRefreshing));
			replacement.SetResult(Array.Empty<MarketplaceTool>());
			Assert.Equal(ToolCatalogRefreshResult.Success, await check.WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.Equal(new ToolCatalogRefreshState(false, ToolCatalogRefreshResult.Success), catalog.RefreshState);
		}

		[Fact]
		public async Task CancellingOneWaiterDoesNotCancelSharedActivityOrAnotherWaiter()
		{
			TaskCompletionSource started = NewSignal();
			TaskCompletionSource<IReadOnlyList<MarketplaceTool>> poll = NewPoll();
			CancellationToken sharedToken = default;
			TestMarketplace marketplace = new TestMarketplace
			{
				Poll = (_, token) =>
				{
					sharedToken = token;
					started.TrySetResult();
					return poll.Task.WaitAsync(token);
				},
			};
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			using CancellationTokenSource caller = new CancellationTokenSource();
			Task<ToolCatalogRefreshResult> first = catalog.RequestUpdateAsync(caller.Token);
			Task<ToolCatalogRefreshResult> second = catalog.RequestUpdateAsync(CancellationToken.None);
			catalog.Start();
			await started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			await caller.CancelAsync();
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => first.WaitAsync(TimeSpan.FromSeconds(10)));

			Assert.True(catalog.RefreshState.IsRefreshing);
			Assert.False(catalog.RefreshState.IsCancelled);
			Assert.False(sharedToken.IsCancellationRequested);
			Assert.False(second.IsCompleted);
			poll.SetResult(Array.Empty<MarketplaceTool>());
			Assert.Equal(ToolCatalogRefreshResult.Success, await second.WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.Equal(new ToolCatalogRefreshState(false, ToolCatalogRefreshResult.Success), catalog.RefreshState);
			Assert.Equal(1, marketplace.PollCount);
		}

		[Fact]
		public async Task NonSupersededCancellationEndsActivityWithoutInventingSuccess()
		{
			int writes = 0;
			await using ToolCatalog catalog = CreateCatalog((_, _, _) =>
			{
				if (Interlocked.Increment(ref writes) == 1)
				{
					throw new OperationCanceledException();
				}
				return Task.CompletedTask;
			}, new TestMarketplace());
			Task<ToolCatalogRefreshResult> check = catalog.RequestUpdateAsync(CancellationToken.None);
			catalog.Start();

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => check.WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.Equal(new ToolCatalogRefreshState(false, IsCancelled: true), catalog.RefreshState);
			Assert.True(catalog.InitialRefreshCompletedTask.IsCompletedSuccessfully);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ShutdownFinalizesActivityWhetherOrNotThePollHasStarted(bool waitForPoll)
		{
			TaskCompletionSource started = NewSignal();
			TaskCompletionSource<IReadOnlyList<MarketplaceTool>> poll = NewPoll();
			TestMarketplace marketplace = new TestMarketplace
			{
				Poll = (_, token) =>
				{
					started.TrySetResult();
					return poll.Task.WaitAsync(token);
				},
			};
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			catalog.Start();
			if (waitForPoll)
			{
				await started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			}
			await catalog.StopAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));

			Assert.Equal(new ToolCatalogRefreshState(false, IsCancelled: true), catalog.RefreshState);
		}

		[Fact]
		public async Task IdleShutdownPreservesTheLastCompletedOutcome()
		{
			await using ToolCatalog catalog = CreateCatalog(new TestMarketplace());
			catalog.Start();
			await WaitForStateAsync(catalog, state => !state.IsRefreshing && state.Result == ToolCatalogRefreshResult.Success);
			await catalog.StopAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));

			Assert.Equal(new ToolCatalogRefreshState(false, ToolCatalogRefreshResult.Success), catalog.RefreshState);
		}

		[Fact]
		public async Task ActivityAndUnchangedCompletionNotificationsUseTheCapturedContext()
		{
			QueuedSynchronizationContext context = new QueuedSynchronizationContext();
			TaskCompletionSource started = NewSignal();
			TaskCompletionSource<IReadOnlyList<MarketplaceTool>> poll = NewPoll();
			TestMarketplace marketplace = new TestMarketplace
			{
				Poll = (_, token) =>
				{
					started.TrySetResult();
					return poll.Task.WaitAsync(token);
				},
			};
			ToolCatalog catalog;
			SynchronizationContext.SetSynchronizationContext(context);
			try
			{
				catalog = CreateCatalog(marketplace);
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(null);
			}
			await using (catalog)
			{
				ConcurrentQueue<(ToolCatalogRefreshState State, SynchronizationContext? Context)> observed = new ConcurrentQueue<(ToolCatalogRefreshState, SynchronizationContext?)>();
				catalog.OnRefreshStateChanged += () => observed.Enqueue((catalog.RefreshState, SynchronizationContext.Current));
				Task<ToolCatalogRefreshResult> check = catalog.RequestUpdateAsync(CancellationToken.None);
				catalog.Start();
				await started.Task.WaitAsync(TimeSpan.FromSeconds(10));
				Assert.True(catalog.RefreshState.IsRefreshing);
				Assert.Empty(observed);
				await context.RunUntilAsync(() => observed.Count > 0);
				Assert.True(Assert.Single(observed).State.IsRefreshing);

				poll.SetResult(Array.Empty<MarketplaceTool>());
				Assert.Equal(ToolCatalogRefreshResult.Success, await check.WaitAsync(TimeSpan.FromSeconds(10)));
				await context.RunUntilAsync(() => observed.Count > 1);
				Assert.Collection(observed,
					observation => Assert.True(observation.State.IsRefreshing),
					observation => Assert.Equal(new ToolCatalogRefreshState(false, ToolCatalogRefreshResult.Success), observation.State));
				Assert.All(observed, observation => Assert.Same(context, observation.Context));
			}
		}
	}
}
