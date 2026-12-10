// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.Media;
using Avalonia.Threading;
using Avalonia.VisualTree;
using DesktopNotifications;
using FluentAvalonia.Styling;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class ToolNoticePresentationTests
	{
		[AvaloniaTheory]
		[InlineData(0, false)]
		[InlineData(1, false)]
		[InlineData(2, false)]
		[InlineData(0, true)]
		[InlineData(1, true)]
		[InlineData(2, true)]
		public async Task DesktopNoticeDialogUsesTheCurrentOwnedModalWindow(int modalDepth, bool showModelessChild)
		{
			Window owner = new Window { Content = new Panel(), Width = 600, Height = 400 };
			Window editor = new Window { Content = new Panel(), Width = 600, Height = 400 };
			Window nestedEditor = new Window { Content = new Panel(), Width = 600, Height = 400 };
			Window modeless = new Window { Content = new Panel(), Width = 600, Height = 400 };
			foreach (Window window in new[] { owner, editor, nestedEditor, modeless })
			{
				window.Styles.Add(new FluentAvaloniaTheme());
			}
			FAContentDialog? dialog = null;
			try
			{
				owner.Show();
				Window current = owner;
				if (modalDepth > 0)
				{
					_ = editor.ShowDialog(owner);
					current = editor;
				}
				if (modalDepth > 1)
				{
					_ = nestedEditor.ShowDialog(editor);
					current = nestedEditor;
				}
				if (showModelessChild)
				{
					modeless.Show(owner);
				}
				current.UpdateLayout();
				const string body = "See [status](https://example.com/status).";
				Task shown = App.ShowToolNoticeDialogAsync(owner, "Tool", new ToolNotice("Maintenance", body));
				Dispatcher.UIThread.RunJobs();
				current.UpdateLayout();
				dialog = Assert.Single(current.GetVisualDescendants().OfType<FAContentDialog>());
				Assert.Empty(modeless.GetVisualDescendants().OfType<FAContentDialog>());
				Assert.Equal("Tool: Maintenance", dialog.Title);
				ScrollViewer scroll = Assert.IsType<ScrollViewer>(dialog.Content);
				if (typeof(App).Assembly.GetType("UnrealToolbox.ToolNoticeMarkdownDialog") != null)
				{
					Assert.IsType<StackPanel>(scroll.Content);
				}
				else
				{
					Assert.Equal(body, Assert.IsType<SelectableTextBlock>(scroll.Content).Text);
				}
				if (modalDepth > 0)
				{
					Assert.Empty(owner.GetVisualDescendants().OfType<FAContentDialog>());
				}
				dialog.Hide();
				await shown.WaitAsync(TimeSpan.FromSeconds(5));
				dialog = null;
			}
			finally
			{
				dialog?.Hide();
				if (modeless.IsVisible)
				{
					modeless.Close();
				}
				if (nestedEditor.IsVisible)
				{
					nestedEditor.Close();
				}
				if (editor.IsVisible)
				{
					editor.Close();
				}
				owner.Close();
			}
		}

		[AvaloniaFact]
		public async Task NoticeDialogRestoresAMinimizedOwnedWindow()
		{
			Window owner = new Window { Content = new Panel(), Width = 600, Height = 400 };
			Window child = new Window { Content = new Panel(), Width = 600, Height = 400 };
			child.Styles.Add(new FluentAvaloniaTheme());
			FAContentDialog? dialog = null;
			try
			{
				owner.Show();
				_ = child.ShowDialog(owner);
				child.WindowState = WindowState.Minimized;
				Assert.True(child.IsVisible);
				Assert.Equal(WindowState.Minimized, child.WindowState);
				Task shown = App.ShowToolNoticeDialogAsync(owner, "Tool", new ToolNotice("Maintenance", "Body"));
				Dispatcher.UIThread.RunJobs();
				child.UpdateLayout();
				Assert.Equal(WindowState.Normal, child.WindowState);
				dialog = Assert.Single(child.GetVisualDescendants().OfType<FAContentDialog>());
				Assert.Empty(owner.GetVisualDescendants().OfType<FAContentDialog>());
				dialog.Hide();
				await shown.WaitAsync(TimeSpan.FromSeconds(5));
				dialog = null;
			}
			finally
			{
				dialog?.Hide();
				child.Close();
				owner.Close();
			}
		}

		[AvaloniaFact]
		public void NoticeBodyPreservesMarkdownAndUrlsAsNonInteractiveText()
		{
			const string notice = "# Maintenance\n\n**Important**: [read status](https://example.com/a_(b)) ![image description](https://example.com/image.png) [unsafe](file:///C:/secret.txt) [command](toolbox://run) <script>alert(1)</script>";
			SelectableTextBlock body = ToolNoticeDialog.CreateBody(notice);
			Assert.Equal(notice, body.Text);
			Assert.True(body.Inlines == null || body.Inlines.Count == 0);
			Assert.Equal(TextWrapping.Wrap, body.TextWrapping);
			Assert.Equal(500, body.MaxWidth);
		}

		[AvaloniaFact]
		public void NoticeBodyCanSelectAllTextWithoutLosingWhitespaceUnicodeOrPunctuation()
		{
			const string notice = "  A &amp; B *unclosed [literal] and \\*escaped\\*.\r\n\tC:\\Tools\\my_tool.exe\n\nMaintenance \u00e9 \uD83D\uDEE0";
			SelectableTextBlock body = ToolNoticeDialog.CreateBody(notice);
			body.SelectAll();
			Assert.Equal(notice, body.SelectedText);
		}

		[Fact]
		public async Task SimultaneousToolNoticesAreNotCoalescedOrThrottledByGenericNotifications()
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			List<Notification> shown = new List<Notification>();
			Task ShowAsync(Notification notification, DateTimeOffset? expires)
			{
				shown.Add(notification);
				Assert.NotNull(expires);
				return Task.CompletedTask;
			}
			ToolNotice notice = new ToolNotice("Maintenance", "**Markdown** [link](https://example.com)");
			Assert.True(await manager.ShowToolNoticeAsync("First", notice, ShowAsync));
			Assert.True(await manager.ShowToolNoticeAsync("Second", notice, ShowAsync));
			Assert.Equal(2, shown.Count);
			Assert.Equal("First: Maintenance", shown[0].Title);
			Assert.Equal("Second: Maintenance", shown[1].Title);
			Assert.DoesNotContain("**", shown[0].Body);
		}

		[Fact]
		public async Task DesktopNoticeClickOpensItsOwnNoticeOnceAndPreservesUpdateActions()
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			FakeNotificationManager platform = new FakeNotificationManager();
			platform.DisplayCompletion.SetResult();
			Assert.True(manager.Start(true, () => platform, () => null));
			List<(string Name, ToolNotice Notice)> opened = new List<(string Name, ToolNotice Notice)>();
			manager.OnToolNoticeActivated += (name, notice) => opened.Add((name, notice));
			ToolNotice first = new ToolNotice("First notice", "First body");
			ToolNotice second = new ToolNotice("Second notice", "Second body");
			Assert.True(await manager.ShowToolNoticeAsync("First tool", first));
			Assert.True(await manager.ShowToolNoticeAsync("Second tool", second));
			int restarts = 0;
			Assert.True(await manager.ShowUpdateReadyNotificationAsync("2.0", () => restarts++));
			Notification firstNotification = platform.Shown.Single(notification => notification.Title == "First tool: First notice");
			Notification secondNotification = platform.Shown.Single(notification => notification.Title == "Second tool: Second notice");
			Notification updateNotification = platform.Shown.Single(notification => notification.Title == "Unreal Toolbox update available");
			platform.Activate(firstNotification, "unrelated");
			Assert.Empty(opened);
			platform.Activate(secondNotification, ToolboxNotificationManager.ActionableOpenActionId);
			platform.Activate(secondNotification, ToolboxNotificationManager.ActionableOpenActionId);
			platform.Activate(firstNotification, ToolboxNotificationManager.ActionableOpenActionId);
			Assert.Equal(new[] { ("Second tool", second), ("First tool", first) }, opened);
			platform.Activate(updateNotification, ToolboxNotificationManager.ActionableOpenActionId);
			Assert.Equal(0, restarts);
			platform.Activate(updateNotification, ToolboxNotificationManager.UpdateRestartActionId);
			Assert.Equal(1, restarts);
			Assert.Equal(2, opened.Count);
		}

		[Fact]
		public async Task ChangedLegacyToolNoticeRetiresOnlyItsPreviousRoute()
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			FakeNotificationManager platform = new FakeNotificationManager();
			platform.DisplayCompletion.SetResult();
			Assert.True(manager.Start(true, () => platform, () => null));
			List<(string Name, ToolNotice Notice)> opened = new List<(string Name, ToolNotice Notice)>();
			manager.OnToolNoticeActivated += (name, notice) => opened.Add((name, notice));
			ToolNotice original = new ToolNotice("Original", "Original body");
			ToolNotice other = new ToolNotice("Other", "Other body");
			ToolNotice replacement = new ToolNotice("Replacement", "Replacement body");
			Assert.True(await manager.ShowToolNoticeAsync("source:first", "Shared tool", original, null));
			Assert.True(await manager.ShowToolNoticeAsync("source:second", "Shared tool", other, null));
			Assert.True(await manager.ShowToolNoticeAsync("source:first", "Shared tool", replacement, null));
			Notification[] shown = platform.Shown.ToArray();
			Assert.Equal(3, shown.Length);
			await manager.WaitForActionableNotificationOperationsAsync().WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Same(shown[0], Assert.Single(platform.Hidden));
			platform.Activate(shown[0], ToolboxNotificationManager.ActionableOpenActionId);
			Assert.Empty(opened);
			platform.Activate(shown[1], ToolboxNotificationManager.ActionableOpenActionId);
			Assert.Equal(("Shared tool", other), Assert.Single(opened));
			manager.InvalidateToolNotice("source:first");
			await manager.WaitForActionableNotificationOperationsAsync().WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(new[] { shown[0], shown[2] }, platform.Hidden.ToArray());
			platform.Activate(shown[2], ToolboxNotificationManager.ActionableOpenActionId);
			Assert.Single(opened);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task InvalidatedLegacyNoticeIsHiddenAfterItsDisplayFinishes(bool shutdown)
		{
			ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			FakeNotificationManager platform = new FakeNotificationManager();
			Task? disposal = null;
			try
			{
				Assert.True(manager.Start(true, () => platform, () => null));
				Task<bool> showing = manager.ShowToolNoticeAsync("source:first", "Tool", new ToolNotice("Maintenance", "Body"), null);
				Notification shown = Assert.Single(platform.Shown);
				if (shutdown)
				{
					disposal = manager.DisposeAsync().AsTask();
				}
				else
				{
					manager.InvalidateToolNotice("source:first");
				}
				Assert.Empty(platform.Hidden);
				platform.DisplayCompletion.SetResult();
				Assert.True(await showing.WaitAsync(TimeSpan.FromSeconds(10)));
				await (disposal ?? manager.WaitForActionableNotificationOperationsAsync()).WaitAsync(TimeSpan.FromSeconds(10));
				Assert.Same(shown, Assert.Single(platform.Hidden));
			}
			finally
			{
				platform.DisplayCompletion.TrySetResult();
				await (disposal ?? manager.DisposeAsync().AsTask()).WaitAsync(TimeSpan.FromSeconds(10));
			}
		}

		[Fact]
		public async Task NativeRetirementWaitsForDisplayCompletionBeforeRemovingItsToast()
		{
			FakeToastPlatform native = new FakeToastPlatform();
			int failures = 0;
			using ActionableNotificationBackend backend = new ActionableNotificationBackend(native, (_, _) => { },
				_ => Interlocked.Increment(ref failures), NullLogger<ToolboxNotificationManager>.Instance);
			Notification notification = new Notification { Title = "Maintenance", Body = "Body" };
			await backend.ShowNotification(notification, null);
			ActionableToast toast = Assert.Single(native.Shown);
			TaskCompletionSource displayFinished = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Task removal = backend.HideNotification(notification, displayFinished.Task, out _);
			try
			{
				Assert.False(removal.IsCompleted);
				Assert.Empty(native.Removed);
				native.Fail(toast);
				Assert.Equal(0, Volatile.Read(ref failures));
				displayFinished.SetResult();
				await removal.WaitAsync(TimeSpan.FromSeconds(10));
				Assert.Same(toast, Assert.Single(native.Removed));
			}
			finally
			{
				displayFinished.TrySetResult();
				await removal.WaitAsync(TimeSpan.FromSeconds(10));
			}
		}

		[Fact]
		public async Task NativeRetirementStopsFailureRecordingBeforeReturning()
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			FakeNotificationManager platform = new FakeNotificationManager();
			platform.DisplayCompletion.SetResult();
			FakeToastPlatform native = new FakeToastPlatform();
			int failures = 0;
			Assert.True(manager.Start(true, () => platform, () => new ActionableNotificationBackend(native,
				manager.HandleActionableNotificationActivation, notification =>
				{
					Interlocked.Increment(ref failures);
					manager.HandleNativeToolNoticeFailure(notification);
				}, NullLogger<ToolboxNotificationManager>.Instance)));
			Assert.True(await manager.ShowToolNoticeAsync("source:first", "First", new ToolNotice("Maintenance", "Body"), null));
			ActionableToast first = Assert.Single(native.Shown);
			native.ShowingNotification += _ =>
			{
				// Showing holds the manager lock, so deferred retirement cannot unregister the first toast yet.
				manager.InvalidateToolNotice("source:first");
				native.Fail(first);
			};
			Assert.True(await manager.ShowToolNoticeAsync("source:second", "Second", new ToolNotice("Maintenance", "Body"), null));
			Assert.Equal(0, Volatile.Read(ref failures));
			await manager.WaitForActionableNotificationOperationsAsync().WaitAsync(TimeSpan.FromSeconds(10));
		}

		[Fact]
		public async Task ToolNoticeRemainsClickableAfterNativeBannerTimeout()
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			FakeNotificationManager platform = new FakeNotificationManager();
			platform.DisplayCompletion.SetResult();
			FakeToastPlatform native = new FakeToastPlatform();
			Assert.True(manager.Start(true, () => platform, () => new ActionableNotificationBackend(native,
				manager.HandleActionableNotificationActivation, manager.HandleNativeToolNoticeFailure, NullLogger<ToolboxNotificationManager>.Instance)));
			TaskCompletionSource<(string Name, ToolNotice Notice)> opened = new TaskCompletionSource<(string Name, ToolNotice Notice)>(TaskCreationOptions.RunContinuationsAsynchronously);
			int activations = 0;
			manager.OnToolNoticeActivated += (name, notice) =>
			{
				Interlocked.Increment(ref activations);
				opened.TrySetResult((name, notice));
			};
			ToolNotice notice = new ToolNotice("Maintenance", "Read the complete notice.");
			Assert.True(await manager.ShowToolNoticeAsync("Tool", notice));
			ActionableToast toast = Assert.Single(native.Shown);
			Assert.Null(toast.ExpiresAtUtc);
			native.Dismiss(toast, ActionableToastDismissalReason.TimedOut);
			native.Activate(toast.BodyArgument);
			native.Activate(toast.BodyArgument);
			(string Name, ToolNotice Notice) result = await opened.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal("Tool", result.Name);
			Assert.Same(notice, result.Notice);
			await WaitForNoticeCallbacksAsync(manager);
			Assert.Equal(1, Volatile.Read(ref activations));
		}

		[Fact]
		public async Task ChangedNativeToolNoticeRetiresItsPreviousRouteWithoutReplacingAnotherTool()
		{
			ConcurrentQueue<(string Name, ToolNotice Notice)> opened = new ConcurrentQueue<(string Name, ToolNotice Notice)>();
			await using (ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance))
			{
				FakeNotificationManager platform = new FakeNotificationManager();
				platform.DisplayCompletion.SetResult();
				FakeToastPlatform native = new FakeToastPlatform();
				Assert.True(manager.Start(true, () => platform, () => new ActionableNotificationBackend(native,
					manager.HandleActionableNotificationActivation, manager.HandleNativeToolNoticeFailure, NullLogger<ToolboxNotificationManager>.Instance)));
				TaskCompletionSource<(string Name, ToolNotice Notice)> clicked = new TaskCompletionSource<(string Name, ToolNotice Notice)>(TaskCreationOptions.RunContinuationsAsynchronously);
				manager.OnToolNoticeActivated += (name, notice) =>
				{
					opened.Enqueue((name, notice));
					clicked.TrySetResult((name, notice));
				};
				ToolNotice original = new ToolNotice("Original", "Original body");
				ToolNotice other = new ToolNotice("Other", "Other body");
				ToolNotice replacement = new ToolNotice("Replacement", "Replacement body");
				Assert.True(await manager.ShowToolNoticeAsync("First", original));
				Assert.True(await manager.ShowToolNoticeAsync("Second", other));
				Assert.True(await manager.ShowToolNoticeAsync("First", replacement));
				ActionableToast stale = native.Shown.Single(toast => toast.Notification.Title == "First: Original");
				ActionableToast current = native.Shown.Single(toast => toast.Notification.Title == "Second: Other");
				await native.RemovalCompleted.Task.WaitAsync(TimeSpan.FromSeconds(10));
				Assert.Same(stale, Assert.Single(native.Removed));
				native.Activate(stale.BodyArgument);
				native.Activate(current.BodyArgument);
				(string Name, ToolNotice Notice) selected = await clicked.Task.WaitAsync(TimeSpan.FromSeconds(10));
				Assert.Equal("Second", selected.Name);
				Assert.Same(other, selected.Notice);
				await WaitForNoticeCallbacksAsync(manager);
				Assert.Single(opened);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task NativeDisplayFailureReportsItsNoticeAndDisablesLateClicks(bool failsDuringShow)
		{
			int activations = 0;
			int failures = 0;
			await using (ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance))
			{
				FakeNotificationManager platform = new FakeNotificationManager();
				platform.DisplayCompletion.SetResult();
				FakeToastPlatform native = new FakeToastPlatform { FailsDuringShow = failsDuringShow };
				Assert.True(manager.Start(true, () => platform, () => new ActionableNotificationBackend(native,
					manager.HandleActionableNotificationActivation, manager.HandleNativeToolNoticeFailure, NullLogger<ToolboxNotificationManager>.Instance)));
				manager.OnToolNoticeActivated += (_, _) => Interlocked.Increment(ref activations);
				bool submitted = await manager.ShowToolNoticeAsync("source:tool", "Tool", new ToolNotice("Maintenance", "Body"), () => Interlocked.Increment(ref failures));
				Assert.Equal(!failsDuringShow, submitted);
				ActionableToast toast = Assert.Single(native.Shown);
				if (!failsDuringShow)
				{
					native.Fail(toast);
				}
				Assert.Equal(1, Volatile.Read(ref failures));
				native.Activate(toast.BodyArgument);
				await WaitForNoticeCallbacksAsync(manager);
				Assert.Equal(0, Volatile.Read(ref activations));
			}
		}

		[Fact]
		public async Task DismissedFailedAndShutdownNoticesCannotOpenFromLateClicks()
		{
			ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			FakeNotificationManager platform = new FakeNotificationManager();
			int opened = 0;
			ToolNotice notice = new ToolNotice("Maintenance", "Body");
			Notification closing;
			await using (manager)
			{
				platform.DisplayCompletion.SetResult();
				Assert.True(manager.Start(true, () => platform, () => null));
				manager.OnToolNoticeActivated += (_, _) => opened++;
				Assert.True(await manager.ShowToolNoticeAsync("Dismissed", notice));
				Notification dismissed = platform.Shown.Single(notification => notification.Title == "Dismissed: Maintenance");
				platform.Dismiss(dismissed);
				platform.Activate(dismissed, ToolboxNotificationManager.ActionableOpenActionId);
				Assert.Equal(0, opened);
				Notification? failed = null;
				Assert.False(await manager.ShowToolNoticeAsync("Failed", notice, (notification, _) =>
				{
					failed = notification;
					throw new IOException("Display unavailable");
				}));
				platform.Activate(Assert.IsType<Notification>(failed), ToolboxNotificationManager.ActionableOpenActionId);
				Assert.Equal(0, opened);
				Assert.True(await manager.ShowToolNoticeAsync("Closing", notice));
				closing = platform.Shown.Single(notification => notification.Title == "Closing: Maintenance");
			}
			platform.Activate(closing, ToolboxNotificationManager.ActionableOpenActionId);
			manager.HandleToolNoticeNotificationActivation(closing, ToolboxNotificationManager.ActionableOpenActionId);
			Assert.Equal(0, opened);
		}

		[Fact]
		public async Task FailedOrUnavailableDesktopDisplayDoesNotAcknowledgeANotice()
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			ToolNotice notice = new ToolNotice("Maintenance", "Body");
			Assert.False(await manager.ShowToolNoticeAsync("Tool", notice));
			Assert.False(await manager.ShowToolNoticeAsync("Tool", notice, (_, _) => throw new IOException("Notification unavailable")));
		}

		[Fact]
		public async Task NotificationShutdownWaitsForInFlightNoticesAndRejectsNewOnes()
		{
			ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			TaskCompletionSource completion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ToolNotice notice = new ToolNotice("Maintenance", "Body");
			Task<bool> display = manager.ShowToolNoticeAsync("Tool", notice, (_, _) => completion.Task);
			Task dispose = manager.DisposeAsync().AsTask();
			Assert.False(dispose.IsCompleted);
			Assert.False(await manager.ShowToolNoticeAsync("Another tool", notice, (_, _) => throw new InvalidOperationException("Display after shutdown")));
			completion.SetResult();
			Assert.True(await display);
			await dispose;
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task CanceledNoticeDoesNotInterruptNotificationShutdownCleanup(bool cancelBeforeShutdown)
		{
			ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			FakeNotificationManager platformManager = new FakeNotificationManager();
			FieldInfo platformManagerField = Assert.IsAssignableFrom<FieldInfo>(typeof(ToolboxNotificationManager).GetField("_platformManager", BindingFlags.Instance | BindingFlags.NonPublic));
			platformManagerField.SetValue(manager, platformManager);
			ToolNotice notice = new ToolNotice("Maintenance", "Body");
			Task<bool> display = manager.ShowToolNoticeAsync("Tool", notice);
			if (cancelBeforeShutdown)
			{
				platformManager.DisplayCompletion.SetCanceled();
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => display);
			}

			Task dispose = manager.DisposeAsync().AsTask();
			if (!cancelBeforeShutdown)
			{
				Assert.False(dispose.IsCompleted);
				Assert.False(platformManager.Disposed);
				platformManager.DisplayCompletion.SetCanceled();
			}

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => display);
			await dispose;
			Assert.True(display.IsCanceled);
			Assert.True(platformManager.Disposed);
			Assert.Equal(1, platformManager.ActivationUnsubscribeCount);
			Assert.Equal(1, platformManager.DismissalUnsubscribeCount);
			Assert.Null(platformManagerField.GetValue(manager));
			Assert.False(await manager.ShowToolNoticeAsync("Another tool", notice));
		}

		static async Task WaitForNoticeCallbacksAsync(ToolboxNotificationManager manager)
		{
			FieldInfo lockField = Assert.IsAssignableFrom<FieldInfo>(typeof(ToolboxNotificationManager).GetField("_updateNotificationLock", BindingFlags.Instance | BindingFlags.NonPublic));
			FieldInfo operationsField = Assert.IsAssignableFrom<FieldInfo>(typeof(ToolboxNotificationManager).GetField("_actionableNotificationOperations", BindingFlags.Instance | BindingFlags.NonPublic));
			object lockObject = lockField.GetValue(manager) ?? throw new InvalidOperationException("Notification operation lock is missing.");
			Task[] operations;
			lock (lockObject)
			{
				operations = Assert.IsType<List<Task>>(operationsField.GetValue(manager)).ToArray();
			}
			Task completion = Task.WhenAll(operations);
			try
			{
				await completion.WaitAsync(TimeSpan.FromSeconds(10));
			}
			catch (OperationCanceledException) when (completion.IsCanceled)
			{
				// Failed native displays are canceled. WhenAll still drains every operation before completing.
			}
		}

		internal sealed class FakeToastPlatform : IActionableToastPlatform
		{
			readonly object _lockObject = new object();
			readonly HashSet<ActionableToast> _failureRegistrations = new HashSet<ActionableToast>();
			readonly HashSet<ActionableToast> _pendingFailures = new HashSet<ActionableToast>();
			public ConcurrentQueue<ActionableToast> Shown { get; } = new ConcurrentQueue<ActionableToast>();
			public ConcurrentQueue<ActionableToast> Removed { get; } = new ConcurrentQueue<ActionableToast>();
			public TaskCompletionSource RemovalCompleted { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public bool FailsDuringShow { get; set; }
			public event Action<ActionableToast>? ShowingNotification;
			public event Action<ActionableToast>? RemovedNotification;
			public event Action<ActionableToast>? FailureCaptured;
			public event Action<string>? Activated;
			public event Action<ActionableToast, ActionableToastDismissalReason>? Dismissed;
			public event Action<ActionableToast, Exception>? Failed;
			public void Show(ActionableToast toast)
			{
				lock (_lockObject)
				{
					_failureRegistrations.Add(toast);
				}
				Shown.Enqueue(toast);
				ShowingNotification?.Invoke(toast);
				if (FailsDuringShow)
				{
					Fail(toast);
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
				Removed.Enqueue(toast);
				RemovalCompleted.TrySetResult();
				RemovedNotification?.Invoke(toast);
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
				FailureCaptured?.Invoke(toast);
				Failed?.Invoke(toast, new IOException("Display unavailable"));
			}
			public void Dispose() { }
		}

		internal sealed class FakeNotificationManager : INotificationManager
		{
			EventHandler<NotificationActivatedEventArgs>? _activated;
			EventHandler<NotificationDismissedEventArgs>? _dismissed;
			public ConcurrentQueue<Notification> Shown { get; } = new ConcurrentQueue<Notification>();
			public ConcurrentQueue<Notification> Hidden { get; } = new ConcurrentQueue<Notification>();
			public TaskCompletionSource DisplayCompletion { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public bool Disposed { get; private set; }
			public int ActivationUnsubscribeCount { get; private set; }
			public int DismissalUnsubscribeCount { get; private set; }
			public NotificationManagerCapabilities Capabilities => default;
			public string? LaunchActionId => null;

			public event EventHandler<NotificationActivatedEventArgs>? NotificationActivated
			{
				add { _activated += value; }
				remove { _activated -= value; ActivationUnsubscribeCount++; }
			}

			public event EventHandler<NotificationDismissedEventArgs>? NotificationDismissed
			{
				add { _dismissed += value; }
				remove { _dismissed -= value; DismissalUnsubscribeCount++; }
			}

			public void Activate(Notification notification, string actionId) => _activated?.Invoke(this, new NotificationActivatedEventArgs(notification, actionId));
			public void Dismiss(Notification notification) => _dismissed?.Invoke(this, new NotificationDismissedEventArgs(notification, NotificationDismissReason.User));

			public Task Initialize() => Task.CompletedTask;
			public Task ShowNotification(Notification notification, DateTimeOffset? expirationTime)
			{
				Shown.Enqueue(notification);
				return DisplayCompletion.Task;
			}
			public Task HideNotification(Notification notification)
			{
				Hidden.Enqueue(notification);
				return Task.CompletedTask;
			}
			public Task ScheduleNotification(Notification notification, DateTimeOffset deliveryTime, DateTimeOffset? expirationTime = null) => throw new NotSupportedException();
			public void Dispose() => Disposed = true;
		}
	}
}
