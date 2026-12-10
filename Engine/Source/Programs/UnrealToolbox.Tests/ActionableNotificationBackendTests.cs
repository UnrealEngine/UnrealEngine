// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using DesktopNotifications;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ActionableNotificationBackendTests
	{
		[Theory]
		[InlineData(0)]
		[InlineData(1)]
		[InlineData(2)]
		[InlineData(3)]
		public async Task EveryButtonAndBodyRemainRoutedAfterTheBannerTimesOut(int selection)
		{
			await using Fixture fixture = new Fixture();
			TaskCompletionSource<int> selected = Gate<int>();
			int executions = 0;
			ToolboxNotificationAction[] actions = Enumerable.Range(0, 3).Select(index => new ToolboxNotificationAction($"action-{index}", $"Choose {index}", _ =>
			{
				Interlocked.Increment(ref executions);
				selected.TrySetResult(index);
				return Task.CompletedTask;
			})).ToArray();
			Assert.True(await fixture.ShowAsync("private-request-key", actions, _ =>
			{
				Interlocked.Increment(ref executions);
				selected.TrySetResult(3);
				return Task.CompletedTask;
			}));
			ActionableToast toast = Assert.Single(fixture.Platform.Shown);
			Assert.InRange(toast.Tag.Length, 1, 16);
			Assert.InRange(toast.Group.Length, 1, 16);
			Assert.DoesNotContain("private-request-key", toast.Tag + toast.Group + toast.BodyArgument);
			Assert.Equal(new[] { "Choose 0", "Choose 1", "Choose 2" }, toast.Actions.Select(action => action.Label));
			fixture.Platform.Dismiss(toast, ActionableToastDismissalReason.TimedOut);
			Assert.Empty(fixture.Platform.Removed);
			string argument = selection == 3 ? toast.BodyArgument : toast.Actions[selection].Argument;
			fixture.Platform.Activate(argument);
			fixture.Platform.Activate(argument);
			Assert.Equal(selection, await selected.Task.WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.Equal(1, executions);
		}

		[Fact]
		public async Task InvalidationRemovesOnlyItsOwnHistoryEntryAndDisablesAllItsRoutes()
		{
			await using Fixture fixture = new Fixture();
			fixture.Platform.History.Add(("generic-notice", "unrelated-group"));
			TaskCompletionSource stale = Gate();
			TaskCompletionSource current = Gate();
			Assert.True(await fixture.ShowAsync("one", new[] { SignalAction(stale) }, _ => { stale.TrySetResult(); return Task.CompletedTask; }));
			Assert.True(await fixture.ShowAsync("two", new[] { SignalAction(current) }, NoOpAsync));
			ActionableToast first = fixture.Platform.Shown[0];
			ActionableToast second = fixture.Platform.Shown[1];
			Assert.NotEqual(first.Tag, second.Tag);
			fixture.Platform.Dismiss(first, ActionableToastDismissalReason.TimedOut);
			fixture.Manager.InvalidateActionableNotification("one");
			await fixture.Platform.RemovalCompleted.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Same(first, Assert.Single(fixture.Platform.Removed));
			Assert.DoesNotContain((first.Tag, first.Group), fixture.Platform.History);
			Assert.Contains((second.Tag, second.Group), fixture.Platform.History);
			Assert.Contains(("generic-notice", "unrelated-group"), fixture.Platform.History);
			fixture.Platform.Activate(first.Actions[0].Argument);
			fixture.Platform.Activate(first.BodyArgument);
			Assert.False(stale.Task.IsCompleted);
			fixture.Platform.Activate(second.Actions[0].Argument);
			await current.Task.WaitAsync(TimeSpan.FromSeconds(10));
		}

		[Theory]
		[InlineData(0)]
		[InlineData(1)]
		[InlineData(2)]
		public async Task NativeDismissalDoesNotDecideOrRetireAnOwnerControlledNotice(int nativeReason)
		{
			await using Fixture fixture = new Fixture();
			TaskCompletionSource completed = Gate();
			Assert.True(await fixture.ShowAsync("request", new[] { SignalAction(completed) }, NoOpAsync));
			ActionableToast toast = Assert.Single(fixture.Platform.Shown);
			fixture.Platform.Dismiss(toast, (ActionableToastDismissalReason)nativeReason);
			Assert.False(completed.Task.IsCompleted);
			Assert.Empty(fixture.Platform.Removed);
			fixture.Platform.Activate(toast.Actions[0].Argument);
			await completed.Task.WaitAsync(TimeSpan.FromSeconds(10));
		}

		[Fact]
		public async Task NativeFailureRemovesRoutingWithoutChoosingAnAction()
		{
			await using Fixture fixture = new Fixture();
			TaskCompletionSource completed = Gate();
			Assert.True(await fixture.ShowAsync("request", new[] { SignalAction(completed) }, _ => { completed.TrySetResult(); return Task.CompletedTask; }));
			ActionableToast toast = Assert.Single(fixture.Platform.Shown);
			fixture.Platform.Fail(toast);
			fixture.Platform.Activate(toast.Actions[0].Argument);
			fixture.Platform.Activate(toast.BodyArgument);
			await fixture.DisposeAsync();
			Assert.False(completed.Task.IsCompleted);
			Assert.Same(toast, Assert.Single(fixture.Platform.Removed));
		}

		[Fact]
		public async Task FailedShowCleansNativeHistoryAndCannotExecuteALateActivation()
		{
			await using Fixture fixture = new Fixture();
			fixture.Platform.FailShow = true;
			TaskCompletionSource completed = Gate();
			Assert.False(await fixture.ShowAsync("request", new[] { SignalAction(completed) }, NoOpAsync));
			ActionableToast toast = Assert.Single(fixture.Platform.Shown);
			fixture.Platform.Activate(toast.Actions[0].Argument);
			await fixture.DisposeAsync();
			Assert.False(completed.Task.IsCompleted);
			Assert.Empty(fixture.Platform.History);
			Assert.Same(toast, Assert.Single(fixture.Platform.Removed));
		}

		[Fact]
		public async Task ExpirationStillPreventsActionCenterActivationAfterBannerTimeout()
		{
			await using Fixture fixture = new Fixture();
			TaskCompletionSource completed = Gate();
			DateTimeOffset expires = fixture.Clock.GetUtcNow() + TimeSpan.FromMinutes(1);
			Assert.True(await fixture.ShowAsync("request", new[] { SignalAction(completed) }, NoOpAsync, expires));
			ActionableToast toast = Assert.Single(fixture.Platform.Shown);
			Assert.Equal(expires, toast.ExpiresAtUtc);
			fixture.Platform.Dismiss(toast, ActionableToastDismissalReason.TimedOut);
			fixture.Clock.UtcNow = expires;
			fixture.Platform.Activate(toast.Actions[0].Argument);
			await fixture.DisposeAsync();
			Assert.False(completed.Task.IsCompleted);
			Assert.Same(toast, Assert.Single(fixture.Platform.Removed));
		}

		[Fact]
		public async Task ActivationDoesNotHoldTheRoutingLockAcrossConsumerCode()
		{
			FakePlatform platform = new FakePlatform();
			TaskCompletionSource entered = Gate();
			TaskCompletionSource release = Gate();
			using ActionableNotificationBackend backend = new ActionableNotificationBackend(platform, (_, _) =>
			{
				entered.TrySetResult();
				release.Task.WaitAsync(TimeSpan.FromSeconds(10)).GetAwaiter().GetResult();
			}, _ => { }, NullLogger<ToolboxNotificationManager>.Instance);
			Notification notification = new Notification { Title = "Fictional request", Body = "Local test data only" };
			notification.Buttons.Add(("Choose", "opaque-action"));
			await backend.ShowNotification(notification, null);
			ActionableToast toast = Assert.Single(platform.Shown);
			Task activation = Task.Run(() => platform.Activate(toast.Actions[0].Argument));
			try
			{
				await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
				await Task.Run(() => backend.HideNotification(notification)).WaitAsync(TimeSpan.FromSeconds(10));
				Assert.Same(toast, Assert.Single(platform.Removed));
			}
			finally
			{
				release.TrySetResult();
				await activation.WaitAsync(TimeSpan.FromSeconds(10));
			}
		}

		[Fact]
		public async Task DisposalRemovesOwnedToastsAndLeavesUnrelatedHistory()
		{
			await using Fixture fixture = new Fixture();
			fixture.Platform.History.Add(("generic-notice", "unrelated-group"));
			TaskCompletionSource completed = Gate();
			Assert.True(await fixture.ShowAsync("request", new[] { SignalAction(completed) }, NoOpAsync));
			ActionableToast toast = Assert.Single(fixture.Platform.Shown);
			await fixture.DisposeAsync();
			fixture.Platform.Activate(toast.Actions[0].Argument);
			Assert.False(completed.Task.IsCompleted);
			Assert.True(fixture.Platform.Disposed);
			Assert.Equal(("generic-notice", "unrelated-group"), Assert.Single(fixture.Platform.History));
		}

		static TaskCompletionSource Gate() => new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		static TaskCompletionSource<T> Gate<T>() => new TaskCompletionSource<T>(TaskCreationOptions.RunContinuationsAsynchronously);
		static Task NoOpAsync(CancellationToken _) => Task.CompletedTask;
		static ToolboxNotificationAction SignalAction(TaskCompletionSource completion) => new ToolboxNotificationAction("choose", "Choose", _ => { completion.TrySetResult(); return Task.CompletedTask; });

		sealed class Fixture : IAsyncDisposable
		{
			bool _disposed;
			public FakeClock Clock { get; } = new FakeClock();
			public FakePlatform Platform { get; } = new FakePlatform();
			public ToolboxNotificationManager Manager { get; } = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			public ActionableNotificationBackend Backend { get; }
			public Fixture()
			{
				Backend = new ActionableNotificationBackend(Platform, Manager.HandleActionableNotificationActivation, Manager.HandleActionableNotificationDismissal, NullLogger<ToolboxNotificationManager>.Instance);
			}
			public Task<bool> ShowAsync(string key, IReadOnlyList<ToolboxNotificationAction> actions, Func<CancellationToken, Task> openAsync, DateTimeOffset? expires = null)
				=> Manager.ShowActionableNotificationAsync(key, "Fictional request", "Local test data only", actions, openAsync, Backend.ShowNotification, Backend.HideNotification, expires, Clock);
			public async ValueTask DisposeAsync()
			{
				if (!_disposed)
				{
					_disposed = true;
					await Manager.DisposeAsync();
					Backend.Dispose();
				}
			}
		}

		sealed class FakeClock : TimeProvider
		{
			public DateTimeOffset UtcNow { get; set; } = new DateTimeOffset(2026, 10, 27, 12, 0, 0, TimeSpan.Zero);
			public override DateTimeOffset GetUtcNow() => UtcNow;
		}

		sealed class FakePlatform : IActionableToastPlatform
		{
			readonly object _lockObject = new object();
			readonly HashSet<ActionableToast> _failureRegistrations = new HashSet<ActionableToast>();
			readonly HashSet<ActionableToast> _pendingFailures = new HashSet<ActionableToast>();
			public List<ActionableToast> Shown { get; } = new List<ActionableToast>();
			public ConcurrentBag<ActionableToast> Removed { get; } = new ConcurrentBag<ActionableToast>();
			public HashSet<(string Tag, string Group)> History { get; } = new HashSet<(string Tag, string Group)>();
			public TaskCompletionSource RemovalCompleted { get; } = Gate();
			public bool FailShow { get; set; }
			public bool Disposed { get; private set; }
			public event Action<string>? Activated;
			public event Action<ActionableToast, ActionableToastDismissalReason>? Dismissed;
			public event Action<ActionableToast, Exception>? Failed;
			public void Show(ActionableToast toast)
			{
				lock (_lockObject)
				{
					_failureRegistrations.Add(toast);
				}
				Shown.Add(toast);
				History.Add((toast.Tag, toast.Group));
				if (FailShow)
				{
					throw new IOException("Fictional display failure");
				}
			}
			public bool StopFailureNotifications(ActionableToast toast)
			{
				lock (_lockObject)
				{
					_failureRegistrations.Remove(toast);
					return _pendingFailures.Remove(toast);
				}
			}
			public void Remove(ActionableToast toast)
			{
				StopFailureNotifications(toast);
				History.Remove((toast.Tag, toast.Group));
				Removed.Add(toast);
				RemovalCompleted.TrySetResult();
			}
			public void Activate(string argument) => Activated?.Invoke(argument);
			public void Dismiss(ActionableToast toast, ActionableToastDismissalReason reason) => Dismissed?.Invoke(toast, reason);
			public void Fail(ActionableToast toast)
			{
				lock (_lockObject)
				{
					if (!_failureRegistrations.Contains(toast))
					{
						return;
					}
					_pendingFailures.Add(toast);
				}
				Failed?.Invoke(toast, new IOException("Fictional Windows failure"));
			}
			public void Dispose() => Disposed = true;
		}
	}
}
