// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.ComponentModel;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using Avalonia.Threading;
using Microsoft.Extensions.DependencyInjection;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class GeneralSettingsAuthenticationTests
	{
		[AvaloniaFact]
		public async Task TokenLossClearsAuthenticatedOnUiThreadWithoutStartingAnotherLogin()
		{
			HordeToolMarketplaceTests.FakeHordeClient client = new HordeToolMarketplaceTests.FakeHordeClient(true);
			HordeToolMarketplaceTests.FakeHordeClientProvider provider = new HordeToolMarketplaceTests.FakeHordeClientProvider(client);
			using ServiceProvider services = CreateServices(provider);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null, services));
			await WaitForStatusAsync(viewModel, "Authenticated");
			int loginCount = client.LoginInteractiveValues.Count;
			bool? updatedOnUiThread = null;
			viewModel.PropertyChanged += (_, args) =>
			{
				if (args.PropertyName == nameof(viewModel.ServerStatus) && viewModel.ServerStatus == "Sign-in required")
				{
					updatedOnUiThread = Dispatcher.UIThread.CheckAccess();
				}
			};

			await Task.Run(() => client.SetAccessTokenValidity(false));
			await WaitForStatusAsync(viewModel, "Sign-in required");

			Assert.True(updatedOnUiThread);
			Assert.Equal(loginCount, client.LoginInteractiveValues.Count);
			Assert.Equal(0, provider.ResetCount);
		}

		[AvaloniaFact]
		public async Task ExpiryWithoutAnEventStillClearsAuthenticated()
		{
			HordeToolMarketplaceTests.FakeHordeClient client = new HordeToolMarketplaceTests.FakeHordeClient(true);
			HordeToolMarketplaceTests.FakeHordeClientProvider provider = new HordeToolMarketplaceTests.FakeHordeClientProvider(client);
			using ServiceProvider services = CreateServices(provider);
			DispatcherTimer timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(10) };
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null, services), ManagedToolStorage.ProbeRoot, accessTokenStateTimer: timer);
			await WaitForStatusAsync(viewModel, "Authenticated");
			int loginCount = client.LoginInteractiveValues.Count;

			client.SetAccessTokenValidity(false, notify: false);
			await WaitForStatusAsync(viewModel, "Sign-in required");

			Assert.Equal(loginCount, client.LoginInteractiveValues.Count);
			Assert.Equal(0, provider.ResetCount);
		}

		[AvaloniaFact]
		public async Task BackgroundRecoveryRestoresStatusWithoutInteractiveAuthentication()
		{
			HordeToolMarketplaceTests.FakeHordeClient client = new HordeToolMarketplaceTests.FakeHordeClient(true);
			HordeToolMarketplaceTests.FakeHordeClientProvider provider = new HordeToolMarketplaceTests.FakeHordeClientProvider(client);
			using ServiceProvider services = CreateServices(provider);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null, services));
			await WaitForStatusAsync(viewModel, "Authenticated");
			client.SetAccessTokenValidity(false);
			await WaitForStatusAsync(viewModel, "Sign-in required");
			int loginCount = client.LoginInteractiveValues.Count;

			await Task.Run(() => client.SetAccessTokenValidity(true));
			await WaitForStatusAsync(viewModel, "Authenticated");

			Assert.Equal(loginCount, client.LoginInteractiveValues.Count);
			Assert.Equal(0, provider.ResetCount);
		}

		[AvaloniaFact]
		public async Task TokenEventsDoNotRestartAnInteractiveLoginInProgress()
		{
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<string?> response = new TaskCompletionSource<string?>(TaskCreationOptions.RunContinuationsAsynchronously);
			HordeToolMarketplaceTests.FakeHordeClient client = new HordeToolMarketplaceTests.FakeHordeClient(false);
			client.AccessTokenRequest = cancellationToken =>
			{
				entered.TrySetResult();
				return response.Task.WaitAsync(cancellationToken);
			};
			HordeToolMarketplaceTests.FakeHordeClientProvider provider = new HordeToolMarketplaceTests.FakeHordeClientProvider(client);
			using ServiceProvider services = CreateServices(provider);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null, services));
			Dispatcher.UIThread.RunJobs();
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));

			client.SetAccessTokenValidity(false);
			client.SetAccessTokenValidity(true);
			Dispatcher.UIThread.RunJobs();

			Assert.True(viewModel.IsConnecting);
			Assert.Equal("Connecting...", viewModel.ServerStatus);
			Assert.Equal(new[] { true }, client.LoginInteractiveValues);
			response.TrySetResult("test-token");
			await WaitForStatusAsync(viewModel, "Authenticated");
			Assert.Single(client.LoginInteractiveValues);
		}

		[AvaloniaFact]
		public async Task ExpiredTokenCannotBePublishedFromACompletedLogin()
		{
			HordeToolMarketplaceTests.FakeHordeClient client = new HordeToolMarketplaceTests.FakeHordeClient(true);
			bool expireAfterCheck = true;
			client.AccessTokenValidityCheck = () =>
			{
				// The token can expire after the worker checks it but before its result reaches the UI.
				if (expireAfterCheck)
				{
					expireAfterCheck = false;
					return true;
				}
				return false;
			};
			HordeToolMarketplaceTests.FakeHordeClientProvider provider = new HordeToolMarketplaceTests.FakeHordeClientProvider(client);
			using ServiceProvider services = CreateServices(provider);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null, services));
			bool displayedAuthenticated = false;
			viewModel.PropertyChanged += (_, args) =>
			{
				if (args.PropertyName == nameof(viewModel.ServerStatus) && viewModel.ServerStatus == "Authenticated")
				{
					displayedAuthenticated = true;
				}
			};

			await WaitForStatusAsync(viewModel, "Sign-in required");

			Assert.False(displayedAuthenticated);
			Assert.Single(client.LoginInteractiveValues);
		}

		[AvaloniaFact]
		public async Task QueuedTokenEventUsesTheReplacementServer()
		{
			HordeToolMarketplaceTests.FakeHordeClient firstClient = new HordeToolMarketplaceTests.FakeHordeClient(true);
			HordeToolMarketplaceTests.FakeHordeClient nextClient = new HordeToolMarketplaceTests.FakeHordeClient(true)
			{
				ServerUrl = new Uri("https://replacement.example.com"),
			};
			HordeToolMarketplaceTests.FakeHordeClientProvider provider = new HordeToolMarketplaceTests.FakeHordeClientProvider(firstClient, nextClient);
			using ServiceProvider services = CreateServices(provider);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null, services));
			await WaitForStatusAsync(viewModel, "Authenticated");

			firstClient.SetAccessTokenValidity(false);
			provider.Reset();
			await WaitForAsync(viewModel, () => !viewModel.IsConnecting
				&& nextClient.LoginInteractiveValues.Count == 1
				&& viewModel.ServerUrl == nextClient.ServerUrl.ToString()
				&& viewModel.ServerStatus == "Authenticated");

			Assert.Equal(1, provider.ResetCount);
			Assert.Single(firstClient.LoginInteractiveValues);
			Assert.Single(nextClient.LoginInteractiveValues);
		}

		[AvaloniaFact]
		public async Task ExplicitRefreshStillRecoversAnExpiredSession()
		{
			HordeToolMarketplaceTests.FakeHordeClient firstClient = new HordeToolMarketplaceTests.FakeHordeClient(true);
			HordeToolMarketplaceTests.FakeHordeClient nextClient = new HordeToolMarketplaceTests.FakeHordeClient(false, true);
			HordeToolMarketplaceTests.FakeHordeClientProvider provider = new HordeToolMarketplaceTests.FakeHordeClientProvider(firstClient, nextClient);
			using ServiceProvider services = CreateServices(provider);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null, services));
			await WaitForStatusAsync(viewModel, "Authenticated");
			firstClient.SetAccessTokenValidity(false);
			await WaitForStatusAsync(viewModel, "Sign-in required");

			viewModel.RefreshConnection();
			await WaitForStatusAsync(viewModel, "Authenticated");

			Assert.Equal(1, provider.ResetCount);
			Assert.Equal(new[] { true }, nextClient.LoginInteractiveValues);
		}

		[AvaloniaFact]
		public async Task RecoveryBeforeLoginCompletionDoesNotLeaveAStaleFailure()
		{
			HordeToolMarketplaceTests.FakeHordeClient client = new HordeToolMarketplaceTests.FakeHordeClient(true);
			client.AccessTokenValidityCheck = () =>
			{
				// Another authentication request recovers while this worker is completing with failure.
				client.AccessTokenValidityCheck = null;
				client.SetAccessTokenValidity(true);
				return false;
			};
			HordeToolMarketplaceTests.FakeHordeClientProvider provider = new HordeToolMarketplaceTests.FakeHordeClientProvider(client);
			using ServiceProvider services = CreateServices(provider);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null, services));

			await WaitForStatusAsync(viewModel, "Authenticated");

			Assert.Single(client.LoginInteractiveValues);
			Assert.Equal(0, provider.ResetCount);
		}
		[AvaloniaFact]
		public async Task ClosingSettingsPreventsAnAlreadyQueuedLoginFromStarting()
		{
			HordeToolMarketplaceTests.FakeHordeClient client = new HordeToolMarketplaceTests.FakeHordeClient(true);
			HordeToolMarketplaceTests.FakeHordeClientProvider provider = new HordeToolMarketplaceTests.FakeHordeClientProvider(client);
			using ServiceProvider services = CreateServices(provider);
			GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null, services));

			viewModel.Dispose();
			int clientRefCount = provider.ClientRefCount;
			Dispatcher.UIThread.RunJobs();
			await Task.Delay(100);

			Assert.Equal(clientRefCount, provider.ClientRefCount);
			Assert.Empty(client.LoginInteractiveValues);
			Assert.Equal(0, provider.TokenStateSubscriberCount);
		}

		[AvaloniaFact]
		public async Task ClosingSettingsStopsTokenEventsAndPeriodicChecks()
		{
			HordeToolMarketplaceTests.FakeHordeClient client = new HordeToolMarketplaceTests.FakeHordeClient(true);
			HordeToolMarketplaceTests.FakeHordeClientProvider provider = new HordeToolMarketplaceTests.FakeHordeClientProvider(client);
			using ServiceProvider services = CreateServices(provider);
			DispatcherTimer timer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(5.0) };
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null, services), ManagedToolStorage.ProbeRoot, accessTokenStateTimer: timer);
			await WaitForStatusAsync(viewModel, "Authenticated");
			Assert.True(timer.IsEnabled);
			client.SetAccessTokenValidity(false);

			viewModel.Dispose();
			int clientRefCount = provider.ClientRefCount;
			Dispatcher.UIThread.RunJobs();

			Assert.False(timer.IsEnabled);
			Assert.Equal(clientRefCount, provider.ClientRefCount);
			Assert.Equal("Authenticated", viewModel.ServerStatus);
			Assert.Equal(0, provider.TokenStateSubscriberCount);
		}

		static ServiceProvider CreateServices(HordeToolMarketplaceTests.FakeHordeClientProvider provider)
		{
			return new ServiceCollection()
				.AddSingleton<IHordeClientProvider>(provider)
				.BuildServiceProvider();
		}

		static Task WaitForStatusAsync(GeneralSettingsViewModel viewModel, string status)
		{
			return WaitForAsync(viewModel, () => viewModel.ServerStatus == status && !viewModel.IsConnecting);
		}

		static async Task WaitForAsync(GeneralSettingsViewModel viewModel, Func<bool> condition)
		{
			TaskCompletionSource completion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			PropertyChangedEventHandler handler = (_, _) =>
			{
				if (condition())
				{
					completion.TrySetResult();
				}
			};
			viewModel.PropertyChanged += handler;
			try
			{
				Dispatcher.UIThread.RunJobs();
				if (condition())
				{
					completion.TrySetResult();
				}
				await completion.Task.WaitAsync(TimeSpan.FromSeconds(10));
			}
			finally
			{
				viewModel.PropertyChanged -= handler;
			}
		}
	}
}