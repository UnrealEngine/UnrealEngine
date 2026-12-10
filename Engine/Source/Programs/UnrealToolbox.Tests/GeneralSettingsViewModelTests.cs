// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using Avalonia.Threading;
using EpicGames.Core;
using EpicGames.Horde;
using Microsoft.Extensions.DependencyInjection;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class GeneralSettingsViewModelTests : IDisposable
	{
		readonly string _tempRoot = Path.Combine(
			TestDirectories.GetTempPath(),
			"UnrealToolbox.Tests",
			nameof(GeneralSettingsViewModelTests),
			Guid.NewGuid().ToString("N"));

		public GeneralSettingsViewModelTests()
		{
			Directory.CreateDirectory(_tempRoot);
		}

		public void Dispose()
		{
			try
			{
				Directory.Delete(_tempRoot, recursive: true);
			}
			catch (IOException)
			{
			}
			catch (UnauthorizedAccessException)
			{
			}
		}

		[AvaloniaFact]
		public async Task NewUserSettingsDefaultToAlwaysUsingGlobalManagedToolsFolder()
		{
			FileReference configFile = new FileReference(Path.Combine(_tempRoot, "GeneralSettings.json"));
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(configFile);
			using ServiceProvider services = CreateServices(config);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null!, services));
			await viewModel.ManagedToolsRootInitializationTask;

			Assert.True(config.Current.AlwaysUseGlobalManagedToolsRoot);
			Assert.True(viewModel.AlwaysUseGlobalManagedToolsRoot);
		}

		[AvaloniaFact]
		public async Task ManagedToolsRootWriteFailureKeepsPublishedSettingAndDisplayedValue()
		{
			string firstRoot = CreateDirectory("first");
			string secondRoot = CreateDirectory("second");
			FileReference configFile = new FileReference(Path.Combine(_tempRoot, "GeneralSettings.json"));
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(configFile);
			Assert.True(config.UpdateSettings(new GeneralSettings { Theme = AppTheme.Dark, ManagedToolsRoot = firstRoot }));

			using ServiceProvider services = CreateServices(config);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null!, services));
			await viewModel.ManagedToolsRootInitializationTask;
			Directory.CreateDirectory(configFile.FullName + ".incoming");

			Assert.False(viewModel.TryApplyManagedToolsRoot(secondRoot));
			Assert.Equal(firstRoot, config.Current.ManagedToolsRoot);
			Assert.Equal(firstRoot, viewModel.ManagedToolsRoot);
			Assert.False(String.IsNullOrEmpty(viewModel.ManagedToolsRootError));
		}

		[AvaloniaFact]
		public async Task ResetManagedToolsRootClearsOverrideAndPreservesOtherSettings()
		{
			string customRoot = CreateDirectory("custom-root");
			FileReference configFile = new FileReference(Path.Combine(_tempRoot, "GeneralSettings.json"));
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(configFile);
			Assert.True(config.UpdateSettings(new GeneralSettings
			{
				Theme = AppTheme.Light,
				ManagedToolsRoot = customRoot,
				AlwaysUseGlobalManagedToolsRoot = true,
			}));

			using ServiceProvider services = CreateServices(config);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null!, services));
			await viewModel.ManagedToolsRootInitializationTask;
			Assert.True(viewModel.CanResetManagedToolsRoot);

			viewModel.ResetManagedToolsRoot();

			Assert.Equal(Path.TrimEndingDirectorySeparator(ToolCatalog.GetToolsDir().FullName), viewModel.ManagedToolsRoot);
			Assert.False(viewModel.CanResetManagedToolsRoot);
			Assert.Null(config.Current.ManagedToolsRoot);
			Assert.Equal(AppTheme.Light, config.Current.Theme);
			Assert.True(config.Current.AlwaysUseGlobalManagedToolsRoot);
			Assert.Null(viewModel.ManagedToolsRootError);

			JsonConfig<GeneralSettings> reloadedConfig = new JsonConfig<GeneralSettings>(configFile);
			Assert.True(reloadedConfig.LoadSettings());
			Assert.Null(reloadedConfig.Current.ManagedToolsRoot);
		}

		[AvaloniaFact]
		public async Task ResetManagedToolsRootWriteFailureKeepsOverrideAndDisplayedValue()
		{
			string customRoot = CreateDirectory("custom-root");
			FileReference configFile = new FileReference(Path.Combine(_tempRoot, "GeneralSettings.json"));
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(configFile);
			Assert.True(config.UpdateSettings(new GeneralSettings { ManagedToolsRoot = customRoot }));

			using ServiceProvider services = CreateServices(config);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null!, services));
			await viewModel.ManagedToolsRootInitializationTask;
			Directory.CreateDirectory(configFile.FullName + ".incoming");

			viewModel.ResetManagedToolsRoot();

			Assert.Equal(customRoot, config.Current.ManagedToolsRoot);
			Assert.Equal(customRoot, viewModel.ManagedToolsRoot);
			Assert.True(viewModel.CanResetManagedToolsRoot);
			Assert.Equal("Unable to save the managed tools folder.", viewModel.ManagedToolsRootError);
		}

		[AvaloniaFact]
		public async Task InvalidPersistedRootIsDisplayedAndDoesNotFallBack()
		{
			FileReference configFile = new FileReference(Path.Combine(_tempRoot, "GeneralSettings.json"));
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(configFile);
			Assert.True(config.UpdateSettings(new GeneralSettings { ManagedToolsRoot = "relative-root" }));

			using ServiceProvider services = CreateServices(config);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null!, services));
			await viewModel.ManagedToolsRootInitializationTask;

			Assert.Equal("relative-root", viewModel.ManagedToolsRoot);
			Assert.False(String.IsNullOrEmpty(viewModel.ManagedToolsRootError));
		}

		[AvaloniaFact]
		public async Task PersistedRootProbeFailureDoesNotBlockLaterSelection()
		{
			string persistedRoot = CreateDirectory("persisted");
			string selectedRoot = CreateDirectory("selected");
			FileReference configFile = new FileReference(Path.Combine(_tempRoot, "GeneralSettings.json"));
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(configFile);
			Assert.True(config.UpdateSettings(new GeneralSettings { ManagedToolsRoot = persistedRoot }));

			using ServiceProvider services = CreateServices(config);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(
				new SettingsContext(null!, services),
				_ => throw new InvalidOperationException("probe failed"));
			await viewModel.ManagedToolsRootInitializationTask;
			Assert.False(String.IsNullOrEmpty(viewModel.ManagedToolsRootError));

			Assert.True(await viewModel.TryApplyManagedToolsRootAsync(selectedRoot));
			Assert.Equal(selectedRoot, config.Current.ManagedToolsRoot);
			Assert.Equal(selectedRoot, viewModel.ManagedToolsRoot);
			Assert.Null(viewModel.ManagedToolsRootError);
		}

		[AvaloniaFact]
		public async Task PersistedRootValidationPublishesObservableStateOnUiThread()
		{
			string normalizedRoot = CreateDirectory("persisted-ui-thread");
			string persistedRoot = normalizedRoot + Path.DirectorySeparatorChar;
			FileReference configFile = new FileReference(Path.Combine(_tempRoot, "GeneralSettings.json"));
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(configFile);
			Assert.True(config.UpdateSettings(new GeneralSettings { ManagedToolsRoot = persistedRoot }));
			TaskCompletionSource validationEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseValidation = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			using ServiceProvider services = CreateServices(config);
			using GeneralSettingsViewModel viewModel = await Task.Run(() => new GeneralSettingsViewModel(
				new SettingsContext(null!, services),
				_ =>
				{
					validationEntered.TrySetResult();
					releaseValidation.Task.GetAwaiter().GetResult();
					return new ManagedToolRootStatus(normalizedRoot, ManagedToolRootAvailability.Available, null);
				}));
			bool? publishedOnUiThread = null;
			viewModel.PropertyChanged += (_, args) =>
			{
				if (args.PropertyName == nameof(viewModel.ManagedToolsRoot)
					&& String.Equals(viewModel.ManagedToolsRoot, normalizedRoot, StringComparison.Ordinal))
				{
					publishedOnUiThread = Dispatcher.UIThread.CheckAccess();
				}
			};

			try
			{
				await validationEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));
			}
			finally
			{
				releaseValidation.TrySetResult();
			}
			await viewModel.ManagedToolsRootInitializationTask;

			Assert.True(publishedOnUiThread);
		}

		[AvaloniaFact]
		public async Task FaultedPersistedRootInitializationDoesNotBlockLaterSelection()
		{
			string normalizedPersistedRoot = CreateDirectory("faulted-initialization");
			string persistedRoot = normalizedPersistedRoot + Path.DirectorySeparatorChar;
			string selectedRoot = CreateDirectory("selected-after-fault");
			FileReference configFile = new FileReference(Path.Combine(_tempRoot, "GeneralSettings.json"));
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(configFile);
			Assert.True(config.UpdateSettings(new GeneralSettings { ManagedToolsRoot = persistedRoot }));
			TaskCompletionSource validationEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseValidation = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			using ServiceProvider services = CreateServices(config);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(
				new SettingsContext(null!, services),
				_ =>
				{
					validationEntered.TrySetResult();
					releaseValidation.Task.GetAwaiter().GetResult();
					return new ManagedToolRootStatus(normalizedPersistedRoot, ManagedToolRootAvailability.Available, null);
				});
			bool throwOnInitializationPublication = true;
			viewModel.PropertyChanged += (_, args) =>
			{
				if (throwOnInitializationPublication
					&& args.PropertyName == nameof(viewModel.ManagedToolsRoot)
					&& String.Equals(viewModel.ManagedToolsRoot, normalizedPersistedRoot, StringComparison.Ordinal))
				{
					throwOnInitializationPublication = false;
					throw new InvalidOperationException("Initialization publication failed.");
				}
			};

			try
			{
				await validationEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));
			}
			finally
			{
				releaseValidation.TrySetResult();
			}
			await Assert.ThrowsAsync<InvalidOperationException>(() => viewModel.ManagedToolsRootInitializationTask);

			Assert.True(await viewModel.TryApplyManagedToolsRootAsync(selectedRoot));
			Assert.Equal(selectedRoot, config.Current.ManagedToolsRoot);
			Assert.Equal(selectedRoot, viewModel.ManagedToolsRoot);
			Assert.Null(viewModel.ManagedToolsRootError);
		}

		[AvaloniaFact]
		public async Task SynchronousSelectionIsNotOverwrittenByPersistedRootInitialization()
		{
			string persistedRoot = CreateDirectory("persisted");
			string selectedRoot = CreateDirectory("selected");
			FileReference configFile = new FileReference(Path.Combine(_tempRoot, "GeneralSettings.json"));
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(configFile);
			Assert.True(config.UpdateSettings(new GeneralSettings { ManagedToolsRoot = persistedRoot }));

			using ServiceProvider services = CreateServices(config);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null!, services));
			Assert.True(viewModel.TryApplyManagedToolsRoot(selectedRoot));
			await viewModel.ManagedToolsRootInitializationTask;

			Assert.Equal(selectedRoot, config.Current.ManagedToolsRoot);
			Assert.Equal(selectedRoot, viewModel.ManagedToolsRoot);
			Assert.Null(viewModel.ManagedToolsRootError);
		}

		[AvaloniaFact]
		public async Task SuccessfulFolderSelectionDoesNotClearPreferenceSaveError()
		{
			string firstRoot = CreateDirectory("first");
			string secondRoot = CreateDirectory("second");
			FileReference configFile = new FileReference(Path.Combine(_tempRoot, "GeneralSettings.json"));
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(configFile);
			Assert.True(config.UpdateSettings(new GeneralSettings { ManagedToolsRoot = firstRoot, AlwaysUseGlobalManagedToolsRoot = false }));

			using ServiceProvider services = CreateServices(config);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null!, services));
			await viewModel.ManagedToolsRootInitializationTask;
			string incomingDirectory = configFile.FullName + ".incoming";
			Directory.CreateDirectory(incomingDirectory);
			viewModel.AlwaysUseGlobalManagedToolsRoot = true;
			Assert.Equal("Unable to save the managed tools preference.", viewModel.ManagedToolsPreferenceError);
			Assert.Null(viewModel.ManagedToolsRootError);

			Directory.Delete(incomingDirectory);
			Assert.True(viewModel.TryApplyManagedToolsRoot(secondRoot));
			Assert.Equal(secondRoot, viewModel.ManagedToolsRoot);
			Assert.Equal("Unable to save the managed tools preference.", viewModel.ManagedToolsPreferenceError);
			Assert.Null(viewModel.ManagedToolsRootError);
		}

		[AvaloniaFact]
		public async Task PersistedLinkRootIsDisplayedWithError()
		{
			string targetRoot = CreateDirectory("persisted-link-target");
			string persistedRoot = Path.Combine(_tempRoot, "persisted-link");
			bool symbolicLinkCreated = false;
			try
			{
				Directory.CreateSymbolicLink(persistedRoot, targetRoot);
				symbolicLinkCreated = true;
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
			}
			Assert.SkipUnless(symbolicLinkCreated, "The current user cannot create symbolic links.");
			FileReference configFile = new FileReference(Path.Combine(_tempRoot, "GeneralSettings.json"));
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(configFile);
			Assert.True(config.UpdateSettings(new GeneralSettings { ManagedToolsRoot = persistedRoot }));

			using ServiceProvider services = CreateServices(config);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null!, services));
			await viewModel.ManagedToolsRootInitializationTask;

			Assert.Equal(persistedRoot, viewModel.ManagedToolsRoot);
			Assert.False(String.IsNullOrEmpty(viewModel.ManagedToolsRootError));
		}

		[AvaloniaFact]
		public async Task ValidSelectionPublishesNormalizedRootAfterTransactionalWrite()
		{
			string root = CreateDirectory("normalized-root");
			FileReference configFile = new FileReference(Path.Combine(_tempRoot, "GeneralSettings.json"));
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(configFile);
			Assert.True(config.UpdateSettings(new GeneralSettings { Theme = AppTheme.Light }));
			GeneralSettings original = config.Current;

			using ServiceProvider services = CreateServices(config);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null!, services));
			await viewModel.ManagedToolsRootInitializationTask;

			Assert.True(await viewModel.TryApplyManagedToolsRootAsync(root + Path.DirectorySeparatorChar));
			Assert.NotSame(original, config.Current);
			Assert.Equal(root, config.Current.ManagedToolsRoot);
			Assert.Equal(root, viewModel.ManagedToolsRoot);
			Assert.Null(viewModel.ManagedToolsRootError);

			JsonConfig<GeneralSettings> reloadedConfig = new JsonConfig<GeneralSettings>(configFile);
			Assert.True(reloadedConfig.LoadSettings());
			Assert.Equal(root, reloadedConfig.Current.ManagedToolsRoot);
		}

		[AvaloniaFact]
		public async Task LatestManagedToolsRootSelectionWinsWhenValidationCompletesOutOfOrder()
		{
			string initialRoot = CreateDirectory("initial");
			string firstRoot = CreateDirectory("first");
			string secondRoot = CreateDirectory("second");
			FileReference configFile = new FileReference(Path.Combine(_tempRoot, "GeneralSettings.json"));
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(configFile);
			Assert.True(config.UpdateSettings(new GeneralSettings { ManagedToolsRoot = initialRoot }));
			TaskCompletionSource firstValidationEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseFirstValidation = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			(bool IsValid, string NormalizedRoot, string? Error) ValidateRoot(string selectedRoot)
			{
				if (String.Equals(selectedRoot, firstRoot, StringComparison.Ordinal))
				{
					firstValidationEntered.TrySetResult();
					releaseFirstValidation.Task.GetAwaiter().GetResult();
				}
				return (true, selectedRoot, null);
			}

			using ServiceProvider services = CreateServices(config);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(
				new SettingsContext(null!, services),
				ManagedToolStorage.ProbeRoot,
				ValidateRoot);
			await viewModel.ManagedToolsRootInitializationTask;

			Task<bool> firstSelection = viewModel.TryApplyManagedToolsRootAsync(firstRoot);
			try
			{
				await firstValidationEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.True(await viewModel.TryApplyManagedToolsRootAsync(secondRoot));
			}
			finally
			{
				releaseFirstValidation.TrySetResult();
			}
			Assert.False(await firstSelection);

			Assert.Equal(secondRoot, config.Current.ManagedToolsRoot);
			Assert.Equal(secondRoot, viewModel.ManagedToolsRoot);
		}

		[Fact]
		public void BuiltInRootNormalizationFailureStillDisplaysBuiltInPath()
		{
			const string BuiltInRoot = "relative-root";

			string displayedRoot = GeneralSettingsViewModel.NormalizeManagedToolsRootForDisplay(BuiltInRoot, out string? error);

			Assert.Equal(BuiltInRoot, displayedRoot);
			Assert.False(String.IsNullOrEmpty(error));
		}

		[AvaloniaFact]
		public async Task BlankPersistedRootDisplaysBuiltInToolsRootWithoutPersistingIt()
		{
			FileReference configFile = new FileReference(Path.Combine(_tempRoot, "GeneralSettings.json"));
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(configFile);
			Assert.True(config.UpdateSettings(new GeneralSettings { ManagedToolsRoot = null }));

			using ServiceProvider services = CreateServices(config);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null!, services));
			await viewModel.ManagedToolsRootInitializationTask;

			Assert.Equal(Path.TrimEndingDirectorySeparator(ToolCatalog.GetToolsDir().FullName), viewModel.ManagedToolsRoot);
			Assert.False(viewModel.CanResetManagedToolsRoot);
			Assert.Null(config.Current.ManagedToolsRoot);
			Assert.Null(viewModel.ManagedToolsRootError);
		}

		[AvaloniaFact]
		public void ManualHordeRefreshResetsExpiredSessionWithoutChangingServerSettings()
		{
			FileReference configFile = new FileReference(Path.Combine(_tempRoot, "GeneralSettings.json"));
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(configFile);
			HordeToolMarketplaceTests.FakeHordeClientProvider provider = new HordeToolMarketplaceTests.FakeHordeClientProvider(
				new HordeToolMarketplaceTests.FakeHordeClient(false),
				new HordeToolMarketplaceTests.FakeHordeClient(true));
			using ServiceProvider services = CreateServices(config, provider);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null!, services));

			viewModel.RefreshConnection();

			Assert.Equal(1, provider.ResetCount);
		}

		[AvaloniaFact]
		public async Task ManualToolUpdateCheckResetsExpiredHordeSession()
		{
			FileReference configFile = new FileReference(Path.Combine(_tempRoot, "GeneralSettings.json"));
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(configFile);
			HordeToolMarketplaceTests.FakeHordeClientProvider provider = new HordeToolMarketplaceTests.FakeHordeClientProvider(
				new HordeToolMarketplaceTests.FakeHordeClient(false),
				new HordeToolMarketplaceTests.FakeHordeClient(true));
			using ServiceProvider services = CreateServices(config, provider);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null!, services));

			await viewModel.CheckForToolUpdatesAsync();

			Assert.Equal(1, provider.ResetCount);
		}

		[AvaloniaFact]
		public void ManualHordeRefreshDoesNotResetAuthenticatedSession()
		{
			FileReference configFile = new FileReference(Path.Combine(_tempRoot, "GeneralSettings.json"));
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(configFile);
			HordeToolMarketplaceTests.FakeHordeClientProvider provider = new HordeToolMarketplaceTests.FakeHordeClientProvider(
				new HordeToolMarketplaceTests.FakeHordeClient(true));
			using ServiceProvider services = CreateServices(config, provider);
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null!, services));

			viewModel.RefreshConnection();

			Assert.Equal(0, provider.ResetCount);
		}

		string CreateDirectory(string name)
		{
			string path = Path.Combine(_tempRoot, name);
			Directory.CreateDirectory(path);
			return path;
		}

		static ServiceProvider CreateServices(JsonConfig<GeneralSettings> config, IHordeClientProvider? hordeClientProvider = null)
		{
			return new ServiceCollection()
				.AddSingleton<IHordeClientProvider>(hordeClientProvider ?? new NullHordeClientProvider())
				.AddSingleton(config)
				.BuildServiceProvider();
		}

	}

	sealed class NullHordeClientProvider : IHordeClientProvider
	{
#pragma warning disable CS0067 // The view model subscribes but this test provider never changes state.
		public event Action? OnStateChanged;
		public event Action? OnAccessTokenStateChanged;
#pragma warning restore CS0067

		public void Reset()
		{
		}

		public IHordeClientRef? GetClientRef() => null;
	}
}
