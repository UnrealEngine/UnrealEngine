// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using DesktopNotifications;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class NotificationStartupTests
	{
		const int PlatformUnavailableHResult = unchecked((int)0x803E0105);

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task PlatformUnavailableDuringCreationOrInitializationDoesNotAbortStartup(bool duringInitialization)
		{
			COMException failure = new COMException("Localized notification error", PlatformUnavailableHResult);
			RecordingLogger logger = new RecordingLogger();
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(logger);
			FakeNotificationManager candidate = new FakeNotificationManager { InitializationFailure = failure };
			int actionableCreations = 0;

			Assert.False(manager.Start(true, () => duringInitialization ? candidate : throw failure, () =>
			{
				actionableCreations++;
				return null;
			}));

			Assert.Equal(0, actionableCreations);
			Assert.Equal(duringInitialization ? 1 : 0, candidate.DisposeCount);
			Assert.Equal(0, candidate.ActivationSubscriptions);
			Assert.Equal(0, candidate.DismissalSubscriptions);
			Assert.False(await manager.ShowToolNoticeAsync("Tool", new ToolNotice("Notice", "Body")));
			Assert.False(await manager.ShowUpdateReadyNotificationAsync("1.0", () => Assert.Fail("No notification was displayed")));
			Assert.Equal((LogLevel.Warning, failure), Assert.Single(logger.Entries));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task UnexpectedComFailuresRemainVisible(bool duringInitialization)
		{
			COMException failure = new COMException("Access denied", unchecked((int)0x80070005));
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			FakeNotificationManager candidate = new FakeNotificationManager { InitializationFailure = failure };

			Assert.Same(failure, Assert.Throws<COMException>(() => manager.Start(true,
				() => duringInitialization ? candidate : throw failure, () => null)));
			Assert.Equal(duringInitialization ? 1 : 0, candidate.DisposeCount);
			Assert.False(await manager.ShowToolNoticeAsync("Tool", new ToolNotice("Notice", "Body")));
		}

		[Fact]
		public async Task MissingWindowsSdkAssemblyRemainsVisible()
		{
			FileNotFoundException failure = new FileNotFoundException("Missing Windows SDK assembly");
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);

			Assert.Same(failure, Assert.Throws<FileNotFoundException>(() => manager.Start(true, () => throw failure, () => null)));
		}

		[Fact]
		public async Task CanceledInitializationCleansUpAndPropagatesCancellation()
		{
			OperationCanceledException failure = new OperationCanceledException();
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			FakeNotificationManager candidate = new FakeNotificationManager { InitializationFailure = failure };

			Assert.Same(failure, Assert.Throws<OperationCanceledException>(() => manager.Start(true, () => candidate, () => null)));
			Assert.Equal(1, candidate.DisposeCount);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ActionableBackendFailureCleansUpWithoutPublishingThePrimaryBackend(bool platformUnavailable)
		{
			COMException failure = new COMException("Actionable backend failure",
				platformUnavailable ? PlatformUnavailableHResult : unchecked((int)0x80070005));
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			FakeNotificationManager candidate = new FakeNotificationManager();

			if (platformUnavailable)
			{
				Assert.False(manager.Start(true, () => candidate, () => throw failure));
			}
			else
			{
				Assert.Same(failure, Assert.Throws<COMException>(() => manager.Start(true, () => candidate, () => throw failure)));
			}

			Assert.Equal(1, candidate.InitializationCount);
			Assert.Equal(1, candidate.DisposeCount);
			Assert.Equal(0, candidate.ActivationSubscriptions);
			Assert.Equal(0, candidate.DismissalSubscriptions);
			Assert.False(await manager.ShowToolNoticeAsync("Tool", new ToolNotice("Notice", "Body")));
		}

		[Fact]
		public async Task HealthyStartupDisplaysNotificationsAndShutdownReleasesTheProvider()
		{
			ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			FakeNotificationManager candidate = new FakeNotificationManager();
			try
			{
				Assert.True(manager.Start(true, () => candidate, () =>
				{
					Assert.Equal(1, candidate.InitializationCount);
					return null;
				}));
				Assert.Equal(1, candidate.ActivationSubscriptions);
				Assert.Equal(1, candidate.DismissalSubscriptions);
				Assert.True(await manager.ShowToolNoticeAsync("Tool", new ToolNotice("Notice", "Body")));
				Assert.True(await manager.ShowUpdateReadyNotificationAsync("1.0", () => { }));

				// The worker also delivers ToolboxNotificationManager.PostNotification calls made by other tests, so match this test's notifications rather than the total.
				IReadOnlyList<Notification> shown = candidate.ShownNotifications;
				Assert.Single(shown, notification => notification.Title == "Tool: Notice" && notification.Body == "Open Unreal Toolbox to read this tool's notice.");
				Assert.Single(shown, notification => notification.Title == "Unreal Toolbox update available" && notification.Body == "Version 1.0 is ready to install.");
			}
			finally
			{
				await manager.DisposeAsync();
			}

			Assert.Equal(1, candidate.DisposeCount);
			Assert.Equal(0, candidate.ActivationSubscriptions);
			Assert.Equal(0, candidate.DismissalSubscriptions);
			Assert.False(await manager.ShowToolNoticeAsync("Tool", new ToolNotice("Notice", "Body")));
		}

		[Fact]
		public async Task HealthyStartupCanFollowAnUnavailablePlatformWithoutStartingTheWorkerTwice()
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);
			FakeNotificationManager candidate = new FakeNotificationManager();

			Assert.False(manager.Start(true, () => throw new COMException("Unavailable", PlatformUnavailableHResult), () => null));
			Assert.True(manager.Start(true, () => candidate, () => null));
			Assert.True(await manager.ShowToolNoticeAsync("Tool", new ToolNotice("Notice", "Body")));
		}

		[Fact]
		public async Task NonWindowsStartupDoesNotCreateWindowsBackends()
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);

			Assert.False(manager.Start(false,
				() => throw new InvalidOperationException("Windows provider created off Windows"),
				() => throw new InvalidOperationException("Windows actionable backend created off Windows")));
		}

		sealed class FakeNotificationManager : INotificationManager
		{
			public Exception? InitializationFailure { get; init; }
			public int InitializationCount { get; private set; }
			public int DisposeCount { get; private set; }
			public int ActivationSubscriptions { get; private set; }
			public int DismissalSubscriptions { get; private set; }
			// The manager's background worker shows notifications on its own thread.
			readonly object _shownLock = new object();
			readonly List<Notification> _shownNotifications = new List<Notification>();

			public IReadOnlyList<Notification> ShownNotifications
			{
				get
				{
					lock (_shownLock)
					{
						return _shownNotifications.ToArray();
					}
				}
			}
			public NotificationManagerCapabilities Capabilities => default;
			public string? LaunchActionId => null;

			public event EventHandler<NotificationActivatedEventArgs>? NotificationActivated
			{
				add { Assert.Equal(1, InitializationCount); ActivationSubscriptions++; }
				remove { ActivationSubscriptions--; }
			}

			public event EventHandler<NotificationDismissedEventArgs>? NotificationDismissed
			{
				add { Assert.Equal(1, InitializationCount); DismissalSubscriptions++; }
				remove { DismissalSubscriptions--; }
			}

			public Task Initialize()
			{
				InitializationCount++;
				return InitializationFailure == null ? Task.CompletedTask : Task.FromException(InitializationFailure);
			}

			public Task ShowNotification(Notification notification, DateTimeOffset? expirationTime)
			{
				Assert.Equal(1, InitializationCount);
				Assert.Equal(0, DisposeCount);
				lock (_shownLock)
				{
					_shownNotifications.Add(notification);
				}
				return Task.CompletedTask;
			}

			public Task HideNotification(Notification notification) => throw new NotSupportedException();
			public Task ScheduleNotification(Notification notification, DateTimeOffset deliveryTime, DateTimeOffset? expirationTime = null) => throw new NotSupportedException();
			public void Dispose() => DisposeCount++;
		}

		sealed class RecordingLogger : ILogger<ToolboxNotificationManager>
		{
			public List<(LogLevel Level, Exception? Exception)> Entries { get; } = new List<(LogLevel, Exception?)>();
			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => true;
			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter) => Entries.Add((logLevel, exception));
		}
	}
}
