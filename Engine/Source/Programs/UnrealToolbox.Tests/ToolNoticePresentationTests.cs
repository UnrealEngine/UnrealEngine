// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.Media;
using DesktopNotifications;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ToolNoticePresentationTests
	{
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

		sealed class FakeNotificationManager : INotificationManager
		{
			public TaskCompletionSource DisplayCompletion { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public bool Disposed { get; private set; }
			public int ActivationUnsubscribeCount { get; private set; }
			public int DismissalUnsubscribeCount { get; private set; }
			public NotificationManagerCapabilities Capabilities => default;
			public string? LaunchActionId => null;

			public event EventHandler<NotificationActivatedEventArgs>? NotificationActivated
			{
				add { }
				remove { ActivationUnsubscribeCount++; }
			}

			public event EventHandler<NotificationDismissedEventArgs>? NotificationDismissed
			{
				add { }
				remove { DismissalUnsubscribeCount++; }
			}

			public Task Initialize() => Task.CompletedTask;
			public Task ShowNotification(Notification notification, DateTimeOffset? expirationTime) => DisplayCompletion.Task;
			public Task HideNotification(Notification notification) => throw new NotSupportedException();
			public Task ScheduleNotification(Notification notification, DateTimeOffset deliveryTime, DateTimeOffset? expirationTime = null) => throw new NotSupportedException();
			public void Dispose() => Disposed = true;
		}
	}
}
