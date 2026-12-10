// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Input.Platform;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.Threading;
using Avalonia.VisualTree;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class ToolsView : UserControl, IDisposable
	{
		readonly IToolCatalog? _catalog;
		readonly IToolLaunchSettingsService? _launchSettingsService;
		readonly ToolsWindowViewModel? _viewModel;
		readonly ILogger<ToolsView>? _logger;
		readonly JsonConfig<GeneralSettings>? _generalSettings;
		Window? _ownerWindow;
		bool _hasRequestedInitialUpdate;

		public ToolsView()
			: this(null!)
		{ }

		public ToolsView(IServiceProvider serviceProvider)
		{
			InitializeComponent();
			ConfigureRestrictedIcons();
			ConfigureMetadataContent();

			if (serviceProvider != null)
			{
				_catalog = serviceProvider.GetRequiredService<IToolCatalog>();
				_launchSettingsService = serviceProvider.GetRequiredService<IToolLaunchSettingsService>();
				IToolExtensionManager toolExtensionManager = serviceProvider.GetRequiredService<IToolExtensionManager>();
				IToolExtensionCatalog? toolExtensionCatalog = serviceProvider.GetService<IToolExtensionCatalog>();
				IToolboxTelemetry telemetry = serviceProvider.GetRequiredService<IToolboxTelemetry>();
				ToolboxTelemetryEventBuilder telemetryEventBuilder = serviceProvider.GetRequiredService<ToolboxTelemetryEventBuilder>();
				JsonConfig<ToolsSettings> settings = serviceProvider.GetRequiredService<JsonConfig<ToolsSettings>>();
				_generalSettings = serviceProvider.GetService<JsonConfig<GeneralSettings>>();
				_logger = serviceProvider.GetService<ILogger<ToolsView>>();
				ILogger<ToolsWindowViewModel> viewModelLogger = serviceProvider.GetRequiredService<ILogger<ToolsWindowViewModel>>();
				IHordeClientProvider? hordeClientProvider = serviceProvider.GetService<IHordeClientProvider>();
				ToolNoticeService? notices = serviceProvider.GetService<ToolNoticeService>();
				ToolMigrationCoordinator? migrations = serviceProvider.GetService<ToolMigrationCoordinator>();
				_viewModel = new ToolsWindowViewModel(_catalog, toolExtensionManager, toolExtensionCatalog, telemetry, telemetryEventBuilder, settings, viewModelLogger, ShowManagedToolInstallDialogAsync, hordeClientProvider, notices, ShowTerminalLaunchDialogAsync, migrations, ShowHostInstallDialogAsync, CloseToolAsync);
				InitializeMetadata(serviceProvider);
				DataContext = _viewModel;
			}

			AttachedToVisualTree += OnAttachedToVisualTree;
			DetachedFromVisualTree += OnDetachedFromVisualTree;
		}

		partial void InitializeMetadata(IServiceProvider services);
		partial void ConfigureMetadataContent();
		partial void ConfigureRestrictedIcons();
		partial void CreateRestrictedToolNoticeDialog(Window owner, string toolName, ToolNotice notice, ref FAContentDialog? dialog);

		void OnWorkspaceSettingsClick(object? sender, RoutedEventArgs e)
		{
			if (TopLevel.GetTopLevel(this) is SettingsWindow settingsWindow)
			{
				settingsWindow.ShowPage(ToolboxPage.GeneralSettings);
			}
		}

		void OnAttachedToVisualTree(object? sender, Avalonia.VisualTreeAttachmentEventArgs e)
		{
			if (_ownerWindow != null)
			{
				_ownerWindow.Deactivated -= OnOwnerWindowDeactivated;
			}
			_ownerWindow = TopLevel.GetTopLevel(this) as Window;
			if (_ownerWindow != null)
			{
				_ownerWindow.Deactivated += OnOwnerWindowDeactivated;
			}

			// Only request an update on first attach. Re-attaching (e.g. switching back to the
			// Tools tab) would otherwise cancel any in-flight marketplace poll via ToolCatalog's
			// update-event watcher, producing an exception storm and a UI hitch.
			if (!_hasRequestedInitialUpdate)
			{
				_hasRequestedInitialUpdate = true;
				_catalog?.RequestUpdate();
			}
		}

		void OnDetachedFromVisualTree(object? sender, Avalonia.VisualTreeAttachmentEventArgs e)
		{
			if (_ownerWindow != null)
			{
				_ownerWindow.Deactivated -= OnOwnerWindowDeactivated;
				_ownerWindow = null;
			}
		}

		void OnOwnerWindowDeactivated(object? sender, EventArgs e)
		{
			if (DataContext is ToolsWindowViewModel viewModel)
			{
				viewModel.ShowSearchSuggestions = false;
			}
		}

		public void FocusSearch()
		{
			_searchBox.Focus();
		}

		void OnClearSearchClick(object? sender, RoutedEventArgs e)
		{
			if (DataContext is ToolsWindowViewModel viewModel)
			{
				viewModel.SearchText = String.Empty;
				_searchBox.Focus();
			}
		}

		void OnSearchSuggestionClick(object? sender, RoutedEventArgs e)
		{
			if (sender is Control control && control.DataContext is ToolSearchSuggestion suggestion && DataContext is ToolsWindowViewModel viewModel)
			{
				viewModel.ApplySearchSuggestion(suggestion);
			}
		}

		void OnRemoveFilterClick(object? sender, RoutedEventArgs e)
		{
			if (sender is Control control && control.DataContext is ActiveToolFilter filter && DataContext is ToolsWindowViewModel viewModel)
			{
				viewModel.RemoveFilter(filter);
			}
		}

		void OnClearFiltersClick(object? sender, RoutedEventArgs e)
		{
			if (DataContext is ToolsWindowViewModel viewModel)
			{
				viewModel.ClearFilters();
			}
		}

		async void OnToolTappedAsync(object? sender, TappedEventArgs e)
		{
			if (sender is not Border border || border.DataContext is not ToolsWindowItemViewModel item)
			{
				return;
			}

			// Ignore taps that originated from a child Button (e.g. pin or status badge)
			for (Control? v = e.Source as Control; v != null && v != border; v = v.GetVisualParent() as Control)
			{
				if (v is Button)
				{
					return;
				}
			}

			if (DataContext is ToolsWindowViewModel { IsApplyingBulkAction: true })
			{
				return;
			}
			if (item.IsMetadataOnly)
			{
				item.ShowMetadataDetails();
				e.Handled = true;
				return;
			}
			if (!e.KeyModifiers.HasFlag(KeyModifiers.Control))
			{
				item.IsSelected = !item.IsSelected;
				e.Handled = true;
				return;
			}
			if (!border.Classes.Contains("ToolTile"))
			{
				return;
			}
			e.Handled = true;

			try
			{
				item.RefreshProfiles();
				if (item.ShowPlay && item.HasProfiles && !item.ShowRun && !item.IsStatusBadgeClickable && border.ContextFlyout is MenuFlyout flyout)
				{
					flyout.ShowAt(border);
					return;
				}
				if (item.ShowSecondaryBadge)
				{
					border.Opacity = 0.4;
					try
					{
						item.SecondaryBadgeCommand();
					}
					finally
					{
						DispatcherTimer.RunOnce(() => border.Opacity = 1.0, TimeSpan.FromMilliseconds(600));
					}
				}
				else
				{
					border.IsHitTestVisible = false;
					try
					{
						await item.StatusBadgeCommandAsync();
					}
					finally
					{
						border.IsHitTestVisible = true;
					}
				}
			}
			catch (OperationCanceledException ex)
			{
				_logger?.LogDebug(ex, "Tool status action was cancelled for {ToolId}", item.Item.Id);
			}
			catch (Exception ex)
			{
				_logger?.LogError(ex, "Failed to run tool status action for {ToolId}", item.Item.Id);
			}
		}

		internal async Task ShowTerminalLaunchDialogAsync(IToolProfileCatalogItem item)
		{
			Window? owner = TopLevel.GetTopLevel(this) as Window;
			if (owner == null)
			{
				_logger?.LogWarning("Cannot show the terminal launch dialog without a window owner");
				return;
			}
			try
			{
				using TerminalLaunchDialog dialog = new TerminalLaunchDialog(item, _logger, _launchSettingsService);
				await dialog.ShowDialog(owner);
			}
			catch (OperationCanceledException)
			{
			}
			catch (Exception exception)
			{
				_logger?.LogWarning(exception, "Unable to show the terminal launch dialog for {ToolId}", item.Id);
				try
				{
					await new FAContentDialog { Title = "Unable to open terminal launch", Content = "The launch dialog could not be opened. No command was started.", CloseButtonText = "Close" }.ShowAsync(owner);
				}
				catch (Exception dialogException)
				{
					_logger?.LogWarning(dialogException, "Unable to show the terminal launch error");
				}
			}
		}

		internal async Task<ManagedToolInstallRequest?> ShowManagedToolInstallDialogAsync(IToolCatalogItem item)
		{
			string? globalRoot = _generalSettings?.Current.ManagedToolsRoot;
			if (String.IsNullOrWhiteSpace(globalRoot))
			{
				globalRoot = ToolCatalog.GetToolsDir().FullName;
			}

			string? initialRoot = item.ManagedToolsRoot;
			if (String.IsNullOrWhiteSpace(initialRoot))
			{
				initialRoot = globalRoot;
			}
			if (_generalSettings?.Current.AlwaysUseGlobalManagedToolsRoot == true)
			{
				return new ManagedToolInstallRequest(initialRoot);
			}

			Window? owner = TopLevel.GetTopLevel(this) as Window;
			if (owner == null)
			{
				_logger?.LogWarning("Cannot show the managed tool install dialog because the tools view has no window owner.");
				return null;
			}

			return await ManagedToolInstallDialog.ShowAsync(owner, item, initialRoot, globalRoot: globalRoot, logger: _logger);
		}

		void OnListViewClick(object? sender, RoutedEventArgs e)
		{
			if (_viewModel != null)
			{
				_viewModel.IsGridView = false;
			}
		}

		void OnGridViewClick(object? sender, RoutedEventArgs e)
		{
			if (_viewModel != null)
			{
				_viewModel.IsGridView = true;
			}
		}

		void OnRefreshClick(object? sender, RoutedEventArgs e)
		{
			if (DataContext is ToolsWindowViewModel viewModel)
			{
				viewModel.Refresh();
			}
		}

		void OnToolPlayClick(object? sender, RoutedEventArgs e)
		{
			e.Handled = true;
			if (sender is not Button button || button.DataContext is not ToolsWindowItemViewModel item)
			{
				return;
			}

			item.RefreshProfiles();
			if (!item.ShowPlay)
			{
				return;
			}
			if (item.ShowRun)
			{
				item.Run();
			}
			else if (item.HasProfiles && button.Parent is Panel panel)
			{
				foreach (Control child in panel.Children)
				{
					if (child is Button overflowButton && overflowButton.Flyout is MenuFlyout flyout)
					{
						flyout.ShowAt(overflowButton);
						break;
					}
				}
			}
		}

		void OnToolMenuOpening(object? sender, EventArgs e)
		{
			if (sender is not MenuFlyout flyout || flyout.Target?.DataContext is not ToolsWindowItemViewModel item)
			{
				return;
			}

			item.RefreshProfiles();
			for (int index = flyout.Items.Count - 1; index >= 0; index--)
			{
				if (flyout.Items[index] is Control control && control.Classes.Contains("ProfileMenuEntry"))
				{
					flyout.Items.RemoveAt(index);
				}
			}
			if (!item.HasProfiles)
			{
				return;
			}

			int profileIndex = 0;
			foreach (ProfileItemViewModel profile in item.Profiles)
			{
				MenuItem menuItem = new MenuItem
				{
					Header = new TextBlock
					{
						Text = profile.Name,
						TextWrapping = TextWrapping.NoWrap
					},
					DataContext = profile,
					ToggleType = MenuItemToggleType.Radio,
					GroupName = item.Item.Id.ToString(),
					IsChecked = profile.IsSelected,
					IsEnabled = profile.IsEnabled
				};
				AutomationProperties.SetName(menuItem, profile.Name);
				menuItem.Classes.Add("ProfileMenuEntry");
				menuItem.Click += OnProfileSelectClickAsync;
				flyout.Items.Insert(profileIndex++, menuItem);
			}
			if (profileIndex == 0)
			{
				MenuItem unavailableItem = new MenuItem
				{
					Header = "Selected profile is unavailable",
					IsEnabled = false
				};
				unavailableItem.Classes.Add("ProfileMenuEntry");
				flyout.Items.Insert(profileIndex++, unavailableItem);
			}
			Separator separator = new Separator();
			separator.Classes.Add("ProfileMenuEntry");
			flyout.Items.Insert(profileIndex, separator);
		}

		async void OnDiscardInterruptedInstallationClickAsync(object? sender, RoutedEventArgs e)
		{
			if (sender is not MenuItem { DataContext: ToolsWindowItemViewModel item }
				|| !item.ShowDiscardInterruptedInstallation
				|| TopLevel.GetTopLevel(this) is not Window owner)
			{
				return;
			}

			try
			{
				FAContentDialog dialog = new FAContentDialog
				{
					Title = $"Discard the interrupted {item.Name} installation?",
					Content = item.DiscardInterruptedInstallationPrompt,
					PrimaryButtonText = "Discard installation",
					CloseButtonText = "Cancel",
				};
				if (await dialog.ShowAsync(owner) == FAContentDialogResult.Primary)
				{
					await item.DiscardInterruptedInstallationAsync();
				}
			}
			catch (Exception ex)
			{
				_logger?.LogWarning(ex, "Unable to discard the interrupted installation of {ToolId}", item.Item.Id);
				FAContentDialog errorDialog = new FAContentDialog
				{
					Title = "Unable to discard the interrupted installation",
					Content = item.GetRecoveryFailureMessage(ex),
					CloseButtonText = "Close",
				};
				try
				{
					await errorDialog.ShowAsync(owner);
				}
				catch (Exception dialogException)
				{
					_logger?.LogWarning(dialogException, "Unable to show the installation recovery error dialog");
				}
			}
		}

		async void OnRemoveWithoutUninstallCommandClickAsync(object? sender, RoutedEventArgs e)
		{
			if (sender is not MenuItem { DataContext: ToolsWindowItemViewModel item }
				|| item.Item.Current is not CurrentToolDeploymentInfo expectedDeployment
				|| !item.ShowRemoveWithoutUninstallCommand
				|| TopLevel.GetTopLevel(this) is not Window owner)
			{
				return;
			}

			try
			{
				FAContentDialog dialog = new FAContentDialog
				{
					Title = $"Remove {item.Name} without running its uninstall command?",
					Content = item.RemoveWithoutUninstallCommandPrompt,
					PrimaryButtonText = "Remove",
					CloseButtonText = "Cancel",
					DefaultButton = FAContentDialogButton.Close,
				};
				if (await dialog.ShowAsync(owner) == FAContentDialogResult.Primary)
				{
					await item.RemoveWithoutUninstallCommandAsync(expectedDeployment);
				}
			}
			catch (Exception ex)
			{
				_logger?.LogWarning(ex, "Unable to remove {ToolId} without its uninstall command", item.Item.Id);
				FAContentDialog errorDialog = new FAContentDialog
				{
					Title = "Unable to remove the tool",
					Content = item.GetRecoveryFailureMessage(ex),
					CloseButtonText = "Close",
				};
				try
				{
					await errorDialog.ShowAsync(owner);
				}
				catch (Exception dialogException)
				{
					_logger?.LogWarning(dialogException, "Unable to show the installation recovery error dialog");
				}
			}
		}

		async void OnForgetInstallationClickAsync(object? sender, RoutedEventArgs e)
		{
			if (sender is not MenuItem { DataContext: ToolsWindowItemViewModel item }
				|| item.Item.Current is not CurrentToolDeploymentInfo expectedDeployment
				|| !item.ShowForgetInstallation
				|| TopLevel.GetTopLevel(this) is not Window owner)
			{
				return;
			}

			try
			{
				FAContentDialog dialog = new FAContentDialog
				{
					Title = $"Forget {item.Name} installation?",
					Content = $"The recorded installation folder is missing: {item.Item.ManagedToolsRoot}. This clears Toolbox's installation record so you can install again in a new location. It does not run an uninstaller. If the tool installed an application elsewhere, remove that application separately.",
					PrimaryButtonText = "Forget installation",
					CloseButtonText = "Cancel",
				};
				if (await dialog.ShowAsync(owner) == FAContentDialogResult.Primary)
				{
					await item.ForgetInstallationAsync(expectedDeployment);
				}
			}
			catch (Exception ex)
			{
				_logger?.LogWarning(ex, "Unable to forget installation for {ToolId}", item.Item.Id);
				FAContentDialog errorDialog = new FAContentDialog
				{
					Title = "Unable to forget installation",
					Content = "The installation changed or the record could not be saved. Refresh the tool list and try again.",
					CloseButtonText = "Close",
				};
				try
				{
					await errorDialog.ShowAsync(owner);
				}
				catch (Exception dialogException)
				{
					_logger?.LogWarning(dialogException, "Unable to show the installation recovery error dialog");
				}
			}
		}

		async void OnOwnerRetryInstallClickAsync(object? sender, RoutedEventArgs e)
		{
			if (sender is MenuItem { DataContext: ToolsWindowItemViewModel item } && item.ShowOwnerRetryInstall
				&& item.Item.ToolOwned is ToolOwnedToolInfo owned)
			{
				await ConfirmOwnerOperationAsync(item, owned, ExternalToolOperationKind.Install, $"Install {item.Name} again?",
					$"Toolbox could not confirm that the earlier {owned.OwnerName} setup finished. Before you continue, check that no setup window or browser page from it is still open.",
					"Install again");
			}
		}

		async void OnOwnerRemoveClickAsync(object? sender, RoutedEventArgs e)
		{
			if (sender is MenuItem { DataContext: ToolsWindowItemViewModel item } && item.ShowOwnerRemove && item.CanRemove
				&& item.Item.ToolOwned is ToolOwnedToolInfo owned)
			{
				string retryWarning = owned.Operation?.Status is ExternalToolOperationStatus.Unknown or ExternalToolOperationStatus.HandoffOpened
					? $" Toolbox could not confirm that the earlier {owned.OwnerName} operation finished. Check that it is no longer running."
					: String.Empty;
				await ConfirmOwnerOperationAsync(item, owned, ExternalToolOperationKind.Remove, $"Uninstall {item.Name}?",
					$"This runs the {owned.OwnerName} uninstaller, which decides what is removed, including any user data. Toolbox does not delete files itself and checks the installation afterward.{retryWarning}",
					"Uninstall");
			}
		}

		// The confirmed snapshot goes with the request, so the catalog rejects it if the tool changed while the dialog was open.
		async Task ConfirmOwnerOperationAsync(ToolsWindowItemViewModel item, ToolOwnedToolInfo confirmed, ExternalToolOperationKind kind, string title, string content, string primaryButtonText)
		{
			if (kind == ExternalToolOperationKind.Install && confirmed.RequiresInstallPlan)
			{
				await ShowHostInstallDialogAsync(item.Item);
				return;
			}
			if (TopLevel.GetTopLevel(this) is not Window owner)
			{
				return;
			}

			try
			{
				FAContentDialog dialog = new FAContentDialog
				{
					Title = title,
					Content = content,
					PrimaryButtonText = primaryButtonText,
					CloseButtonText = "Cancel",
				};
				if (await dialog.ShowAsync(owner) != FAContentDialogResult.Primary || item.RequestOwnerOperation(confirmed, kind))
				{
					return;
				}
				FAContentDialog rejectedDialog = new FAContentDialog
				{
					Title = "Unable to continue",
					Content = "The tool changed or an owner operation is already running. Review the tool's current status and try again.",
					CloseButtonText = "Close",
				};
				await rejectedDialog.ShowAsync(owner);
			}
			catch (Exception ex)
			{
				_logger?.LogWarning(ex, "Unable to request owner operation {Intent} for {ToolId}", kind, item.Item.Id);
			}
		}

		internal Task<bool> ShowHostInstallDialogAsync(IToolCatalogItem item, bool isUpdate = false)
		{
			return TopLevel.GetTopLevel(this) is Window owner
				? ShowHostInstallDialogAsync(owner, item, isUpdate) : Task.FromResult(false);
		}

		internal static async Task<bool> ShowHostInstallDialogAsync(Window owner, IToolCatalogItem item, bool isUpdate = false)
		{
			string action = isUpdate ? "Update" : "Install";
			using CancellationTokenSource preparationCancellation = new CancellationTokenSource();
			CancellationToken preparationToken = preparationCancellation.Token;
			FAContentDialog dialog = new FAContentDialog
			{
				Title = $"{action} {item.Name}?",
				Content = new StackPanel
				{
					Spacing = 12,
					Children =
					{
						new TextBlock { Text = isUpdate ? "Checking update..." : "Checking installation..." },
						new ProgressBar { IsIndeterminate = true, MinWidth = 280 },
					},
				},
				PrimaryButtonText = action,
				IsPrimaryButtonEnabled = false,
				CloseButtonText = "Cancel",
				DefaultButton = FAContentDialogButton.Close,
			};
			void CancelPreparation(object? sender, EventArgs args) => preparationCancellation.Cancel();
			owner.Closed += CancelPreparation;
			dialog.Closed += CancelPreparation;
			try
			{
				Task<FAContentDialogResult> result = dialog.ShowAsync(owner);
				ExternalHostInstallPlan? plan;
				try
				{
					Task<ExternalHostInstallPlan?> preparation = Task.Run(() => isUpdate ? item.PrepareHostUpdateAsync(preparationToken)
						: item.PrepareHostInstallAsync(preparationToken), preparationToken);
					plan = await preparation.WaitAsync(preparationToken);
				}
				catch (OperationCanceledException) when (preparationCancellation.IsCancellationRequested)
				{
					return false;
				}
				catch (Exception exception)
				{
					dialog.Title = exception is ExternalHostInstallRefusedException { AlreadyUpToDate: true } ? "Up to date"
						: isUpdate ? "Unable to prepare update" : "Unable to prepare installation";
					dialog.Content = exception is ExternalHostInstallRefusedException ? exception.Message
						: "Toolbox could not verify the official source or installation prerequisites. Recheck your connection and the tool's status, then try again.";
					dialog.PrimaryButtonText = String.Empty;
					dialog.CloseButtonText = "Close";
					await result;
					return false;
				}
				if (result.IsCompleted || preparationCancellation.IsCancellationRequested)
				{
					return false;
				}
				if (plan == null)
				{
					dialog.Title = isUpdate ? "Update plan unavailable" : "Installation plan unavailable";
					dialog.Content = "Refresh the tool's status or open its owner's setup guidance.";
					dialog.PrimaryButtonText = String.Empty;
					dialog.CloseButtonText = "Close";
					await result;
					return false;
				}
				ExternalToolOperation? previous = item.ToolOwned?.Operation;
				Guid? confirmedPrevious = previous?.Status is ExternalToolOperationStatus.Unknown or ExternalToolOperationStatus.HandoffOpened ? previous.Id : null;
				StackPanel content = new StackPanel { Spacing = 12, MaxWidth = 580 };
				content.Children.Add(new TextBlock { Text = plan.ConfirmationSummary, TextWrapping = TextWrapping.Wrap });
				if (plan.HasVerifiedArtifactSource)
				{
					TextBlock sourceStatus = new TextBlock { Name = "HostVerifiedSource", Text = "✓ Official source verified", TextWrapping = TextWrapping.Wrap };
					sourceStatus.Bind(TextBlock.ForegroundProperty, sourceStatus.GetResourceObservable("SystemFillColorSuccessBrush"));
					AutomationProperties.SetName(sourceStatus, "Official source verified");
					content.Children.Add(sourceStatus);
					TextBlock downloadStatus = new TextBlock
					{
						Name = "HostDownloadVerification", Text = plan.DownloadVerificationSummary, TextWrapping = TextWrapping.Wrap,
					};
					if (plan.DownloadVerificationUnavailable)
					{
						downloadStatus.Bind(TextBlock.ForegroundProperty, downloadStatus.GetResourceObservable("SystemFillColorCautionBrush"));
					}
					AutomationProperties.SetName(downloadStatus, plan.DownloadVerificationSummary);
					content.Children.Add(downloadStatus);
				}
				if (confirmedPrevious != null)
				{
					content.Children.Add(new TextBlock { Text = "The earlier operation is unverified. Confirm that its setup has stopped before retrying.", TextWrapping = TextWrapping.Wrap });
				}
				content.Children.Add(new Expander
				{
					Header = "Details",
					Content = new TextBlock { Text = plan.ConfirmationDetails, TextWrapping = TextWrapping.Wrap },
				});
				dialog.Content = new ScrollViewer { MaxHeight = 420, Content = content };
				dialog.IsPrimaryButtonEnabled = plan.CanInstall;
				if (await result != FAContentDialogResult.Primary)
				{
					return false;
				}
				if (isUpdate && item.RuntimeStatus == ToolRuntimeStatus.Running && !await CloseToolAsync(owner, item, logger: null))
				{
					return false;
				}
				return await item.RequestHostInstallAsync(plan, confirmedPrevious);
			}
			finally
			{
				owner.Closed -= CancelPreparation;
				dialog.Closed -= CancelPreparation;
				dialog.Hide();
			}
		}

		async void OnProfileSelectClickAsync(object? sender, RoutedEventArgs e)
		{
			if (sender is not MenuItem menuItem || menuItem.DataContext is not ProfileItemViewModel profile)
			{
				return;
			}

			try
			{
				profile.Select();
			}
			catch (Exception ex)
			{
				_logger?.LogWarning(ex, "Unable to save the selected launch profile {ProfileId}", profile.Id);
				if (TopLevel.GetTopLevel(this) is Window owner)
				{
					FAContentDialog dialog = new FAContentDialog
					{
						Title = "Unable to select profile",
						Content = "The profile may no longer be available, or your selection could not be saved. Open the tool menu and try again.",
						CloseButtonText = "Close"
					};
					try
					{
						await dialog.ShowAsync(owner);
					}
					catch (Exception dialogException)
					{
						_logger?.LogWarning(dialogException, "Unable to show the profile selection error dialog");
					}
				}
			}
		}

		internal FAContentDialog? CreateRestrictedToolNoticeDialog(Window owner, string toolName, ToolNotice notice)
		{
			FAContentDialog? dialog = null;
			CreateRestrictedToolNoticeDialog(owner, toolName, notice, ref dialog);
			return dialog;
		}

		async void OnToolNoticeClickAsync(object? sender, RoutedEventArgs e)
		{
			e.Handled = true;
			if (TryGetToolItem(sender, out ToolsWindowItemViewModel item) && item.Notice is ToolNotice notice && TopLevel.GetTopLevel(this) is Window owner)
			{
				try
				{
					FAContentDialog? dialog = CreateRestrictedToolNoticeDialog(owner, item.Name, notice);
					if (dialog != null)
					{
						await dialog.ShowAsync(owner);
					}
					else
					{
						await ToolNoticeDialog.ShowAsync(owner, item.Name, notice);
					}
				}
				catch (Exception ex)
				{
					_logger?.LogWarning(ex, "Unable to show the notice for tool {ToolId}", item.Item.Id);
				}
			}
		}

		async void OnAdditionalArgumentsClickAsync(object? sender, RoutedEventArgs e)
		{
			await RunAdditionalArgumentsEditorAsync(async () =>
			{
				if (TryGetToolItem(sender, out ToolsWindowItemViewModel item) && _launchSettingsService != null)
				{
					AdditionalArgumentsWindow editor = new AdditionalArgumentsWindow(_launchSettingsService, item.Item.Id, item.Name, _logger);

					Window? parentWindow = TopLevel.GetTopLevel(this) as Window;
					if (parentWindow != null)
					{
						await editor.ShowDialog(parentWindow);
					}
					else
					{
						editor.Show();
					}
				}
			});
		}

		internal async Task RunAdditionalArgumentsEditorAsync(Func<Task> showEditorAsync)
		{
			try
			{
				await showEditorAsync();
			}
			catch (Exception ex)
			{
				_logger?.LogWarning(ex, "Failed to show the additional arguments editor: {Message}", ex.Message);
			}
		}

		static bool TryGetToolItem(object? sender, out ToolsWindowItemViewModel item)
		{
			item = null!;
			for (Control? control = sender as Control; control != null; control = control.Parent as Control)
			{
				if (control.DataContext is ToolsWindowItemViewModel toolItem)
				{
					item = toolItem;
					return true;
				}
			}
			return false;
		}

		async void OnCopyToolExtensionIdClickAsync(object? sender, RoutedEventArgs e)
		{
			if (TryGetToolExtensionItem(sender, out ToolExtensionItemViewModel item))
			{
				await CopyToClipboardAsync(item.ExtensionIdText);
			}
		}

		async void OnCopyToolExtensionLinkClickAsync(object? sender, RoutedEventArgs e)
		{
			if (TryGetToolExtensionItem(sender, out ToolExtensionItemViewModel item))
			{
				await CopyToClipboardAsync(item.CopyLinkText);
			}
		}

		static bool TryGetToolExtensionItem(object? sender, out ToolExtensionItemViewModel item)
		{
			item = null!;
			for (Control? control = sender as Control; control != null; control = control.Parent as Control)
			{
				if (control.DataContext is ToolExtensionItemViewModel toolExtensionItem)
				{
					item = toolExtensionItem;
					return true;
				}
			}
			return false;
		}

		async Task CopyToClipboardAsync(string? text)
		{
			if (String.IsNullOrWhiteSpace(text))
			{
				return;
			}

			TopLevel? topLevel = TopLevel.GetTopLevel(this);
			if (topLevel?.Clipboard != null)
			{
				try
				{
					await topLevel.Clipboard.SetTextAsync(text);
				}
				catch (Exception ex)
				{
					_logger?.LogWarning(ex, "Failed to copy tool extension text to clipboard: {Message}", ex.Message);
				}
			}
		}

		public void SelectSourceFilter(ToolSourceKind kind)
		{
			_viewModel?.SelectSourceFilter(kind);
		}

		public void ShowTool(IToolCatalogItem item)
		{
			_viewModel?.ShowTool(item);
		}

		public void Dispose()
		{
			_viewModel?.Dispose();
		}
	}
}
