// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using DesktopNotifications;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ActionableNotificationTests
	{
		[Theory]
		[InlineData(0)]
		[InlineData(1)]
		[InlineData(2)]
		public async Task EachOfThreeActionsExecutesOnlyItsOwnCallbackOnce(int actionIndex)
		{
			await using ToolboxNotificationManager manager = CreateManager();
			FakeDisplay display = new FakeDisplay();
			TaskCompletionSource<int> selected = new TaskCompletionSource<int>(TaskCreationOptions.RunContinuationsAsynchronously);
			int executions = 0;
			ToolboxNotificationAction[] actions = new ToolboxNotificationAction[3];
			string[] ids = { "default", String.Empty, "opaque-value" };
			for (int index = 0; index < actions.Length; index++)
			{
				int selection = index;
				actions[index] = new ToolboxNotificationAction(ids[index], $"Action {index}", _ =>
				{
					Interlocked.Increment(ref executions);
					selected.TrySetResult(selection);
					return Task.CompletedTask;
				});
			}

			Assert.True(await manager.ShowActionableNotificationAsync("request", "Title", "Body", actions, _ => throw new InvalidOperationException("Unexpected body activation"), display.ShowAsync, display.HideAsync));
			Notification notification = Assert.Single(display.Shown);
			Assert.Equal("Title", notification.Title);
			Assert.Equal("Body", notification.Body);
			Assert.Equal(3, notification.Buttons.Count);
			Assert.Equal($"Action {actionIndex}", notification.Buttons[actionIndex].Item1);
			Assert.DoesNotContain(notification.Buttons[actionIndex].Item2, ids);
			manager.HandleActionableNotificationActivation(notification, notification.Buttons[actionIndex].Item2);
			manager.HandleActionableNotificationActivation(notification, notification.Buttons[actionIndex].Item2);
			manager.HandleActionableNotificationActivation(notification, ToolboxNotificationManager.ActionableOpenActionId);
			Assert.Equal(actionIndex, await selected.Task.WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.Equal(1, executions);
		}

		[Fact]
		public async Task BodyActivationOpensReviewWithoutChoosingAnAction()
		{
			await using ToolboxNotificationManager manager = CreateManager();
			FakeDisplay display = new FakeDisplay();
			TaskCompletionSource opened = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int decisions = 0;
			ToolboxNotificationAction action = new ToolboxNotificationAction("choose", "Choose", _ => { decisions++; return Task.CompletedTask; });
			Assert.True(await manager.ShowActionableNotificationAsync("review", "Title", "Body", new[] { action }, _ => { opened.TrySetResult(); return Task.CompletedTask; }, display.ShowAsync));
			Notification notification = Assert.Single(display.Shown);
			manager.HandleActionableNotificationActivation(notification, ToolboxNotificationManager.ActionableOpenActionId);
			manager.HandleActionableNotificationActivation(notification, notification.Buttons[0].Item2);
			await opened.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(0, decisions);
		}

		[Theory]
		[InlineData(null)]
		[InlineData("")]
		[InlineData("unknown")]
		public async Task UnknownActionDoesNotConsumeThePendingCallback(string? actionId)
		{
			await using ToolboxNotificationManager manager = CreateManager();
			FakeDisplay display = new FakeDisplay();
			TaskCompletionSource completed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ToolboxNotificationAction action = SignalAction(completed);
			Assert.True(await manager.ShowActionableNotificationAsync("request", "Title", "Body", new[] { action }, NoOpAsync, display.ShowAsync));
			Notification notification = Assert.Single(display.Shown);
			manager.HandleActionableNotificationActivation(new Notification(), notification.Buttons[0].Item2);
			manager.HandleActionableNotificationActivation(notification, actionId);
			Assert.False(completed.Task.IsCompleted);
			manager.HandleActionableNotificationActivation(notification, notification.Buttons[0].Item2);
			await completed.Task.WaitAsync(TimeSpan.FromSeconds(10));
		}

		[Fact]
		public async Task ExpirationPreventsActionsAndBodyReview()
		{
			ToolboxNotificationManager manager = CreateManager();
			FakeDisplay display = new FakeDisplay();
			FakeClock clock = new FakeClock();
			int executions = 0;
			Task CallbackAsync(CancellationToken _) { executions++; return Task.CompletedTask; }
			ToolboxNotificationAction action = new ToolboxNotificationAction("choose", "Choose", CallbackAsync);
			DateTimeOffset expiration = clock.GetUtcNow() + TimeSpan.FromMinutes(1);
			Assert.True(await manager.ShowActionableNotificationAsync("request", "Title", "Body", new[] { action }, CallbackAsync, display.ShowAsync, display.HideAsync, expiration, clock));
			Assert.Equal(expiration, Assert.Single(display.Expirations));
			clock.UtcNow = expiration;
			Notification notification = Assert.Single(display.Shown);
			manager.HandleActionableNotificationActivation(notification, notification.Buttons[0].Item2);
			manager.HandleActionableNotificationActivation(notification, ToolboxNotificationManager.ActionableOpenActionId);
			Assert.False(await manager.ShowActionableNotificationAsync("expired", "Title", "Body", new[] { action }, CallbackAsync, display.ShowAsync, expiresAtUtc: expiration, timeProvider: clock));
			await manager.DisposeAsync();
			Assert.Equal(0, executions);
			Assert.Contains(notification, display.Hidden);
		}

		[Fact]
		public async Task ReplacementInvalidatesOldCallbacksAndKeepsTheNewRegistration()
		{
			ToolboxNotificationManager manager = CreateManager();
			FakeDisplay display = new FakeDisplay();
			TaskCompletionSource oldCompleted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource newCompleted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Assert.True(await manager.ShowActionableNotificationAsync("same-key", "Title", "Body", new[] { SignalAction(oldCompleted) }, NoOpAsync, display.ShowAsync, display.HideAsync));
			Assert.True(await manager.ShowActionableNotificationAsync("same-key", "Title", "Body", new[] { SignalAction(newCompleted) }, NoOpAsync, display.ShowAsync, display.HideAsync));
			Assert.Equal(2, display.Shown.Count);
			Notification previous = display.Shown[0];
			Notification current = display.Shown[1];
			manager.HandleActionableNotificationActivation(previous, previous.Buttons[0].Item2);
			manager.HandleActionableNotificationActivation(current, current.Buttons[0].Item2);
			await newCompleted.Task.WaitAsync(TimeSpan.FromSeconds(10));
			await manager.DisposeAsync();
			Assert.False(oldCompleted.Task.IsCompleted);
			Assert.Contains(previous, display.Hidden);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task InvalidationAndDismissalNeverChooseAnAction(bool dismissed)
		{
			ToolboxNotificationManager manager = CreateManager();
			FakeDisplay display = new FakeDisplay();
			TaskCompletionSource completed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Assert.True(await manager.ShowActionableNotificationAsync("request", "Title", "Body", new[] { SignalAction(completed) }, _ => { completed.TrySetResult(); return Task.CompletedTask; }, display.ShowAsync, display.HideAsync));
			Notification notification = Assert.Single(display.Shown);
			if (dismissed)
			{
				manager.HandleActionableNotificationDismissal(notification);
			}
			else
			{
				manager.InvalidateActionableNotification("request");
			}
			manager.HandleActionableNotificationActivation(notification, notification.Buttons[0].Item2);
			manager.HandleActionableNotificationActivation(notification, ToolboxNotificationManager.ActionableOpenActionId);
			await manager.DisposeAsync();
			Assert.False(completed.Task.IsCompleted);
			Assert.Equal(dismissed ? 0 : 1, display.Hidden.Count);
		}

		[Fact]
		public async Task FailedDisplayRemovesCallbacksAndAllowsRetry()
		{
			await using ToolboxNotificationManager manager = CreateManager();
			FakeDisplay display = new FakeDisplay { Failure = new IOException("Unavailable") };
			TaskCompletionSource completed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ToolboxNotificationAction[] actions = { SignalAction(completed) };
			Assert.False(await manager.ShowActionableNotificationAsync("request", "Title", "Body", actions, NoOpAsync, display.ShowAsync));
			Notification failed = Assert.Single(display.Shown);
			manager.HandleActionableNotificationActivation(failed, failed.Buttons[0].Item2);
			Assert.False(completed.Task.IsCompleted);
			display.Failure = null;
			Assert.True(await manager.ShowActionableNotificationAsync("request", "Title", "Body", actions, NoOpAsync, display.ShowAsync));
			Notification retry = display.Shown[1];
			manager.HandleActionableNotificationActivation(retry, retry.Buttons[0].Item2);
			await completed.Task.WaitAsync(TimeSpan.FromSeconds(10));
		}

		[Fact]
		public async Task CallerCancellationInvalidatesActions()
		{
			ToolboxNotificationManager manager = CreateManager();
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			FakeDisplay display = new FakeDisplay();
			TaskCompletionSource completed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Assert.True(await manager.ShowActionableNotificationAsync("request", "Title", "Body", new[] { SignalAction(completed) }, NoOpAsync, display.ShowAsync, display.HideAsync, cancellationToken: cancellation.Token));
			cancellation.Cancel();
			Notification notification = Assert.Single(display.Shown);
			manager.HandleActionableNotificationActivation(notification, notification.Buttons[0].Item2);
			await manager.DisposeAsync();
			Assert.False(completed.Task.IsCompleted);
			Assert.Contains(notification, display.Hidden);
		}

		[Fact]
		public async Task ShutdownCancelsAndAwaitsInFlightCallbacks()
		{
			ToolboxNotificationManager manager = CreateManager();
			FakeDisplay display = new FakeDisplay();
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource canceled = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource finish = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ToolboxNotificationAction action = new ToolboxNotificationAction("choose", "Choose", async token =>
			{
				using CancellationTokenRegistration registration = token.Register(() => canceled.TrySetResult());
				started.TrySetResult();
				await finish.Task;
				token.ThrowIfCancellationRequested();
			});
			Assert.True(await manager.ShowActionableNotificationAsync("request", "Title", "Body", new[] { action }, NoOpAsync, display.ShowAsync, display.HideAsync));
			Notification notification = Assert.Single(display.Shown);
			manager.HandleActionableNotificationActivation(notification, notification.Buttons[0].Item2);
			await started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Task shutdown = manager.DisposeAsync().AsTask();
			await canceled.Task.WaitAsync(TimeSpan.FromSeconds(10));
			await display.HideCompleted.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.False(shutdown.IsCompleted);
			Assert.False(await manager.ShowActionableNotificationAsync("new", "Title", "Body", new[] { action }, NoOpAsync, display.ShowAsync));
			finish.SetResult();
			await shutdown.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Contains(notification, display.Hidden);
		}

		[Fact]
		public async Task InvalidationCompletesWhileACallbackWaitsForAnApplicationLock()
		{
			await using ToolboxNotificationManager manager = CreateManager();
			FakeDisplay display = new FakeDisplay();
			object applicationLock = new object();
			TaskCompletionSource applicationLockHeld = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource callbackStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource invalidated = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<bool> callbackAcquiredLock = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			ToolboxNotificationAction action = new ToolboxNotificationAction("choose", "Choose", _ =>
			{
				callbackStarted.TrySetResult();
				bool acquired = Monitor.TryEnter(applicationLock, TimeSpan.FromSeconds(5));
				try
				{
					callbackAcquiredLock.TrySetResult(acquired);
					return Task.CompletedTask;
				}
				finally
				{
					if (acquired)
					{
						Monitor.Exit(applicationLock);
					}
				}
			});
			Assert.True(await manager.ShowActionableNotificationAsync("request", "Title", "Body", new[] { action }, NoOpAsync, display.ShowAsync));
			Thread applicationThread = new Thread(() =>
			{
				try
				{
					lock (applicationLock)
					{
						applicationLockHeld.TrySetResult();
						callbackStarted.Task.WaitAsync(TimeSpan.FromSeconds(10)).GetAwaiter().GetResult();
						manager.InvalidateActionableNotification("request");
						invalidated.TrySetResult();
					}
				}
				catch (Exception exception)
				{
					invalidated.TrySetException(exception);
				}
			}) { IsBackground = true };
			applicationThread.Start();
			try
			{
				await applicationLockHeld.Task.WaitAsync(TimeSpan.FromSeconds(10));
				Notification notification = Assert.Single(display.Shown);
				manager.HandleActionableNotificationActivation(notification, notification.Buttons[0].Item2);
				await invalidated.Task.WaitAsync(TimeSpan.FromSeconds(10));
				Assert.True(await callbackAcquiredLock.Task.WaitAsync(TimeSpan.FromSeconds(10)), "The callback could not acquire the application lock while invalidation waited for the notification lock.");
			}
			finally
			{
				Assert.True(applicationThread.Join(TimeSpan.FromSeconds(10)));
			}
		}

		[Fact]
		public async Task ShutdownWaitsForDisplayBeforeHidingItsNotification()
		{
			ToolboxNotificationManager manager = CreateManager();
			FakeDisplay display = new FakeDisplay();
			TaskCompletionSource finishDisplay = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			display.DisplayCompletion = finishDisplay.Task;
			Task<bool> shown = manager.ShowActionableNotificationAsync("request", "Title", "Body", Array.Empty<ToolboxNotificationAction>(), NoOpAsync, display.ShowAsync, display.HideAsync);
			Task shutdown = manager.DisposeAsync().AsTask();
			Assert.False(shutdown.IsCompleted);
			Assert.Empty(display.Hidden);
			finishDisplay.SetResult();
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => shown);
			await shutdown.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Contains(Assert.Single(display.Shown), display.Hidden);
		}

		[Fact]
		public async Task CallbackFailureIsObservedWithoutLoggingNotificationContent()
		{
			RecordingLogger logger = new RecordingLogger();
			ToolboxNotificationManager manager = new ToolboxNotificationManager(logger);
			FakeDisplay display = new FakeDisplay();
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ToolboxNotificationAction action = new ToolboxNotificationAction("private-id", "Choose", _ =>
			{
				started.TrySetResult();
				throw new IOException("Callback failed");
			});
			Assert.True(await manager.ShowActionableNotificationAsync("private-key", "private-title", "private-body", new[] { action }, NoOpAsync, display.ShowAsync));
			Notification notification = Assert.Single(display.Shown);
			manager.HandleActionableNotificationActivation(notification, notification.Buttons[0].Item2);
			await started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			await manager.DisposeAsync();
			Assert.Contains(logger.Entries, entry => entry.Exception is IOException);
			Assert.All(logger.Entries, entry =>
			{
				Assert.DoesNotContain("private-", entry.Message);
			});
		}

		[Fact]
		public async Task MissingPlatformManagerDoesNotDisplayAnActionableNotification()
		{
			await using ToolboxNotificationManager manager = CreateManager();
			Assert.False(await manager.ShowActionableNotificationAsync("request", "Title", "Body", Array.Empty<ToolboxNotificationAction>(), NoOpAsync));
		}

		static ToolboxNotificationManager CreateManager() => new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
		static Task NoOpAsync(CancellationToken _) => Task.CompletedTask;
		static ToolboxNotificationAction SignalAction(TaskCompletionSource completion) => new ToolboxNotificationAction("choose", "Choose", _ => { completion.TrySetResult(); return Task.CompletedTask; });

		sealed class FakeDisplay
		{
			public List<Notification> Shown { get; } = new List<Notification>();
			public List<DateTimeOffset?> Expirations { get; } = new List<DateTimeOffset?>();
			public ConcurrentBag<Notification> Hidden { get; } = new ConcurrentBag<Notification>();
			public TaskCompletionSource HideCompleted { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public Exception? Failure { get; set; }
			public Task DisplayCompletion { get; set; } = Task.CompletedTask;
			public Task ShowAsync(Notification notification, DateTimeOffset? expiration)
			{
				Shown.Add(notification);
				Expirations.Add(expiration);
				if (Failure != null)
				{
					throw Failure;
				}
				return DisplayCompletion;
			}
			public Task HideAsync(Notification notification)
			{
				Hidden.Add(notification);
				HideCompleted.TrySetResult();
				return Task.CompletedTask;
			}
		}

		sealed class FakeClock : TimeProvider
		{
			public DateTimeOffset UtcNow { get; set; } = new DateTimeOffset(2026, 10, 27, 12, 0, 0, TimeSpan.Zero);
			public override DateTimeOffset GetUtcNow() => UtcNow;
		}

		sealed class RecordingLogger : ILogger<ToolboxNotificationManager>
		{
			public ConcurrentQueue<(string Message, Exception? Exception)> Entries { get; } = new ConcurrentQueue<(string Message, Exception? Exception)>();
			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => true;
			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter) => Entries.Enqueue((formatter(state, exception), exception));
		}
	}
}
