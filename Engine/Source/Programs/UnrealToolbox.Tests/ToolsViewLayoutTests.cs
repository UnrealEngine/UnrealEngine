// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Presenters;
using Avalonia.Controls.Primitives;
using Avalonia.Controls.Templates;
using Avalonia.Headless;
using Avalonia.Headless.XUnit;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.LogicalTree;
using Avalonia.Media;
using Avalonia.Styling;
using Avalonia.VisualTree;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using FluentAvalonia.Styling;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.DependencyInjection;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class ToolsViewLayoutTests
	{
		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void InstallButtonUsesBuildIconAndExistingInstallFlow(bool gridView)
		{
			LayoutToolCatalogItem item = CreateInstallableToolItem("install-button");
			using ToolsWindowItemViewModel toolItem = new ToolsWindowItemViewModel(item, new LayoutToolCatalog());
			using ToolsView toolsView = new ToolsView();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel { IsGridView = gridView };
			viewModel.FilteredItems.Add(toolItem);
			toolsView.DataContext = viewModel;
			Window? window = null;

			try
			{
				window = ShowWindow(toolsView);
				Button button = Assert.Single(toolsView.GetVisualDescendants().OfType<Button>(),
					candidate => candidate.Classes.Contains("InstallActionButton") && candidate.IsEffectivelyVisible);
				Assert.Equal("Install " + toolItem.Name, AutomationProperties.GetName(button));
				Assert.Equal("Install", ToolTip.GetTip(button));
				Assert.True(button.IsEnabled);
				ContentControl iconHost = Assert.IsType<ContentControl>(button.Content);
				Assert.Same(toolsView.Resources["InstallIconTemplate"], iconHost.ContentTemplate);
				button.Foreground = Brushes.Magenta;
				ContentControl searchIcon = Assert.IsType<ContentControl>(toolsView.FindControl<ContentControl>("_searchIcon"));
				if (searchIcon.Content is PathIcon)
				{
					PathIcon icon = Assert.Single(iconHost.GetVisualDescendants().OfType<PathIcon>());
					Assert.NotNull(icon.Data);
					ResourceDictionary icons = Assert.IsType<ResourceDictionary>(Avalonia.Markup.Xaml.AvaloniaXamlLoader.Load(
						new Uri("avares://Eds.Avalonia/Icons/EdsIcons.axaml"), null));
					Geometry expectedIcon = Assert.IsAssignableFrom<Geometry>(icons["EdsIconArrowDownToBracket"]);
					Assert.Equal(expectedIcon.ToString(), icon.Data.ToString());
					Assert.Equal(new Size(16, 16), icon.Bounds.Size);
					Assert.Equal(button.Foreground, icon.Foreground);
				}
				else
				{
					FASymbolIcon icon = Assert.Single(iconHost.GetVisualDescendants().OfType<FASymbolIcon>());
					Assert.Equal(FASymbol.Download, icon.Symbol);
					Assert.Equal(new Size(16, 16), icon.Bounds.Size);
					Assert.Equal(button.Foreground, icon.Foreground);
				}

				Tap(window, button);
				Assert.Equal(1, item.InstallCalls);

				// A cached listing must not permit installation before its source reconnects.
				item.IsInstallReady = false;
				item.RaiseChanged();
				window.UpdateLayout();
				Assert.True(button.IsEffectivelyVisible);
				Assert.False(button.IsEnabled);
				Assert.Equal("Connecting to tool source", ToolTip.GetTip(button));
				Tap(window, button);
				Assert.Equal(1, item.InstallCalls);

				item.Current = new CurrentToolDeploymentInfo(
					item.Latest!.Id, "2.0", new DirectoryReference(Path.GetTempPath()), new ToolConfig());
				item.RaiseChanged();
				window.UpdateLayout();
				Assert.False(button.IsEffectivelyVisible);
			}
			finally
			{
				window?.Close();
			}
		}

		[AvaloniaTheory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public async Task MissingInstallationMenuRequiresConfirmationAndRestoresInstall(bool gridView, bool confirm)
		{
			LayoutToolCatalogItem item = CreateInstallableToolItem("missing-installation");
			item.Current = new CurrentToolDeploymentInfo(item.Latest!.Id, "1.0", null, new ToolConfig());
			CurrentToolDeploymentInfo expected = item.Current;
			item.LifecycleError = "The managed tools folder is missing.";
			item.CanForgetInstallation = true;
			using ToolsWindowItemViewModel toolItem = new ToolsWindowItemViewModel(item, new LayoutToolCatalog());
			using ToolsView toolsView = new ToolsView();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel { IsGridView = gridView };
			viewModel.FilteredItems.Add(toolItem);
			toolsView.DataContext = viewModel;
			Window? window = null;
			MenuFlyout? menu = null;
			FAContentDialog? dialog = null;
			try
			{
				window = ShowWindow(toolsView);
				Button overflow = Assert.Single(toolsView.GetVisualDescendants().OfType<Button>(),
					button => button.Classes.Contains("OverflowButton") && button.IsEffectivelyVisible);
				menu = Assert.IsType<MenuFlyout>(overflow.Flyout);
				menu.ShowAt(overflow);
				MenuItem forget = Assert.Single(menu.Items.OfType<MenuItem>(), entry => entry.Header as string == "Forget installation...");
				Assert.True(forget.IsVisible);
				Assert.False(toolItem.ShowRemove);
				menu.Hide();
				forget.DataContext = toolItem;
				forget.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(MenuItem.ClickEvent));
				await Avalonia.Threading.Dispatcher.UIThread.InvokeAsync(() => { }, Avalonia.Threading.DispatcherPriority.Background);
				dialog = Assert.Single(window.GetVisualDescendants().OfType<FAContentDialog>());
				Assert.Contains("does not run an uninstaller", Assert.IsType<string>(dialog.Content));
				Assert.Equal(0, item.ForgetCalls);
				TaskCompletionSource closed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				dialog.Closed += (_, _) => closed.TrySetResult();
				dialog.Hide(confirm ? FAContentDialogResult.Primary : FAContentDialogResult.None);
				await closed.Task.WaitAsync(TimeSpan.FromSeconds(5));
				await Avalonia.Threading.Dispatcher.UIThread.InvokeAsync(() => { }, Avalonia.Threading.DispatcherPriority.Background);
				if (confirm)
				{
					await item.ForgetCompletion.Task.WaitAsync(TimeSpan.FromSeconds(5));
					Assert.Same(expected, item.ForgottenDeployment);
					Assert.True(toolItem.ShowAdd);
					Assert.True(toolItem.CanInstall);
					Assert.False(toolItem.ShowForgetInstallation);
				}
				else
				{
					Assert.Equal(0, item.ForgetCalls);
					Assert.Same(expected, item.Current);
				}
			}
			finally
			{
				dialog?.Hide();
				menu?.Hide();
				window?.Close();
			}
		}

		[AvaloniaTheory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public void RecoveryMenuBindsOnlyTheAvailableAction(bool gridView, bool retrySaving)
		{
			LayoutToolCatalogItem item = CreateInstallableToolItem("recoverable-installation");
			item.LifecycleError = "Storage unavailable.";
			item.CanRetrySaving = retrySaving;
			item.CanRecheckLocation = !retrySaving;
			using ToolsWindowItemViewModel toolItem = new ToolsWindowItemViewModel(item, new LayoutToolCatalog());
			using ToolsView toolsView = new ToolsView();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel { IsGridView = gridView };
			viewModel.FilteredItems.Add(toolItem);
			toolsView.DataContext = viewModel;
			Window? window = null;
			MenuFlyout? menu = null;
			try
			{
				window = ShowWindow(toolsView);
				Button overflow = Assert.Single(toolsView.GetVisualDescendants().OfType<Button>(),
					button => button.Classes.Contains("OverflowButton") && button.IsEffectivelyVisible);
				menu = Assert.IsType<MenuFlyout>(overflow.Flyout);
				menu.ShowAt(overflow);
				MenuItem save = Assert.Single(menu.Items.OfType<MenuItem>(), entry => entry.Header as string == "Retry saving");
				MenuItem recheck = Assert.Single(menu.Items.OfType<MenuItem>(), entry => entry.Header as string == "Recheck location");
				Assert.Equal(retrySaving, save.IsVisible);
				Assert.Equal(!retrySaving, recheck.IsVisible);
				MenuItem action = retrySaving ? save : recheck;
				Assert.NotNull(action.Command);
				Assert.True(action.Command.CanExecute(null));
				action.Command.Execute(null);
				Assert.Equal(action.Header, item.RecoveryAction);
				Assert.Equal(0, item.InstallCalls);
			}
			finally
			{
				menu?.Hide();
				window?.Close();
			}
		}
		[AvaloniaFact]
		public void SearchSuggestionsDismissWhenClickingOutsideOrWindowDeactivates()
		{
			using ToolsView toolsView = new ToolsView();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel();
			toolsView.DataContext = viewModel;
			Window? window = null;

			try
			{
				window = ShowWindow(toolsView);
				Popup searchSuggestions = Assert.IsType<Popup>(toolsView.FindControl<Popup>("_searchSuggestions"));
				Button listViewControl = Assert.IsType<Button>(toolsView.FindControl<Button>("_listViewButton"));
				viewModel.SearchSuggestions.Add(new ToolSearchSuggestion("Example", "TOOLS", "Installed", false));
				viewModel.ShowSearchSuggestions = true;
				window.UpdateLayout();

				Assert.True(searchSuggestions.IsLightDismissEnabled);
				Assert.True(searchSuggestions.IsOpen);
				Tap(window, listViewControl);

				Assert.False(searchSuggestions.IsOpen);
				Assert.False(viewModel.ShowSearchSuggestions);

				viewModel.ShowSearchSuggestions = true;
				Assert.True(searchSuggestions.IsOpen);
				Avalonia.Platform.IWindowBaseImpl platformWindow = Assert.IsAssignableFrom<Avalonia.Platform.IWindowBaseImpl>(window.PlatformImpl);
				PropertyInfo deactivatedProperty = Assert.IsAssignableFrom<PropertyInfo>(typeof(Avalonia.Platform.IWindowBaseImpl).GetProperty("Deactivated", BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic));
				Action deactivated = Assert.IsAssignableFrom<Action>(deactivatedProperty.GetValue(platformWindow));
				deactivated();

				Assert.False(searchSuggestions.IsOpen);
				Assert.False(viewModel.ShowSearchSuggestions);
			}
			finally
			{
				window?.Close();
			}
		}

		[AvaloniaFact]
		public void ToolbarRefreshClickRequestsCatalogAndShowsProgressUntilCatalogUpdates()
		{
			LayoutToolCatalog catalog = new LayoutToolCatalog();
			using ToolsView toolsView = new ToolsView();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog);
			toolsView.DataContext = viewModel;
			Window? window = null;

			try
			{
				window = ShowWindow(toolsView);
				Button refreshControl = Assert.IsType<Button>(toolsView.FindControl<Button>("_refreshButton"));
				ContentControl refreshIcon = Assert.IsType<ContentControl>(toolsView.FindControl<ContentControl>("_refreshIcon"));
				Control refreshProgress = Assert.IsAssignableFrom<Control>(toolsView.FindControl<Control>("_refreshProgress"));

				Assert.True(refreshIcon.IsVisible);
				Assert.False(refreshProgress.IsVisible);
				Tap(window, refreshControl);

				Assert.Equal(1, catalog.RequestUpdateCount);
				Assert.True(viewModel.IsRefreshing);
				Assert.False(refreshIcon.IsVisible);
				Assert.True(refreshProgress.IsVisible);

				catalog.RaiseItemsChanged();

				Assert.False(viewModel.IsRefreshing);
				Assert.True(refreshIcon.IsVisible);
				Assert.False(refreshProgress.IsVisible);
			}
			finally
			{
				window?.Close();
			}
		}

		[AvaloniaFact]
		public void ActiveFiltersFlowBesideRefreshAndWrapWhenToolbarSpaceRunsOut()
		{
			using ToolsView toolsView = new ToolsView();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel();
			toolsView.DataContext = viewModel;
			Window? window = null;

			try
			{
				window = ShowWindow(toolsView);
				Grid resultsSurface = Assert.IsType<Grid>(toolsView.FindControl<Grid>("_resultsSurface"));
				double resultsTopWithoutFilters = GetVerticalOffset(resultsSurface, toolsView);
				viewModel.SelectedStatusIndex = 2;
				window.UpdateLayout();

				Button refreshControl = Assert.IsType<Button>(toolsView.FindControl<Button>("_refreshButton"));
				ItemsControl activeFilters = Assert.IsType<ItemsControl>(toolsView.FindControl<ItemsControl>("_activeFilters"));
				Button clearFilters = Assert.IsType<Button>(toolsView.FindControl<Button>("_clearFilters"));
				Button filterChip = Assert.Single(activeFilters.GetVisualDescendants().OfType<Button>());
				double refreshCenter = GetVerticalOffset(refreshControl, toolsView) + refreshControl.Bounds.Height / 2;
				double filterCenter = GetVerticalOffset(filterChip, toolsView) + filterChip.Bounds.Height / 2;
				double clearCenter = GetVerticalOffset(clearFilters, toolsView) + clearFilters.Bounds.Height / 2;

				Assert.Equal(26, filterChip.Bounds.Height);
				Assert.Equal(26, clearFilters.Bounds.Height);
				Assert.Equal(resultsTopWithoutFilters, GetVerticalOffset(resultsSurface, toolsView));
				Assert.InRange(Math.Abs(filterCenter - refreshCenter), 0, 1);
				Assert.InRange(Math.Abs(clearCenter - refreshCenter), 0, 1);

				toolsView.Width = 420;
				window.UpdateLayout();

				Assert.True(
					GetVerticalOffset(filterChip, toolsView) >= GetVerticalOffset(refreshControl, toolsView) + refreshControl.Bounds.Height,
					$"Filter top {GetVerticalOffset(filterChip, toolsView)}, refresh bottom {GetVerticalOffset(refreshControl, toolsView) + refreshControl.Bounds.Height}, window width {window.Bounds.Width}, view width {toolsView.Bounds.Width}");
			}
			finally
			{
				window?.Close();
			}
		}

		[AvaloniaTheory]
		[InlineData(false, false, false)]
		[InlineData(false, false, true)]
		[InlineData(true, false, false)]
		[InlineData(true, false, true)]
		[InlineData(false, true, false)]
		[InlineData(false, true, true)]
		[InlineData(true, true, false)]
		[InlineData(true, true, true)]
		public void ThemeSwitchKeepsNavigationToolsAndMenusReadable(bool gridView, bool extension, bool initiallyLight)
		{
			using ToolsWindowItemViewModel toolItem = CreateToolItem("theme-tool");
			using ToolExtensionItemViewModel extensionItem = CreateExtensionItem("theme-extension", "Extension description.");
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel { IsGridView = gridView, ShowToolExtensions = extension };
			using ToolsView toolsView = new ToolsView { DataContext = viewModel };
			if (extension)
			{
				viewModel.FilteredToolExtensions.Add(extensionItem);
			}
			else
			{
				viewModel.FilteredItems.Add(toolItem);
			}
			Application application = Assert.IsAssignableFrom<Application>(Application.Current);
			ThemeVariant? previousTheme = application.RequestedThemeVariant;
			FluentAvaloniaTheme theme = new FluentAvaloniaTheme { PreferSystemTheme = false };
			application.Styles.Add(theme);
			SettingsWindow? window = null;
			MenuFlyout? menu = null;
			try
			{
				application.RequestedThemeVariant = initiallyLight ? ThemeVariant.Light : ThemeVariant.Dark;
				window = new SettingsWindow();
				Assert.IsType<ContentControl>(window.FindControl<ContentControl>("_contentHost")).Content = toolsView;
				window.Show();
				window.UpdateLayout();
				Border card = Assert.Single(gridView && !extension ? GetVisibleToolTiles(toolsView) : GetVisibleToolCards(toolsView));
				Button overflow = Assert.Single(card.GetVisualDescendants().OfType<Button>(), button => button.Classes.Contains("OverflowButton"));
				menu = Assert.IsType<MenuFlyout>(overflow.Flyout);
				menu.ShowAt(overflow);
				MenuItem menuItem = menu.Items.OfType<MenuItem>().First();
				TopLevel menuRoot = Assert.IsAssignableFrom<TopLevel>(TopLevel.GetTopLevel(menuItem));
				menuRoot.UpdateLayout();
				MenuFlyoutPresenter menuPresenter = Assert.Single(menuItem.GetVisualAncestors().OfType<MenuFlyoutPresenter>());
				TextBlock title = Assert.Single(card.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == (extension ? extensionItem.ExtensionName : toolItem.Name));
				TextBox search = Assert.IsType<TextBox>(toolsView.FindControl<TextBox>("_searchBox"));
				Grid results = Assert.IsType<Grid>(toolsView.FindControl<Grid>("_resultsSurface"));
				Grid navigation = Assert.Single(window.GetVisualDescendants().OfType<Grid>(), grid => grid.Name == "TopNavGrid");
				FANavigationViewItem about = Assert.IsType<FANavigationViewItem>(window.FindControl<FANavigationViewItem>("_aboutNavItem"));
				TextBlock aboutLabel = Assert.Single(about.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "About");
				Button sort = Assert.IsType<Button>(toolsView.FindControl<Button>("_sortOptions"));
				ContentPresenter sortPresenter = sort.GetVisualDescendants().OfType<ContentPresenter>().First();

				// Keep the same controls and open menu alive through both directions of a theme change.
				foreach (bool light in new[] { initiallyLight, !initiallyLight, initiallyLight })
				{
					application.RequestedThemeVariant = light ? ThemeVariant.Light : ThemeVariant.Dark;
					window.UpdateLayout();
					menuRoot.UpdateLayout();
					Color surface = Color.Parse(light ? "#FFFFFF" : "#242428");
					Assert.Equal(surface, Assert.IsAssignableFrom<ISolidColorBrush>(navigation.Background).Color);
					Assert.Equal(surface, Assert.IsAssignableFrom<ISolidColorBrush>(card.Background).Color);
					Assert.Equal(surface, Assert.IsAssignableFrom<ISolidColorBrush>(menuPresenter.Background).Color);
					foreach (string name in new[] { "_searchBox", "_statusOptions", "_sourceOptions", "_hostOptions", "_refreshButton", "_sortOptions", "_listViewButton", "_gridViewButton" })
					{
						TemplatedControl control = Assert.IsAssignableFrom<TemplatedControl>(toolsView.FindControl<Control>(name));
						Assert.Equal(surface, Assert.IsAssignableFrom<ISolidColorBrush>(control.Background).Color);
					}
					Assert.Equal(Color.Parse(light ? "#EAEAEA" : "#101014"), Assert.IsAssignableFrom<ISolidColorBrush>(results.Background).Color);
					AssertReadableText(search.Foreground, surface);
					AssertReadableText(title.Foreground, surface);
					AssertReadableText(aboutLabel.Foreground, surface);
					AssertReadableText(menuItem.Foreground, surface);
				}
				menu.Hide();
				foreach (bool light in new[] { initiallyLight, !initiallyLight, initiallyLight })
				{
					application.RequestedThemeVariant = light ? ThemeVariant.Light : ThemeVariant.Dark;
					window.UpdateLayout();
					Color surface = Color.Parse(light ? "#FFFFFF" : "#242428");
					Point sortPosition = Assert.IsType<Point>(sort.TranslatePoint(new Point(sort.Bounds.Width / 2, sort.Bounds.Height / 2), window));
					window.MouseMove(sortPosition);
					Assert.Equal(Color.Parse(light ? "#F3F3F3" : "#303034"), Assert.IsAssignableFrom<ISolidColorBrush>(sortPresenter.Background).Color);
					window.MouseMove(new Point(1, 1));
					Assert.Equal(surface, Assert.IsAssignableFrom<ISolidColorBrush>(sortPresenter.Background).Color);
				}
			}
			finally
			{
				menu?.Hide();
				window?.Close();
				application.RequestedThemeVariant = previousTheme;
				application.Styles.Remove(theme);
			}
		}

		static void AssertReadableText(IBrush? foreground, Color background)
		{
			ISolidColorBrush brush = Assert.IsAssignableFrom<ISolidColorBrush>(foreground);
			double alpha = brush.Color.A / 255.0 * brush.Opacity;
			double textLuminance = Luminance(
				brush.Color.R * alpha + background.R * (1 - alpha),
				brush.Color.G * alpha + background.G * (1 - alpha),
				brush.Color.B * alpha + background.B * (1 - alpha));
			double backgroundLuminance = Luminance(background.R, background.G, background.B);
			double contrast = (Math.Max(textLuminance, backgroundLuminance) + 0.05) / (Math.Min(textLuminance, backgroundLuminance) + 0.05);
			Assert.True(contrast >= 4.5, $"Text contrast was {contrast:F2}:1 for {brush.Color} on {background}.");

			static double Luminance(double red, double green, double blue) => 0.2126 * Linear(red) + 0.7152 * Linear(green) + 0.0722 * Linear(blue);
			static double Linear(double channel) => channel <= 10.31475 ? channel / 3294.6 : Math.Pow((channel / 255.0 + 0.055) / 1.055, 2.4);
		}

		[AvaloniaFact]
		public void ToolsAndExtensionsShareAccessibleStatusAndSortControls()
		{
			using ToolsView toolsView = new ToolsView();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel();
			toolsView.DataContext = viewModel;
			Window? window = null;

			try
			{
				window = ShowWindow(toolsView);
				TextBox searchControl = Assert.IsType<TextBox>(toolsView.FindControl<TextBox>("_searchBox"));
				ContentControl searchIcon = Assert.IsType<ContentControl>(toolsView.FindControl<ContentControl>("_searchIcon"));
				ContentControl refreshIcon = Assert.IsType<ContentControl>(toolsView.FindControl<ContentControl>("_refreshIcon"));
				Button clearSearch = Assert.IsType<Button>(toolsView.FindControl<Button>("_clearSearch"));
				Popup searchSuggestions = Assert.IsType<Popup>(toolsView.FindControl<Popup>("_searchSuggestions"));
				Border suggestionSurface = Assert.IsType<Border>(searchSuggestions.Child);
				ComboBox statusControl = Assert.IsType<ComboBox>(toolsView.FindControl<ComboBox>("_statusOptions"));
				Button sourceControl = Assert.IsType<Button>(toolsView.FindControl<Button>("_sourceOptions"));
				TextBlock sourceLabel = Assert.IsType<TextBlock>(toolsView.FindControl<TextBlock>("_sourceFilterLabel"));
				Border sourceCountBadge = Assert.IsType<Border>(toolsView.FindControl<Border>("_sourceSelectionCountBadge"));
				TextBlock sourceCount = Assert.IsType<TextBlock>(toolsView.FindControl<TextBlock>("_sourceSelectionCount"));
				Control sourceDropdownIcon = Assert.IsAssignableFrom<Control>(toolsView.FindControl<Control>("_sourceDropdownIcon"));
				Border statusLabelSurface = Assert.IsType<Border>(toolsView.FindControl<Border>("_statusFilterLabelSurface"));
				TextBlock statusLabel = Assert.IsType<TextBlock>(toolsView.FindControl<TextBlock>("_statusFilterLabel"));
				Button hostControl = Assert.IsType<Button>(toolsView.FindControl<Button>("_hostOptions"));
				ContentControl hostIcon = Assert.IsType<ContentControl>(toolsView.FindControl<ContentControl>("_hostIcon"));
				Button refreshControl = Assert.IsType<Button>(toolsView.FindControl<Button>("_refreshButton"));
				Button sortControl = Assert.IsType<Button>(toolsView.FindControl<Button>("_sortOptions"));
				TextBlock sortLabel = Assert.IsType<TextBlock>(toolsView.FindControl<TextBlock>("_sortLabel"));
				Control sortDropdownIcon = Assert.IsAssignableFrom<Control>(toolsView.FindControl<Control>("_sortDropdownIcon"));
				Button listViewControl = Assert.IsType<Button>(toolsView.FindControl<Button>("_listViewButton"));
				Button gridViewControl = Assert.IsType<Button>(toolsView.FindControl<Button>("_gridViewButton"));
				Grid resultsSurface = Assert.IsType<Grid>(toolsView.FindControl<Grid>("_resultsSurface"));
				Button clearFilters = Assert.IsType<Button>(toolsView.FindControl<Button>("_clearFilters"));
				Flyout sortFlyout = Assert.IsType<Flyout>(sortControl.Flyout);
				StackPanel sortContent = Assert.IsType<StackPanel>(sortFlyout.Content);
				ComboBox sortDirection = Assert.IsType<ComboBox>(sortContent.Children[1]);
				CheckBox installedFirst = Assert.IsType<CheckBox>(sortContent.Children[2]);

				Assert.Equal("Search tools and extensions", AutomationProperties.GetName(searchControl));
				Assert.Equal(VerticalAlignment.Center, searchControl.VerticalContentAlignment);
				Assert.NotNull(searchIcon.Content);
				if (searchIcon.Content is PathIcon)
				{
					Assert.IsType<PathIcon>(hostIcon.Content);
					Assert.IsType<PathIcon>(refreshIcon.Content);
				}
				else
				{
					Assert.Equal(FASymbol.Repair, Assert.IsType<FASymbolIcon>(hostIcon.Content).Symbol);
					Assert.Equal(FASymbol.Sync, Assert.IsType<FASymbolIcon>(refreshIcon.Content).Symbol);
				}
				Assert.Equal("Clear search", AutomationProperties.GetName(clearSearch));
				Color toolbarColor = Color.Parse("#242428");
				Assert.Equal(toolbarColor, Assert.IsAssignableFrom<ISolidColorBrush>(searchControl.Background).Color);
				Assert.Equal(toolbarColor, Assert.IsAssignableFrom<ISolidColorBrush>(statusControl.Background).Color);
				Assert.Equal(toolbarColor, Assert.IsAssignableFrom<ISolidColorBrush>(sourceControl.Background).Color);
				Assert.Equal(toolbarColor, Assert.IsAssignableFrom<ISolidColorBrush>(hostControl.Background).Color);
				Assert.Equal(toolbarColor, Assert.IsAssignableFrom<ISolidColorBrush>(refreshControl.Background).Color);
				Assert.Equal(toolbarColor, Assert.IsAssignableFrom<ISolidColorBrush>(sortControl.Background).Color);
				Assert.Equal(toolbarColor, Assert.IsAssignableFrom<ISolidColorBrush>(listViewControl.Background).Color);
				Assert.Equal(toolbarColor, Assert.IsAssignableFrom<ISolidColorBrush>(gridViewControl.Background).Color);
				Assert.All(new[] { sourceControl, hostControl, refreshControl, sortControl, listViewControl, gridViewControl }, control =>
					Assert.Contains("ToolbarSurfaceButton", control.Classes));
				ContentPresenter sortPresenter = Assert.IsType<ContentPresenter>(sortControl.GetVisualDescendants().OfType<ContentPresenter>().First());
				Assert.Null(sortPresenter.Transitions);
				Point? sortOffset = sortControl.TranslatePoint(default, window);
				Assert.True(sortOffset.HasValue);
				window.MouseMove(sortOffset.GetValueOrDefault() + new Point(sortControl.Bounds.Width / 2, sortControl.Bounds.Height / 2));
				Assert.Equal(Color.Parse("#303034"), Assert.IsAssignableFrom<ISolidColorBrush>(sortPresenter.Background).Color);
				window.MouseMove(new Point(1, 1));
				Assert.Equal(toolbarColor, Assert.IsAssignableFrom<ISolidColorBrush>(sortPresenter.Background).Color);
				Assert.Equal(Color.Parse("#101014"), Assert.IsAssignableFrom<ISolidColorBrush>(resultsSurface.Background).Color);
				Assert.Equal(new Thickness(0), clearSearch.BorderThickness);
				Assert.Equal(28, clearSearch.Width);
				ISolidColorBrush suggestionBackground = Assert.IsAssignableFrom<ISolidColorBrush>(suggestionSurface.Background);
				Assert.Equal(Byte.MaxValue, suggestionBackground.Color.A);
				Assert.Equal("Filter tools and extensions by status", AutomationProperties.GetName(statusControl));
				Assert.Equal(85, statusControl.Width);
				Assert.Equal(95, sourceControl.Width);
				Assert.Equal("Status", statusLabel.Text);
				Assert.Equal("Source", sourceLabel.Text);
				Assert.Equal(HorizontalAlignment.Stretch, sourceControl.HorizontalContentAlignment);
				Assert.False(sourceCountBadge.IsVisible);
				Assert.Equal(16, sourceCountBadge.Height);
				Assert.Equal(16, sourceCountBadge.MinWidth);
				Assert.Equal(VerticalAlignment.Center, sourceCountBadge.VerticalAlignment);
				Assert.Equal("0", sourceCount.Text);
				Assert.True(sourceDropdownIcon.IsVisible);
				Assert.Contains("FixedLabelFilter", statusControl.Classes);
				Flyout sourceFlyout = Assert.IsType<Flyout>(sourceControl.Flyout);
				ItemsControl sourceItems = Assert.IsType<ItemsControl>(sourceFlyout.Content);
				sourceItems.DataContext = viewModel;
				Assert.Same(viewModel.SourceOptions, sourceItems.ItemsSource);
				ContentPresenter statusSelectionPresenter = Assert.Single(
					statusControl.GetVisualDescendants().OfType<ContentPresenter>(),
					presenter => Equals(presenter.Content, statusControl.SelectedItem));
				Assert.Equal(0, statusSelectionPresenter.Opacity);
				Assert.True(statusLabel.Bounds.Width > 0);
				Assert.False(statusLabelSurface.IsHitTestVisible);
				Assert.Equal(toolbarColor, Assert.IsAssignableFrom<ISolidColorBrush>(statusLabelSurface.Background).Color);
				Assert.Equal(new[] { "All", "Installed", "Not installed" }, viewModel.StatusOptions);
				Assert.Null(toolsView.FindControl<ContentControl>("_installedFilterIcon"));
				Assert.Equal(viewModel.StatusOptions, Assert.IsAssignableFrom<IEnumerable<string>>(statusControl.ItemsSource));
				Assert.Equal("Filter tools by source", AutomationProperties.GetName(sourceControl));
				Assert.Equal("Filter extensions by host", AutomationProperties.GetName(hostControl));
				Assert.Same(hostIcon, hostControl.Content);
				Assert.NotNull(hostIcon.Content);
				Assert.Equal(new Thickness(6, 4), hostControl.Padding);
				Assert.Equal("Refresh tools and extensions", AutomationProperties.GetName(refreshControl));
				Assert.True(refreshControl.IsVisible);
				Assert.Equal("Sort tools and extensions", AutomationProperties.GetName(sortControl));
				Assert.Equal("Sort by: A to Z", sortLabel.Text);
				Assert.True(sortDropdownIcon.IsVisible);
				Assert.Equal("Sort tools and extensions by name", AutomationProperties.GetName(sortDirection));
				Assert.Equal("Show installed tools and extensions first", AutomationProperties.GetName(installedFirst));
				Assert.Equal("Clear all filters", AutomationProperties.GetName(clearFilters));
				Assert.True(statusControl.IsVisible);
				Assert.True(sortControl.IsVisible);

				statusControl.SelectedIndex = 2;
				viewModel.SelectedSortIndex = 1;
				viewModel.GroupInstalledFirst = false;

				Assert.Equal("Sort by: Z to A", sortLabel.Text);
				Assert.Equal(2, viewModel.SelectedStatusIndex);
				Assert.Collection(viewModel.ActiveFilters, x => Assert.Equal("Not installed", x.Label));
				Assert.Equal("Status", statusLabel.Text);
				Assert.Equal(0, statusSelectionPresenter.Opacity);
				Assert.True(statusLabel.Bounds.Width > 0);

				viewModel.ShowToolExtensions = true;
				window.UpdateLayout();

				Assert.True(statusControl.IsVisible);
				Assert.True(sortControl.IsVisible);
				Assert.Equal(2, statusControl.SelectedIndex);
				Assert.Equal(1, viewModel.SelectedSortIndex);
				Assert.False(viewModel.GroupInstalledFirst);
			}
			finally
			{
				window?.Close();
			}
		}

		[AvaloniaTheory]
		[InlineData(false, false, false)]
		[InlineData(true, false, false)]
		[InlineData(true, false, true)]
		[InlineData(false, true, false)]
		[InlineData(false, true, true)]
		[InlineData(true, true, false)]
		[InlineData(true, true, true)]
		public void CardMenusUseTheSamePaintedBackgroundAsTheirCards(bool gridView, bool extension, bool contextMenu)
		{
			using ToolsWindowItemViewModel toolItem = CreateToolItem("layout-card-menu",
				current: new CurrentToolDeploymentInfo(
					new ToolDeploymentId(BinaryId.Parse("000000000000000000000010")), "1.0", new DirectoryReference(Path.GetTempPath()),
					new ToolConfig { RunCommand = new ToolCommand { FileName = "Tool.exe" } }));
			using ToolExtensionItemViewModel extensionItem = CreateExtensionItem("layout-extension-menu", "Extension description.");
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel { IsGridView = gridView, ShowToolExtensions = extension };
			using ToolsView toolsView = new ToolsView { DataContext = viewModel };
			if (extension)
			{
				viewModel.FilteredToolExtensions.Add(extensionItem);
			}
			else
			{
				viewModel.FilteredItems.Add(toolItem);
			}
			Window? window = null;
			MenuFlyout? menu = null;
			try
			{
				window = ShowWindow(toolsView);
				Border card = Assert.Single(gridView && !extension ? GetVisibleToolTiles(toolsView) : GetVisibleToolCards(toolsView));
				Color cardColor = Assert.IsAssignableFrom<ISolidColorBrush>(card.Background).Color;
				Control target = contextMenu
					? card
					: Assert.Single(card.GetVisualDescendants().OfType<Button>(), button => button.Classes.Contains("OverflowButton"));
				menu = Assert.IsType<MenuFlyout>(contextMenu ? card.ContextFlyout : ((Button)target).Flyout);
				menu.ShowAt(target);
				MenuItem menuItem = menu.Items.OfType<MenuItem>().First();
				TopLevel menuRoot = Assert.IsAssignableFrom<TopLevel>(TopLevel.GetTopLevel(menuItem));
				menuRoot.UpdateLayout();

				MenuFlyoutPresenter presenter = Assert.Single(menuItem.GetVisualAncestors().OfType<MenuFlyoutPresenter>());
				Assert.Equal(cardColor, Assert.IsAssignableFrom<ISolidColorBrush>(presenter.Background).Color);
				Border paintedBackground = Assert.Single(presenter.GetVisualChildren().OfType<Border>());
				Assert.Equal(cardColor, Assert.IsAssignableFrom<ISolidColorBrush>(paintedBackground.Background).Color);
			}
			finally
			{
				menu?.Hide();
				window?.Close();
			}
		}

		[AvaloniaFact]
		public void ToolOverflowAndContextMenusDoNotOfferIneffectivePinning()
		{
			using ToolsWindowItemViewModel listItem = CreateToolItem("layout-tool-menu-list");
			using ToolsWindowItemViewModel gridItem = CreateToolItem("layout-tool-menu-grid");
			using ToolsView listView = new ToolsView();
			ToolsWindowViewModel listViewModel = new ToolsWindowViewModel();
			listView.DataContext = listViewModel;
			listViewModel.FilteredItems.Add(listItem);
			using ToolsView gridView = new ToolsView();
			ToolsWindowViewModel gridViewModel = new ToolsWindowViewModel
			{
				IsGridView = true,
			};
			gridView.DataContext = gridViewModel;
			gridViewModel.FilteredItems.Add(gridItem);

			Window? listWindow = null;
			Window? gridWindow = null;
			try
			{
				listWindow = ShowWindow(listView);
				gridWindow = ShowWindow(gridView);

				Border listCard = Assert.Single(GetVisibleToolCards(listView));
				Border gridCard = Assert.Single(GetVisibleToolTiles(gridView));
				Color cardColor = Color.Parse("#242428");
				Assert.Equal(cardColor, Assert.IsAssignableFrom<ISolidColorBrush>(listCard.Background).Color);
				Assert.Equal(cardColor, Assert.IsAssignableFrom<ISolidColorBrush>(gridCard.Background).Color);
				AssertCardHoverBrightens(listWindow, listCard);
				AssertCardHoverBrightens(gridWindow, gridCard);
				Button listOverflowButton = Assert.Single(listCard.GetVisualDescendants().OfType<Button>(), button => button.Classes.Contains("OverflowButton"));
				Button gridOverflowButton = Assert.Single(gridCard.GetVisualDescendants().OfType<Button>(), button => button.Classes.Contains("OverflowButton"));
				Assert.Equal("Manage " + listItem.Name, AutomationProperties.GetName(listOverflowButton));
				Assert.Equal("Manage " + gridItem.Name, AutomationProperties.GetName(gridOverflowButton));
				MenuFlyout[] menus =
				[
					Assert.IsType<MenuFlyout>(listOverflowButton.Flyout),
					Assert.IsType<MenuFlyout>(gridOverflowButton.Flyout),
					Assert.IsType<MenuFlyout>(gridCard.ContextFlyout),
				];

				Assert.All(menus, menu =>
				{
					List<MenuItem> items = menu.Items.OfType<MenuItem>().ToList();
					Assert.Contains(items, item => item.Header as string == "Run");
					Assert.DoesNotContain(items, item => item.Header as string is "Pin" or "Unpin");
				});
			}
			finally
			{
				gridWindow?.Close();
				listWindow?.Close();
				gridViewModel.Dispose();
				listViewModel.Dispose();
			}
		}

		[AvaloniaFact]
		public void ToolExtensionListReservesScrollbarClearance()
		{
			using ToolsView toolsView = new ToolsView();
			ItemsControl toolList = Assert.IsType<ItemsControl>(toolsView.FindControl<ItemsControl>("_toolList"));

			Style itemStyle = toolsView.Styles
				.OfType<Style>()
				.Single(x => x.Selector?.ToString() == "ListBox.ToolExtensionList ListBoxItem");
			Setter marginSetter = itemStyle.Setters
				.OfType<Setter>()
				.Single(x => x.Property == Layoutable.MarginProperty);

			Thickness toolListMargin = toolList.Margin;
			Thickness extensionListMargin = Assert.IsType<Thickness>(marginSetter.Value);

			Assert.Equal(16, toolListMargin.Right);
			Assert.Equal(toolListMargin.Right, extensionListMargin.Right);
		}

		[AvaloniaFact]
		public async Task ToolExtensionActionTemplatesShowReinstallPillsUsingUpdateStyling()
		{
			ClaudeHostToolExtensionManager manager = new ClaudeHostToolExtensionManager
			{
				State = ToolExtensionState.ReinstallAvailable("Local extension package changed."),
			};
			using ToolExtensionItemViewModel reinstallAction = new ToolExtensionItemViewModel(
				CreateTemplateExtension(management: "install"),
				manager);
			TaskCompletionSource<bool> reinstallStateApplied = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			reinstallAction.PropertyChanged += (_, eventArgs) =>
			{
				if (eventArgs.PropertyName == nameof(ToolExtensionItemViewModel.ShowManageReinstall) && reinstallAction.ShowManageReinstall)
				{
					reinstallStateApplied.TrySetResult(true);
				}
			};
			reinstallAction.EnsureStateRefreshStarted();
			await reinstallStateApplied.Task.WaitAsync(TimeSpan.FromSeconds(5));

			using ToolsView toolsView = new ToolsView();
			List<Control> extensionTemplateRoots = toolsView.GetLogicalDescendants()
				.OfType<ItemsControl>()
				.Select(control => control.ItemTemplate)
				.OfType<IDataTemplate>()
				.Select(template => template.Build(null))
				.OfType<Control>()
				.ToList();

			foreach (Control templateRoot in extensionTemplateRoots)
			{
				templateRoot.DataContext = reinstallAction;
			}

			List<Button> reinstallButtons = extensionTemplateRoots
				.SelectMany(control => control.GetLogicalDescendants().OfType<Button>())
				.Where(button => AutomationProperties.GetName(button) == "Reinstall extension")
				.ToList();

			Assert.Equal(2, reinstallButtons.Count);
			Assert.All(reinstallButtons, button =>
			{
				Assert.True(button.IsVisible);
				Assert.DoesNotContain("ActionIconButton", button.Classes);
				Assert.Contains("UpdateAction", button.Classes);
				TextBlock label = Assert.IsType<TextBlock>(button.Content);
				Assert.Equal("Reinstall", label.Text);
				Assert.Equal(11, label.FontSize);
				Assert.Equal(Avalonia.Media.FontWeight.SemiBold, label.FontWeight);
				Assert.NotNull(button.Command);
			});
		}

		[AvaloniaFact]
		public void ToolExtensionActionTemplatesShowUninstallButtonsForInstalledExtensions()
		{
			using ToolsView toolsView = new ToolsView();
			using ToolExtensionItemViewModel installedExtension = new ToolExtensionItemViewModel(CreateTemplateExtension(), new UninstallableToolExtensionManager());
			installedExtension.MatchesInstalledFilter = true;
			List<Control> extensionTemplateRoots = toolsView.GetLogicalDescendants()
				.OfType<ItemsControl>()
				.Select(control => control.ItemTemplate)
				.OfType<IDataTemplate>()
				.Select(template => template.Build(null))
				.OfType<Control>()
				.ToList();

			foreach (Control templateRoot in extensionTemplateRoots)
			{
				templateRoot.DataContext = installedExtension;
			}

			List<Button> uninstallButtons = extensionTemplateRoots
				.SelectMany(control => control.GetLogicalDescendants().OfType<Button>())
				.Where(button => button.Classes.Contains("UninstallActionButton"))
				.ToList();

			Assert.Equal(2, uninstallButtons.Count);
			Assert.All(uninstallButtons, button =>
			{
				Assert.True(button.IsVisible);
				Assert.Equal("Uninstall extension", AutomationProperties.GetName(button));
				Assert.NotNull(button.Command);
			});
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void ExtensionUninstallIconUsesBuildTemplateAndButtonForeground(bool gridView)
		{
			using ToolsView toolsView = new ToolsView();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel { ShowToolExtensions = true, IsGridView = gridView };
			using ToolExtensionItemViewModel extension = new ToolExtensionItemViewModel(CreateTemplateExtension(), new UninstallableToolExtensionManager());
			extension.MatchesInstalledFilter = true;
			viewModel.FilteredToolExtensions.Add(extension);
			toolsView.DataContext = viewModel;
			Window? window = null;

			try
			{
				window = ShowWindow(toolsView);
				Button button = Assert.Single(toolsView.GetVisualDescendants().OfType<Button>(),
					candidate => candidate.Classes.Contains("UninstallActionButton") && candidate.IsEffectivelyVisible);
				Assert.Equal("Uninstall extension", AutomationProperties.GetName(button));
				Assert.Equal("Uninstall", ToolTip.GetTip(button));
				Assert.NotNull(button.Command);
				Assert.Equal(new Size(30, 30), button.Bounds.Size);
				ContentControl iconHost = Assert.IsType<ContentControl>(button.Content);
				Assert.Same(toolsView.Resources["UninstallIconTemplate"], iconHost.ContentTemplate);
				button.Foreground = Brushes.Magenta;

				ContentControl searchIcon = Assert.IsType<ContentControl>(toolsView.FindControl<ContentControl>("_searchIcon"));
				if (searchIcon.Content is PathIcon)
				{
					PathIcon icon = Assert.Single(iconHost.GetVisualDescendants().OfType<PathIcon>());
					Assert.NotNull(icon.Data);
					Assert.Equal(new Size(16, 16), icon.Bounds.Size);
					Assert.Equal(button.Foreground, icon.Foreground);
				}
				else
				{
					Viewbox icon = Assert.Single(iconHost.GetVisualDescendants().OfType<Viewbox>());
					Assert.Equal(new Size(16, 16), icon.Bounds.Size);
					Avalonia.Controls.Shapes.Path path = Assert.Single(icon.GetVisualDescendants().OfType<Avalonia.Controls.Shapes.Path>());
					Assert.Equal(button.Foreground, path.Stroke);
				}
			}
			finally
			{
				window?.Close();
			}
		}

		[AvaloniaFact]
		public void ToolExtensionActionTemplatesHideUninstallButtonsWhenPrimaryActionIsShown()
		{
			using ToolsView toolsView = new ToolsView();
			using ToolExtensionItemViewModel updatingExtension = new ToolExtensionItemViewModel(CreateTemplateExtension(), new UninstallableToolExtensionManager());
			updatingExtension.MatchesInstalledFilter = true;
			updatingExtension.ActionText = "Update";
			updatingExtension.ShowAction = true;
			List<Control> extensionTemplateRoots = toolsView.GetLogicalDescendants()
				.OfType<ItemsControl>()
				.Select(control => control.ItemTemplate)
				.OfType<IDataTemplate>()
				.Select(template => template.Build(null))
				.OfType<Control>()
				.ToList();

			foreach (Control templateRoot in extensionTemplateRoots)
			{
				templateRoot.DataContext = updatingExtension;
			}

			List<Button> uninstallButtons = extensionTemplateRoots
				.SelectMany(control => control.GetLogicalDescendants().OfType<Button>())
				.Where(button => button.Classes.Contains("UninstallActionButton"))
				.ToList();

			Assert.Equal(2, uninstallButtons.Count);
			Assert.All(uninstallButtons, button => Assert.False(button.IsVisible));
		}


		[AvaloniaFact]
		public void ToolAndExtensionListCardsHaveMatchingVerticalSpacing()
		{
			using ToolsWindowItemViewModel firstTool = CreateToolItem("layout-tool-one");
			using ToolsWindowItemViewModel secondTool = CreateToolItem("layout-tool-two");
			using ToolsView toolView = new ToolsView();
			ToolsWindowViewModel toolViewModel = new ToolsWindowViewModel();
			toolView.DataContext = toolViewModel;
			toolViewModel.FilteredItems.Add(firstTool);
			toolViewModel.FilteredItems.Add(secondTool);

			using ToolExtensionItemViewModel firstExtension = CreateExtensionItem("layout-extension-one", "Short extension description.");
			using ToolExtensionItemViewModel secondExtension = CreateExtensionItem("layout-extension-two", "Another short extension description.");
			using ToolsView extensionView = new ToolsView();
			ToolsWindowViewModel extensionViewModel = new ToolsWindowViewModel
			{
				ShowToolExtensions = true,
			};
			extensionView.DataContext = extensionViewModel;
			extensionViewModel.FilteredToolExtensions.Add(firstExtension);
			extensionViewModel.FilteredToolExtensions.Add(secondExtension);

			Window? toolWindow = null;
			Window? extensionWindow = null;
			try
			{
				toolWindow = ShowWindow(toolView);
				extensionWindow = ShowWindow(extensionView);

				Color cardColor = Color.Parse("#242428");
				Assert.All(GetVisibleToolCards(toolView), card =>
					Assert.Equal(cardColor, Assert.IsAssignableFrom<ISolidColorBrush>(card.Background).Color));
				Assert.All(GetVisibleToolCards(extensionView), card =>
					Assert.Equal(cardColor, Assert.IsAssignableFrom<ISolidColorBrush>(card.Background).Color));
				AssertCardHoverBrightens(toolWindow, GetVisibleToolCards(toolView)[0]);
				AssertCardHoverBrightens(extensionWindow, GetVisibleToolCards(extensionView)[0]);

				double toolSpacing = GetVerticalSpacing(toolView);
				double extensionSpacing = GetVerticalSpacing(extensionView);
				double toolStride = GetVerticalStride(toolView);
				double extensionStride = GetVerticalStride(extensionView);

				Assert.True(Math.Abs(toolSpacing - extensionSpacing) < 0.01,
					$"Tool cards are {toolSpacing} pixels apart, but extension cards are {extensionSpacing} pixels apart.");
				Assert.True(Math.Abs(toolStride - extensionStride) < 0.01,
					$"Tool cards have a {toolStride}-pixel vertical stride, but extension cards have a {extensionStride}-pixel stride.");
			}
			finally
			{
				extensionWindow?.Close();
				toolWindow?.Close();
				extensionViewModel.Dispose();
				toolViewModel.Dispose();
			}
		}

		[AvaloniaFact]
		public void ToolListCardsReserveTwoDescriptionLines()
		{
			const string shortDescriptionText = "Short tool description.";
			const string longDescriptionText = "This tool description is deliberately long enough to occupy more than one visual line in the constrained list card text column while still being trimmed after the second line.";
			using ToolsWindowItemViewModel shortDescription = CreateToolItem("layout-tool-short", shortDescriptionText);
			using ToolsWindowItemViewModel longDescription = CreateToolItem("layout-tool-long", longDescriptionText);
			using ToolsView toolsView = new ToolsView();
			ToolsWindowViewModel viewModel = new ToolsWindowViewModel();
			toolsView.DataContext = viewModel;
			viewModel.FilteredItems.Add(shortDescription);
			viewModel.FilteredItems.Add(longDescription);

			Window? window = null;
			try
			{
				window = ShowWindow(toolsView);
				List<Border> cards = GetVisibleToolCards(toolsView);

				Assert.Equal(2, cards.Count);
				TextBlock shortDescriptionSlot = cards.SelectMany(card => card.GetVisualDescendants().OfType<TextBlock>())
					.Single(textBlock => textBlock.Text == shortDescriptionText);
				TextBlock longDescriptionSlot = cards.SelectMany(card => card.GetVisualDescendants().OfType<TextBlock>())
					.Single(textBlock => textBlock.Text == longDescriptionText);

				Assert.Equal(cards[0].Bounds.Height, cards[1].Bounds.Height, 2);
				Assert.Equal(28, shortDescriptionSlot.Bounds.Height, 2);
				Assert.Equal(28, longDescriptionSlot.Bounds.Height, 2);
			}
			finally
			{
				window?.Close();
				viewModel.Dispose();
			}
		}

		[AvaloniaFact]
		public void ToolDescriptionTooltipsApplyOnlyToTextAndShowFullContent()
		{
			const string description = "This tool description is long enough to test the full text tooltip content.";
			using ToolsWindowItemViewModel listItem = CreateToolItem("layout-tool-tooltip-list", description);
			using ToolsWindowItemViewModel gridItem = CreateToolItem("layout-tool-tooltip-grid", description);
			using ToolsView listView = new ToolsView();
			ToolsWindowViewModel listViewModel = new ToolsWindowViewModel();
			listView.DataContext = listViewModel;
			listViewModel.FilteredItems.Add(listItem);
			using ToolsView gridView = new ToolsView();
			ToolsWindowViewModel gridViewModel = new ToolsWindowViewModel
			{
				IsGridView = true,
			};
			gridView.DataContext = gridViewModel;
			gridViewModel.FilteredItems.Add(gridItem);

			Window? listWindow = null;
			Window? gridWindow = null;
			try
			{
				listWindow = ShowWindow(listView);
				gridWindow = ShowWindow(gridView);

				Border listCard = Assert.Single(GetVisibleToolCards(listView));
				Border gridCard = Assert.Single(GetVisibleToolTiles(gridView));
				Assert.Null(ToolTip.GetTip(listCard));
				Assert.Null(ToolTip.GetTip(gridCard));
				AssertDescriptionTooltip(listCard, description);
				AssertDescriptionTooltip(gridCard, description);
			}
			finally
			{
				gridWindow?.Close();
				listWindow?.Close();
				gridViewModel.Dispose();
				listViewModel.Dispose();
			}
		}

		[AvaloniaFact]
		public void PlainClicksSelectAcrossViewsWhileControlClickAndButtonsKeepTheirActions()
		{
			LayoutToolCatalogItem first = CreateInstallableToolItem("selection-first");
			LayoutToolCatalogItem second = CreateInstallableToolItem("selection-second");
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(new LayoutToolCatalog { Items = new[] { first, second } });
			using ToolsView toolsView = new ToolsView { DataContext = viewModel };
			Window? window = null;
			try
			{
				window = ShowWindow(toolsView);
				WrapPanel bulkActions = Assert.IsType<WrapPanel>(toolsView.FindControl<WrapPanel>("_bulkActions"));
				Assert.False(bulkActions.IsVisible);
				Border firstCard = GetVisibleToolCards(toolsView).Single(card => card.DataContext is ToolsWindowItemViewModel row && row.Item == first);
				CheckBox listSelection = Assert.Single(firstCard.GetVisualDescendants().OfType<CheckBox>());
				Assert.Equal(0, listSelection.Opacity);
				Rect listSelectionBounds = listSelection.Bounds;
				Border listAvatar = firstCard.GetVisualDescendants().OfType<Border>().Single(border => border.Classes.Contains("ListAvatar"));
				Point listAvatarOffset = Assert.IsType<Point>(listAvatar.TranslatePoint(default, firstCard));
				Assert.InRange(listAvatarOffset.X, 16, 18);
				Assert.False(listAvatar.IsVisualAncestorOf(listSelection));
				Point listSelectionOffset = Assert.IsType<Point>(listSelection.TranslatePoint(default, firstCard));
				Assert.InRange(listSelectionOffset.X, firstCard.Bounds.Width - 40, firstCard.Bounds.Width);
				Assert.InRange(listSelectionOffset.Y, 0, 10);
				TextBlock listName = firstCard.GetVisualDescendants().OfType<TextBlock>().Single(text => text.Text == first.Name);
				Point listNameOffset = Assert.IsType<Point>(listName.TranslatePoint(default, firstCard));
				Tap(window, firstCard);
				window.UpdateLayout();
				Assert.Equal(1, listSelection.Opacity);
				Assert.Equal(listSelectionBounds, listSelection.Bounds);
				Assert.Equal(listAvatarOffset, listAvatar.TranslatePoint(default, firstCard));
				Assert.Equal(listNameOffset, listName.TranslatePoint(default, firstCard));
				Border secondCard = GetVisibleToolCards(toolsView).Single(card => card.DataContext is ToolsWindowItemViewModel row && row.Item == second);
				Tap(window, secondCard);
				window.UpdateLayout();
				Assert.Equal(2, viewModel.SelectedToolCount);
				Assert.Equal(0, first.InstallCalls);
				Assert.Equal(0, second.InstallCalls);
				Assert.True(bulkActions.IsVisible);

				viewModel.IsGridView = true;
				window.UpdateLayout();
				Border firstTile = GetVisibleToolTiles(toolsView).Single(tile => tile.DataContext is ToolsWindowItemViewModel row && row.Item == first);
				CheckBox selection = Assert.Single(firstTile.GetVisualDescendants().OfType<CheckBox>());
				Assert.True(selection.IsChecked);
				Assert.Equal(1, selection.Opacity);
				Rect selectionBounds = selection.Bounds;
				Border gridAvatar = firstTile.GetVisualDescendants().OfType<Border>().Single(border => border.Classes.Contains("GridAvatar"));
				TextBlock gridName = firstTile.GetVisualDescendants().OfType<TextBlock>().Single(text => text.Text == first.Name);
				Point gridNameOffset = Assert.IsType<Point>(gridName.TranslatePoint(default, firstTile));
				Viewbox selectionOverlay = Assert.IsType<Viewbox>(selection.GetVisualAncestors().First(ancestor => ancestor is Viewbox));
				Assert.False(gridAvatar.IsVisualAncestorOf(selectionOverlay));
				Assert.InRange(selectionOverlay.Bounds.Width, 1, 24);
				Assert.InRange(selectionOverlay.Bounds.Height, 1, 24);
				Point overlayOffset = Assert.IsType<Point>(selectionOverlay.TranslatePoint(default, firstTile));
				Assert.InRange(overlayOffset.X, firstTile.Bounds.Width - 40, firstTile.Bounds.Width);
				Assert.InRange(overlayOffset.Y, 0, 16);
				Assert.InRange(overlayOffset.X + selectionOverlay.Bounds.Width, 0, firstTile.Bounds.Width);
				Assert.InRange(overlayOffset.Y + selectionOverlay.Bounds.Height, 0, firstTile.Bounds.Height);
				foreach (Control child in selection.GetVisualDescendants().OfType<Control>().Where(control => control.IsEffectivelyVisible && control.Bounds.Height > 0))
				{
					Point offset = Assert.IsType<Point>(child.TranslatePoint(default, selection));
					Assert.InRange(offset.Y, -0.5, selection.Bounds.Height);
					Assert.InRange(offset.Y + child.Bounds.Height, 0, selection.Bounds.Height + 0.5);
				}
				Assert.Contains("Selected", firstTile.Classes);
				Color selectedBorder = Assert.IsAssignableFrom<ISolidColorBrush>(firstTile.BorderBrush).Color;
				Tap(window, firstTile);
				Assert.False(selection.IsChecked);
				window.UpdateLayout();
				Assert.Equal(0, selection.Opacity);
				Assert.Equal(selectionBounds, selection.Bounds);
				Assert.Equal(gridNameOffset, gridName.TranslatePoint(default, firstTile));
				selection.Focus(NavigationMethod.Tab);
				Assert.Equal(1, selection.Opacity);
				toolsView.FocusSearch();
				Assert.Equal(0, selection.Opacity);
				Assert.NotEqual(selectedBorder, Assert.IsAssignableFrom<ISolidColorBrush>(firstTile.BorderBrush).Color);
				Assert.Equal(1, viewModel.SelectedToolCount);
				Assert.Equal(0, first.InstallCalls);

				Tap(window, selection);
				Assert.True(selection.IsChecked);
				Assert.Equal(2, viewModel.SelectedToolCount);
				Tap(window, firstTile, RawInputModifiers.Control);
				Assert.Equal(1, first.InstallCalls);
				Assert.Equal(2, viewModel.SelectedToolCount);

				Button status = firstTile.GetVisualDescendants().OfType<Button>().Single(button => button.Classes.Contains("StatusBadge") && button.IsVisible);
				Tap(window, status);
				Assert.Equal(2, first.InstallCalls);
				Assert.Equal(2, viewModel.SelectedToolCount);
				Button installSelected = bulkActions.GetVisualDescendants().OfType<Button>().Single(button => AutomationProperties.GetName(button) == "Install selected tools");
				Assert.Equal("Install (2)", installSelected.Content);
				Tap(window, installSelected);
				Assert.Equal(3, first.InstallCalls);
				Assert.Equal(1, second.InstallCalls);
				Assert.Equal(0, viewModel.SelectedToolCount);
			}
			finally
			{
				window?.Close();
			}
		}

		[AvaloniaFact]
		public async Task GridTileInstallIgnoresRepeatedTapWhileAwaitingManagedLocationDialog()
		{
			LayoutToolCatalogItem item = CreateInstallableToolItem("layout-managed-install");
			TaskCompletionSource<ManagedToolInstallRequest?> dialogCompletion = new TaskCompletionSource<ManagedToolInstallRequest?>(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<ManagedToolInstallRequest?> installCompletion = new TaskCompletionSource<ManagedToolInstallRequest?>(TaskCreationOptions.RunContinuationsAsynchronously);
			item.InstallCompletion = installCompletion;
			int dialogCalls = 0;
			using ToolsWindowItemViewModel toolItem = new ToolsWindowItemViewModel(item, new LayoutToolCatalog(), _ =>
			{
				dialogCalls++;
				return dialogCompletion.Task;
			});
			using ToolsView toolsView = new ToolsView();
			ToolsWindowViewModel viewModel = new ToolsWindowViewModel { IsGridView = true };
			toolsView.DataContext = viewModel;
			viewModel.FilteredItems.Add(toolItem);

			Window? window = null;
			try
			{
				window = ShowWindow(toolsView);
				Border tile = Assert.Single(GetVisibleToolTiles(toolsView));
				Tap(window, tile, RawInputModifiers.Control);
				Tap(window, tile, RawInputModifiers.Control);
				Assert.Equal(1, dialogCalls);
				Assert.Equal(0, item.InstallCalls);

				ManagedToolInstallRequest expected = new ManagedToolInstallRequest(Path.Combine(Path.GetTempPath(), "grid-managed-tools"));
				dialogCompletion.SetResult(expected);
				Assert.Equal(expected, await installCompletion.Task.WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.Equal(1, item.InstallCalls);
			}
			finally
			{
				window?.Close();
				viewModel.Dispose();
			}
		}

		[AvaloniaFact]
		public async Task GridTileCancelledInstallQueuesNothing()
		{
			LayoutToolCatalogItem item = CreateInstallableToolItem("layout-managed-cancel");
			TaskCompletionSource<bool> dialogCompletion = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			using ToolsWindowItemViewModel toolItem = new ToolsWindowItemViewModel(item, new LayoutToolCatalog(), _ =>
			{
				dialogCompletion.TrySetResult(true);
				return Task.FromResult<ManagedToolInstallRequest?>(null);
			});
			using ToolsView toolsView = new ToolsView();
			ToolsWindowViewModel viewModel = new ToolsWindowViewModel { IsGridView = true };
			toolsView.DataContext = viewModel;
			viewModel.FilteredItems.Add(toolItem);

			Window? window = null;
			try
			{
				window = ShowWindow(toolsView);
				Border tile = Assert.Single(GetVisibleToolTiles(toolsView));
				Tap(window, tile, RawInputModifiers.Control);
				await dialogCompletion.Task.WaitAsync(TimeSpan.FromSeconds(5));

				Assert.Equal(0, item.InstallCalls);
			}
			finally
			{
				window?.Close();
				viewModel.Dispose();
			}
		}

		[AvaloniaFact]
		public async Task GridTileUpdateUsesExistingRootWithoutDialog()
		{
			LayoutProfileToolCatalogItem item = CreateInstallableProfileToolItem("layout-managed-update");
			TaskCompletionSource<ManagedToolInstallRequest?> installCompletion = new TaskCompletionSource<ManagedToolInstallRequest?>(TaskCreationOptions.RunContinuationsAsynchronously);
			item.InstallCompletion = installCompletion;
			item.Current = new CurrentToolDeploymentInfo(
				new ToolDeploymentId(BinaryId.Parse("000000000000000000000010")),
				"1.0",
				new DirectoryReference(Path.GetTempPath()),
				new ToolConfig { RunCommand = new ToolCommand { FileName = "Tool.exe" } });
			bool dialogCalled = false;
			using ToolsWindowItemViewModel toolItem = new ToolsWindowItemViewModel(item, new LayoutToolCatalog(), _ =>
			{
				dialogCalled = true;
				return Task.FromResult<ManagedToolInstallRequest?>(null);
			});
			using ToolsView toolsView = new ToolsView();
			ToolsWindowViewModel viewModel = new ToolsWindowViewModel { IsGridView = true };
			toolsView.DataContext = viewModel;
			viewModel.FilteredItems.Add(toolItem);

			Window? window = null;
			try
			{
				window = ShowWindow(toolsView);
				Border tile = Assert.Single(GetVisibleToolTiles(toolsView));
				Assert.False(toolItem.ShowSecondaryBadge);
				Assert.Equal("Update", toolItem.StatusText);
				Tap(window, tile, RawInputModifiers.Control);
				await installCompletion.Task.WaitAsync(TimeSpan.FromSeconds(5));

				Assert.False(dialogCalled);
				Assert.Equal(1, item.InstallCalls);
				Assert.Equal(0, item.InstallAsyncCalls);
			}
			finally
			{
				window?.Close();
				viewModel.Dispose();
			}
		}

		[AvaloniaFact]
		public async Task AlwaysUseGlobalFolderRetainsKnownPerToolRootForReinstall()
		{
			string temporaryDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(AlwaysUseGlobalFolderRetainsKnownPerToolRootForReinstall), Guid.NewGuid().ToString("N"));
			string retainedRoot = Path.Combine(temporaryDirectory, "RetainedRoot");
			JsonConfig<GeneralSettings> generalSettings = new JsonConfig<GeneralSettings>(new FileReference(Path.Combine(temporaryDirectory, "GeneralSettings.json")));
			generalSettings.Current.ManagedToolsRoot = Path.Combine(temporaryDirectory, "GlobalRoot");
			generalSettings.Current.AlwaysUseGlobalManagedToolsRoot = true;
			JsonConfig<ToolsSettings> toolsSettings = new JsonConfig<ToolsSettings>(new FileReference(Path.Combine(temporaryDirectory, "ToolsSettings.json")));
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			using ServiceProvider services = new ServiceCollection()
				.AddLogging()
				.AddSingleton<IToolCatalog>(new LayoutToolCatalog())
				.AddSingleton<IToolLaunchSettingsService>(_ => NullToolLaunchSettingsService.Instance)
				.AddSingleton<IToolExtensionManager>(_ => NullToolExtensionManager.Instance)
				.AddSingleton(generalSettings)
				.AddSingleton(toolsSettings)
				.AddSingleton(telemetry)
				.AddSingleton(new ToolboxTelemetryEventBuilder(telemetry.SessionId, "test", "test"))
				.BuildServiceProvider();
			using ToolsView toolsView = new ToolsView(services);
			LayoutToolCatalogItem item = CreateInstallableToolItem("layout-managed-reinstall");
			item.ManagedToolsRoot = retainedRoot;

			ManagedToolInstallRequest request = Assert.IsType<ManagedToolInstallRequest>(await toolsView.ShowManagedToolInstallDialogAsync(item));

			Assert.Equal(retainedRoot, request.ManagedToolsRoot);
		}

		[AvaloniaFact]
		public async Task GridTileInstallExceptionDoesNotEscapeEventHandler()
		{
			LayoutToolCatalogItem item = CreateInstallableToolItem("layout-managed-failure");
			TaskCompletionSource<ManagedToolInstallRequest?> installCompletion = new TaskCompletionSource<ManagedToolInstallRequest?>(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource installResult = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			item.InstallCompletion = installCompletion;
			item.InstallTask = installResult.Task;
			ManagedToolInstallRequest request = new ManagedToolInstallRequest(Path.Combine(Path.GetTempPath(), "grid-managed-failure"));
			using ToolsWindowItemViewModel toolItem = new ToolsWindowItemViewModel(item, new LayoutToolCatalog(), _ => Task.FromResult<ManagedToolInstallRequest?>(request));
			using ToolsView toolsView = new ToolsView();
			ToolsWindowViewModel viewModel = new ToolsWindowViewModel { IsGridView = true };
			toolsView.DataContext = viewModel;
			viewModel.FilteredItems.Add(toolItem);

			Window? window = null;
			try
			{
				window = ShowWindow(toolsView);
				Border tile = Assert.Single(GetVisibleToolTiles(toolsView));
				Tap(window, tile, RawInputModifiers.Control);

				Assert.Equal(request, await installCompletion.Task.WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.False(tile.IsHitTestVisible);
				TaskCompletionSource handlerCompletion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				void OnTilePropertyChanged(object? _, AvaloniaPropertyChangedEventArgs args)
				{
					if (args.Property == InputElement.IsHitTestVisibleProperty && tile.IsHitTestVisible)
					{
						handlerCompletion.TrySetResult();
					}
				}
				tile.PropertyChanged += OnTilePropertyChanged;
				try
				{
					installResult.TrySetException(new InvalidOperationException("Expected install failure."));
					await handlerCompletion.Task.WaitAsync(TimeSpan.FromSeconds(5));
				}
				finally
				{
					tile.PropertyChanged -= OnTilePropertyChanged;
				}
				Assert.Equal(1, item.InstallCalls);
			}
			finally
			{
				window?.Close();
				viewModel.Dispose();
			}
		}

		[AvaloniaFact]
		public void ToolExtensionListCardsReserveTwoDescriptionLines()
		{
			const string shortDescriptionText = "Short extension description.";
			const string longDescriptionText = "This extension description is deliberately long enough to occupy more than one visual line in the constrained list card text column while still being trimmed after the second line.";
			using ToolExtensionItemViewModel shortDescription = CreateExtensionItem("layout-extension-short", shortDescriptionText);
			using ToolExtensionItemViewModel longDescription = CreateExtensionItem("layout-extension-long", longDescriptionText);
			using ToolsView toolsView = new ToolsView();
			ToolsWindowViewModel viewModel = new ToolsWindowViewModel
			{
				ShowToolExtensions = true,
			};
			toolsView.DataContext = viewModel;
			viewModel.FilteredToolExtensions.Add(shortDescription);
			viewModel.FilteredToolExtensions.Add(longDescription);

			Window? window = null;
			try
			{
				window = ShowWindow(toolsView);
				List<Border> cards = GetVisibleToolCards(toolsView);

				Assert.Equal(2, cards.Count);
				TextBlock shortDescriptionSlot = cards.SelectMany(card => card.GetVisualDescendants().OfType<TextBlock>())
					.Single(textBlock => textBlock.Text == shortDescriptionText);
				TextBlock longDescriptionSlot = cards.SelectMany(card => card.GetVisualDescendants().OfType<TextBlock>())
					.Single(textBlock => textBlock.Text == longDescriptionText);

				Assert.Equal(cards[0].Bounds.Height, cards[1].Bounds.Height, 2);
				Assert.Equal(28, shortDescriptionSlot.Bounds.Height, 2);
				Assert.Equal(28, longDescriptionSlot.Bounds.Height, 2);
			}
			finally
			{
				window?.Close();
				viewModel.Dispose();
			}
		}

		[AvaloniaFact]
		public void ToolExtensionListDoesNotShowPolicyOrManagementLabels()
		{
			using ToolExtensionItemViewModel extension = CreateExtensionItem("layout-extension-labels", "Extension label visibility.", management: "install");
			using ToolsView toolsView = new ToolsView();
			ToolsWindowViewModel viewModel = new ToolsWindowViewModel
			{
				ShowToolExtensions = true,
			};
			toolsView.DataContext = viewModel;
			viewModel.FilteredToolExtensions.Add(extension);

			Window? window = null;
			try
			{
				window = ShowWindow(toolsView);
				Border card = Assert.Single(GetVisibleToolCards(toolsView));

				Assert.DoesNotContain(card.GetVisualDescendants().OfType<TextBlock>(), textBlock => textBlock.Text == extension.PolicyText);
				Assert.DoesNotContain(card.GetVisualDescendants().OfType<TextBlock>(), textBlock => textBlock.Text == extension.ManagementText);
			}
			finally
			{
				window?.Close();
				viewModel.Dispose();
			}
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void FailedToolCardShowsFailureReason(bool gridView)
		{
			const string failureMessage = "Access to a tool file or folder was denied. Close Build Storage Tool and apps using its files, then retry. If it persists, ask IT to check folder permissions or security software. Choose Show Log for details.\nTool folder: C:\\Tools\\BuildStorageTool";
			ToolDeploymentInfo deployment = new ToolDeploymentInfo(
				new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")),
				"2.0");
			LayoutToolCatalogItem item = new LayoutToolCatalogItem
			{
				Id = new ToolId("layout-tool-failed"),
				Name = "Build Storage Tool",
				Description = "Tool card description.",
				Latest = deployment,
				Pending = new PendingToolDeploymentInfo(true, failureMessage, deployment, ShowLogLink: true),
			};
			using ToolsWindowItemViewModel toolItem = new ToolsWindowItemViewModel(item, new LayoutToolCatalog());
			using ToolsView toolsView = new ToolsView();
			ToolsWindowViewModel viewModel = new ToolsWindowViewModel { IsGridView = gridView };
			toolsView.DataContext = viewModel;
			viewModel.FilteredItems.Add(toolItem);

			Window? window = null;
			try
			{
				window = ShowWindow(toolsView);
				Border card = Assert.Single(gridView ? GetVisibleToolTiles(toolsView) : GetVisibleToolCards(toolsView));
				TextBlock failureText = Assert.Single(card.GetVisualDescendants().OfType<TextBlock>(), textBlock => textBlock.IsVisible && textBlock.Text == failureMessage);
				TextBlock failureTip = Assert.IsType<TextBlock>(ToolTip.GetTip(failureText));
				failureTip.DataContext = toolItem;
				Assert.Equal(failureMessage, failureTip.Text);
				Assert.Equal(TextWrapping.Wrap, failureTip.TextWrapping);
				Assert.Equal(0, failureTip.MaxLines);
				Assert.Equal(TextTrimming.None, failureTip.TextTrimming);
				Assert.Equal(600, failureTip.MaxWidth);
				Button retryButton = card.GetVisualDescendants().OfType<Button>()
					.Single(button => button.IsVisible && button.Classes.Contains("StatusBadge"));
				Assert.True(retryButton.IsHitTestVisible);
				TextBlock retryTip = Assert.IsType<TextBlock>(ToolTip.GetTip(retryButton));
				retryTip.DataContext = toolItem;
				Assert.Equal(failureMessage, retryTip.Text);
				Assert.Equal(TextWrapping.Wrap, retryTip.TextWrapping);
				Assert.Equal(failureMessage, AutomationProperties.GetHelpText(retryButton));
				Assert.Contains(retryButton.GetVisualDescendants().OfType<TextBlock>(), textBlock => textBlock.IsVisible && textBlock.Text == "Retry");
			}
			finally
			{
				window?.Close();
				viewModel.Dispose();
			}
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void ProfileMenuSavesOneChoiceAndPlayRunsThatChoice(bool gridView)
		{
			string settingsDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", Guid.NewGuid().ToString("N"));
			FileReference settingsFile = new FileReference(Path.Combine(settingsDirectory, "ToolLaunchSettings.json"));
			LayoutProfileToolCatalogItem item = CreateInstallableProfileToolItem("layout-profile-selection");
			item.LaunchSettings = new ToolLaunchSettingsService(settingsFile);
			item.Current = new CurrentToolDeploymentInfo(
				new ToolDeploymentId(BinaryId.Parse("000000000000000000000010")), "1.0", new DirectoryReference(Path.GetTempPath()),
				new ToolConfig { RunCommand = new ToolCommand { FileName = "Tool.exe" } });
			LayoutToolCatalog catalog = new LayoutToolCatalog { Items = new[] { item } };
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog) { IsGridView = gridView };
			using ToolsView toolsView = new ToolsView { DataContext = viewModel };
			Window? window = null;

			try
			{
				window = ShowWindow(toolsView);
				ToolsWindowItemViewModel toolItem = Assert.Single(viewModel.FilteredItems);
				Assert.False(toolItem.ShowRun);
				Assert.True(toolItem.ShowPlay);
				Button play = Assert.Single(toolsView.GetVisualDescendants().OfType<Button>(),
					button => button.IsEffectivelyVisible && HasRowActionName(button, "Run"));
				Assert.Equal("Choose a profile", ToolTip.GetTip(play));
				Tap(window, play);
				Button overflow = Assert.Single(toolsView.GetVisualDescendants().OfType<Button>(),
					button => button.IsEffectivelyVisible && HasRowActionName(button, "Manage"));
				MenuFlyout menu = Assert.IsType<MenuFlyout>(overflow.Flyout);
				Assert.True(menu.IsOpen);
				MenuItem[] choices = menu.Items.OfType<MenuItem>().Where(choice => choice.ToggleType == MenuItemToggleType.Radio).ToArray();
				Assert.Equal(2, choices.Length);
				Assert.All(choices, choice => Assert.False(choice.IsChecked));
				Assert.Equal(choices[0].GroupName, choices[1].GroupName);
				Assert.Same(choices[0], menu.Items[0]);
				Assert.Same(choices[1], menu.Items[1]);
				Assert.Equal(0, item.RunCalls);
				Assert.Equal(0, item.RunProfileCalls);

				TopLevel menuRoot = Assert.IsAssignableFrom<TopLevel>(TopLevel.GetTopLevel(choices[1]));
				menuRoot.UpdateLayout();
				Tap(menuRoot, choices[1]);
				menu.Hide();
				window.UpdateLayout();
				Assert.Equal(item.AvailableProfiles[1].Id, item.SelectedProfile?.Id);
				Assert.Equal(0, item.RunCalls);
				Assert.Equal(0, item.RunProfileCalls);

				viewModel.IsGridView = !gridView;
				window.UpdateLayout();
				overflow = Assert.Single(toolsView.GetVisualDescendants().OfType<Button>(),
					button => button.IsEffectivelyVisible && HasRowActionName(button, "Manage"));
				Tap(window, overflow);
				menu = Assert.IsType<MenuFlyout>(overflow.Flyout);
				choices = menu.Items.OfType<MenuItem>().Where(choice => choice.ToggleType == MenuItemToggleType.Radio).ToArray();
				Assert.False(choices[0].IsChecked);
				Assert.True(choices[1].IsChecked);
				menuRoot = Assert.IsAssignableFrom<TopLevel>(TopLevel.GetTopLevel(choices[0]));
				menuRoot.UpdateLayout();
				Tap(menuRoot, choices[0]);
				menu.Hide();
				window.UpdateLayout();

				item.LaunchSettings = new ToolLaunchSettingsService(settingsFile);
				using ToolsWindowViewModel restoredViewModel = new ToolsWindowViewModel(catalog) { IsGridView = gridView };
				toolsView.DataContext = restoredViewModel;
				window.UpdateLayout();
				Assert.Equal(item.AvailableProfiles[0].Id, item.SelectedProfile?.Id);
				Assert.Equal("Run First profile", Assert.Single(restoredViewModel.FilteredItems).PlayTooltip);
				play = Assert.Single(toolsView.GetVisualDescendants().OfType<Button>(),
					button => button.IsEffectivelyVisible && HasRowActionName(button, "Run"));
				Tap(window, play);
				Assert.Equal(1, item.RunCalls);
				Assert.Equal(1, item.RunProfileCalls);
				Assert.Equal(item.AvailableProfiles[0].Id, item.LastRunProfileId);
				Assert.Equal(0, item.InstallCalls);
				Assert.DoesNotContain(toolsView.GetVisualDescendants().OfType<Border>(),
					border => border.Classes.Contains("ProfilesContainerList") || border.Classes.Contains("ProfileTileGrid"));
			}
			finally
			{
				window?.Close();
				if (Directory.Exists(settingsDirectory))
				{
					Directory.Delete(settingsDirectory, recursive: true);
				}
			}
		}

		[AvaloniaTheory]
		[InlineData(false, false, false)]
		[InlineData(false, true, false)]
		[InlineData(true, false, false)]
		[InlineData(true, true, false)]
		[InlineData(true, false, true)]
		[InlineData(true, true, true)]
		public void ProfileMenuFitsFullNamesOnOneLine(bool gridView, bool hasSelection, bool contextMenu)
		{
			const string longName = "SampleGame.uproject - user.name_HOST-0123456789_Project_Dev-Feature-41 - //Project/Dev-Feature-41";
			const string shortName = "WS1_Dev-Main";
			string settingsDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", Guid.NewGuid().ToString("N"));
			LayoutProfileToolCatalogItem item = CreateInstallableProfileToolItem("layout-long-profile-menu");
			item.AvailableProfiles = new[]
			{
				item.AvailableProfiles[0] with { Name = longName },
				item.AvailableProfiles[1] with { Name = shortName }
			};
			item.LaunchSettings = new ToolLaunchSettingsService(new FileReference(Path.Combine(settingsDirectory, "ToolLaunchSettings.json")));
			if (hasSelection)
			{
				item.SelectProfile(item.AvailableProfiles[0].Id);
			}
			item.Current = new CurrentToolDeploymentInfo(
				new ToolDeploymentId(BinaryId.Parse("000000000000000000000010")), "1.0", new DirectoryReference(Path.GetTempPath()),
				new ToolConfig { RunCommand = new ToolCommand { FileName = "Tool.exe" } });
			LayoutToolCatalog catalog = new LayoutToolCatalog { Items = new[] { item } };
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog) { IsGridView = gridView };
			using ToolsView toolsView = new ToolsView { DataContext = viewModel };
			Window? window = null;
			MenuFlyout? menu = null;

			try
			{
				window = ShowWindow(toolsView);
				// Leave enough display space for the full name and selection gutter.
				window.Width = 1600;
				window.UpdateLayout();
				if (contextMenu)
				{
					Border tile = Assert.Single(GetVisibleToolTiles(toolsView));
					menu = Assert.IsType<MenuFlyout>(tile.ContextFlyout);
					menu.ShowAt(tile);
				}
				else
				{
					Button overflow = Assert.Single(toolsView.GetVisualDescendants().OfType<Button>(),
						button => button.IsEffectivelyVisible && HasRowActionName(button, "Manage"));
					menu = Assert.IsType<MenuFlyout>(overflow.Flyout);
					menu.ShowAt(overflow);
				}
				MenuItem[] choices = menu.Items.OfType<MenuItem>().Where(choice => choice.ToggleType == MenuItemToggleType.Radio).ToArray();
				Assert.Equal(2, choices.Length);
				TopLevel menuRoot = Assert.IsAssignableFrom<TopLevel>(TopLevel.GetTopLevel(choices[0]));
				menuRoot.UpdateLayout();

				TextBlock longLabel = Assert.Single(choices[0].GetVisualDescendants().OfType<TextBlock>(), label => label.Text == longName);
				TextBlock shortLabel = Assert.Single(choices[1].GetVisualDescendants().OfType<TextBlock>(), label => label.Text == shortName);
				Assert.Single(longLabel.TextLayout.TextLines);
				Assert.Single(shortLabel.TextLayout.TextLines);
				Assert.Equal(choices[1].Bounds.Height, choices[0].Bounds.Height);
				ScrollViewer scrollViewer = Assert.Single(choices[0].GetVisualAncestors().OfType<ScrollViewer>());
				Assert.True(scrollViewer.Extent.Width <= scrollViewer.Viewport.Width + 0.5,
					$"Full profile names must fit without horizontal scrolling. Content width={scrollViewer.Extent.Width}, viewport width={scrollViewer.Viewport.Width}.");
				Assert.Equal(longName, AutomationProperties.GetName(choices[0]));
				Assert.Equal(hasSelection, choices[0].IsChecked);
				Assert.False(choices[1].IsChecked);
				Assert.Equal(0, item.RunCalls);
				Assert.Equal(0, item.RunProfileCalls);
			}
			finally
			{
				menu?.Hide();
				window?.Close();
				if (Directory.Exists(settingsDirectory))
				{
					Directory.Delete(settingsDirectory, recursive: true);
				}
			}
		}

		[AvaloniaTheory]
		[InlineData(false, false, false)]
		[InlineData(false, true, false)]
		[InlineData(true, false, false)]
		[InlineData(true, true, false)]
		[InlineData(true, false, true)]
		[InlineData(true, true, true)]
		public void SingleValidProfileDoesNotShowProfileChooser(bool gridView, bool hasSavedSelection, bool contextMenu)
		{
			Exception? testFailure = null;
			DirectoryInfo settingsDirectory = Directory.CreateTempSubdirectory("UnrealToolbox-SingleProfile-");
			try
			{
				LayoutProfileToolCatalogItem item = CreateInstallableProfileToolItem("layout-single-profile");
				ToolLaunchProfile profile = item.AvailableProfiles[0] with { Name = "Profile 1" };
				item.AvailableProfiles = new[] { profile };
				item.LaunchSettings = new ToolLaunchSettingsService(new FileReference(Path.Combine(settingsDirectory.FullName, "ToolLaunchSettings.json")));
				if (hasSavedSelection)
				{
					item.SelectProfile(profile.Id);
				}
				item.Current = new CurrentToolDeploymentInfo(
					profile.Id.DeploymentId!.Value, "1.0", new DirectoryReference(Path.GetTempPath()),
					new ToolConfig { RunCommand = profile.Command });
				LayoutToolCatalog catalog = new LayoutToolCatalog { Items = new[] { item } };
				using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog) { IsGridView = gridView };
				using ToolsView toolsView = new ToolsView { DataContext = viewModel };
				Window? window = null;
				MenuFlyout? menu = null;

				try
				{
					window = ShowWindow(toolsView);
					ToolsWindowItemViewModel row = Assert.Single(viewModel.FilteredItems);
					Assert.Equal(1, row.ProfileCount);
					Assert.False(row.HasProfiles);
					Assert.Empty(row.Profiles);
					Assert.True(row.ShowRun);
					if (contextMenu)
					{
						Border tile = Assert.Single(GetVisibleToolTiles(toolsView));
						menu = Assert.IsType<MenuFlyout>(tile.ContextFlyout);
						menu.ShowAt(tile);
					}
					else
					{
						Button overflow = Assert.Single(toolsView.GetVisualDescendants().OfType<Button>(),
							button => button.IsEffectivelyVisible && HasRowActionName(button, "Manage"));
						menu = Assert.IsType<MenuFlyout>(overflow.Flyout);
						menu.ShowAt(overflow);
					}
					Assert.True(menu.IsOpen);
					Assert.DoesNotContain(menu.Items.OfType<MenuItem>(), choice => choice.ToggleType == MenuItemToggleType.Radio);
					Assert.DoesNotContain(menu.Items.OfType<Control>(), control => control.Classes.Contains("ProfileMenuEntry"));
					Assert.Contains(menu.Items.OfType<MenuItem>(), action => action.Header as string == "Run" && action.IsVisible);
					MenuItem terminalAction = Assert.Single(menu.Items.OfType<MenuItem>(), action => action.Header as string == "Run in terminal");
					Assert.Equal(OperatingSystem.IsWindows(), terminalAction.IsVisible);
					Assert.Equal(hasSavedSelection, item.HasSavedProfileSelection);
					Assert.Equal(profile.Id, item.SelectedProfile?.Id);
					Assert.Equal(0, item.RunCalls);
					menu.Hide();

					Button play = Assert.Single(toolsView.GetVisualDescendants().OfType<Button>(),
						button => button.IsEffectivelyVisible && HasRowActionName(button, "Run"));
					Tap(window, play);
					Assert.Equal(1, item.RunCalls);
					Assert.Equal(profile.Id, item.LastRunProfileId);
					Assert.Equal(hasSavedSelection, item.HasSavedProfileSelection);
					Assert.False(menu.IsOpen);
				}
				finally
				{
					menu?.Hide();
					window?.Close();
				}
			}
			catch (Exception exception)
			{
				testFailure = exception;
				throw;
			}
			finally
			{
				try
				{
					if (Directory.Exists(settingsDirectory.FullName))
					{
						settingsDirectory.Delete(recursive: true);
					}
				}
				catch (Exception cleanupFailure) when (testFailure != null)
				{
					throw new AggregateException("The test and its temporary settings cleanup both failed.", testFailure, cleanupFailure);
				}
			}
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void MissingSavedProfileOpensChooserInsteadOfRunningAnotherProfile(bool gridView)
		{
			string settingsDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", Guid.NewGuid().ToString("N"));
			LayoutProfileToolCatalogItem item = CreateInstallableProfileToolItem("layout-missing-profile");
			item.LaunchSettings = new ToolLaunchSettingsService(new FileReference(Path.Combine(settingsDirectory, "ToolLaunchSettings.json")));
			item.Current = new CurrentToolDeploymentInfo(
				new ToolDeploymentId(BinaryId.Parse("000000000000000000000010")), "1.0", new DirectoryReference(Path.GetTempPath()),
				new ToolConfig { RunCommand = new ToolCommand { FileName = "Tool.exe" } });
			ToolLaunchProfile selected = item.AvailableProfiles[0];
			ToolLaunchProfile remaining = item.AvailableProfiles[1] with { Command = new ToolCommand { FileName = "Other.exe" } };
			item.SelectProfile(selected.Id);
			item.AvailableProfiles = new[] { remaining };
			LayoutToolCatalog catalog = new LayoutToolCatalog { Items = new[] { item } };
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog) { IsGridView = gridView };
			using ToolsView toolsView = new ToolsView { DataContext = viewModel };
			Window? window = null;

			try
			{
				window = ShowWindow(toolsView);
				Assert.False(Assert.Single(viewModel.FilteredItems).ShowRun);
				Button play = Assert.Single(toolsView.GetVisualDescendants().OfType<Button>(),
					button => button.IsEffectivelyVisible && HasRowActionName(button, "Run"));
				Tap(window, play);
				Button overflow = Assert.Single(toolsView.GetVisualDescendants().OfType<Button>(),
					button => button.IsEffectivelyVisible && HasRowActionName(button, "Manage"));
				MenuFlyout menu = Assert.IsType<MenuFlyout>(overflow.Flyout);
				Assert.True(menu.IsOpen);
				MenuItem choice = Assert.Single(menu.Items.OfType<MenuItem>(), menuItem => menuItem.ToggleType == MenuItemToggleType.Radio);
				Assert.False(choice.IsChecked);
				Assert.Equal(remaining.Name, Assert.IsType<TextBlock>(choice.Header).Text);
				Assert.Equal(remaining.Name, AutomationProperties.GetName(choice));
				Assert.Equal(0, item.RunCalls);
				menu.Hide();

				item.AvailableProfiles = Array.Empty<ToolLaunchProfile>();
				item.RaiseChanged();
				window.UpdateLayout();
				play = Assert.Single(toolsView.GetVisualDescendants().OfType<Button>(),
					button => button.IsEffectivelyVisible && HasRowActionName(button, "Run"));
				Tap(window, play);
				overflow = Assert.Single(toolsView.GetVisualDescendants().OfType<Button>(),
					button => button.IsEffectivelyVisible && HasRowActionName(button, "Manage"));
				menu = Assert.IsType<MenuFlyout>(overflow.Flyout);
				Assert.True(menu.IsOpen);
				Assert.DoesNotContain(menu.Items.OfType<MenuItem>(), menuItem => menuItem.ToggleType == MenuItemToggleType.Radio);
				Assert.Contains(menu.Items.OfType<MenuItem>(), menuItem => !menuItem.IsEnabled && menuItem.Header as string == "Selected profile is unavailable");
				Assert.True(item.HasSavedProfileSelection);
				Assert.Equal(0, item.RunCalls);
				Assert.Equal(0, item.RunProfileCalls);
				menu.Hide();

				item.Current = new CurrentToolDeploymentInfo(
					new ToolDeploymentId(BinaryId.Parse("000000000000000000000011")), "2.0", new DirectoryReference(Path.GetTempPath()), new ToolConfig());
				item.RaiseChanged();
				window.UpdateLayout();
				Assert.True(Assert.Single(viewModel.FilteredItems).ShowOpenFolder);
				Assert.False(Assert.Single(viewModel.FilteredItems).ShowPlay);
				Assert.DoesNotContain(toolsView.GetVisualDescendants().OfType<Button>(),
					button => button.IsEffectivelyVisible && HasRowActionName(button, "Run"));
				Assert.True(item.HasSavedProfileSelection);
			}
			finally
			{
				window?.Close();
				if (Directory.Exists(settingsDirectory))
				{
					Directory.Delete(settingsDirectory, recursive: true);
				}
			}
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void RowActionNamesSayWhichToolTheyActOn(bool gridView)
		{
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(
				new ToolDeploymentId(BinaryId.Parse("000000000000000000000102")), "2.0", new DirectoryReference(Path.GetTempPath()),
				new ToolConfig { RunCommand = new ToolCommand { FileName = "layout-tool.exe" } });
			using ToolsWindowItemViewModel sprocket = new ToolsWindowItemViewModel(
				new LayoutToolCatalogItem { Id = new ToolId("layout-sprocket"), Name = "Sprocket", Description = "Tool card description.", Current = current }, new LayoutToolCatalog());
			using ToolsWindowItemViewModel gizmo = new ToolsWindowItemViewModel(
				new LayoutToolCatalogItem { Id = new ToolId("layout-gizmo"), Name = "Gizmo", Description = "Tool card description.", Current = current }, new LayoutToolCatalog());
			using ToolsView toolsView = new ToolsView();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel { IsGridView = gridView };
			viewModel.FilteredItems.Add(sprocket);
			viewModel.FilteredItems.Add(gizmo);
			toolsView.DataContext = viewModel;
			Window? window = null;

			try
			{
				window = ShowWindow(toolsView);
				// Screen readers and UI automation find a row action by name alone, so the name must identify its tool.
				Button[] buttons = toolsView.GetVisualDescendants().OfType<Button>().Where(button => button.IsEffectivelyVisible).ToArray();
				foreach (string name in new[] { "Sprocket", "Gizmo" })
				{
					Assert.Single(buttons, button => AutomationProperties.GetName(button) == "Run " + name);
					Assert.Single(buttons, button => AutomationProperties.GetName(button) == "Manage " + name);
				}
			}
			finally
			{
				window?.Close();
			}
		}

		[AvaloniaFact]
		public void ToolListAlignsStatusAndVersionRightEdgesWhenRunActionIsShown()
		{
			using ToolsWindowItemViewModel readyToInstall = CreateToolItem(
				"layout-tool-ready",
				latest: new ToolDeploymentInfo(new ToolDeploymentId(BinaryId.Parse("000000000000000000000101")), "1.0"));
			using ToolsWindowItemViewModel installed = CreateToolItem(
				"layout-tool-installed",
				current: new CurrentToolDeploymentInfo(
					new ToolDeploymentId(BinaryId.Parse("000000000000000000000102")),
					"2.0",
					new DirectoryReference(Path.GetTempPath()),
					new ToolConfig { RunCommand = new ToolCommand { FileName = "layout-tool.exe" } }));
			using ToolsView toolsView = new ToolsView();
			ToolsWindowViewModel viewModel = new ToolsWindowViewModel();
			toolsView.DataContext = viewModel;
			viewModel.FilteredItems.Add(readyToInstall);
			viewModel.FilteredItems.Add(installed);

			Window? window = null;
			try
			{
				window = ShowWindow(toolsView);
				List<Border> cards = GetVisibleToolCards(toolsView);
				Assert.Equal(2, cards.Count);
				Assert.False(readyToInstall.ShowRun);
				Assert.True(installed.ShowRun);
				Assert.All(cards, card => Assert.DoesNotContain(card.GetVisualDescendants().OfType<Button>(),
					button => button.IsVisible && AutomationProperties.GetName(button) == "Show profiles"));
				Button runButton = Assert.Single(cards[1].GetVisualDescendants().OfType<Button>(), button => HasRowActionName(button, "Run"));
				Assert.True(runButton.IsVisible);

				Button installPill = cards[0].GetVisualDescendants().OfType<Button>()
					.Single(button => button.IsVisible && button.Classes.Contains("StatusBadge"));
				Button installedPill = cards[1].GetVisualDescendants().OfType<Button>()
					.Single(button => button.IsVisible && button.Classes.Contains("StatusBadge"));
				TextBlock installVersion = cards[0].GetVisualDescendants().OfType<TextBlock>()
					.Single(textBlock => textBlock.IsVisible && textBlock.Text == readyToInstall.VersionText);
				TextBlock installedVersion = cards[1].GetVisualDescendants().OfType<TextBlock>()
					.Single(textBlock => textBlock.IsVisible && textBlock.Text == installed.VersionText);

				Assert.Equal(GetHorizontalRight(installPill, toolsView), GetHorizontalRight(installedPill, toolsView), 2);
				Assert.Equal(GetHorizontalRight(installVersion, toolsView), GetHorizontalRight(installedVersion, toolsView), 2);
			}
			finally
			{
				window?.Close();
				viewModel.Dispose();
			}
		}

		[AvaloniaFact]
		public void ToolExtensionListAlignsStatusAndVersionRightEdges()
		{
			ClaudeHostToolExtensionManager manager = new ClaudeHostToolExtensionManager();
			using ToolExtensionItemViewModel readyToInstall = new ToolExtensionItemViewModel(
				CreateTemplateExtension("layout-extension-ready") with { Version = "1.0" },
				manager);
			using ToolExtensionItemViewModel installed = new ToolExtensionItemViewModel(
				CreateTemplateExtension("layout-extension-installed") with { Version = "2.0" },
				manager);
			installed.StatusText = "Installed";
			installed.ActionText = String.Empty;
			installed.ShowAction = false;
			installed.MatchesInstalledFilter = true;

			using ToolsView toolsView = new ToolsView();
			ToolsWindowViewModel viewModel = new ToolsWindowViewModel
			{
				ShowToolExtensions = true,
			};
			toolsView.DataContext = viewModel;
			viewModel.FilteredToolExtensions.Add(readyToInstall);
			viewModel.FilteredToolExtensions.Add(installed);

			Window? window = null;
			try
			{
				window = ShowWindow(toolsView);
				List<Border> cards = GetVisibleToolCards(toolsView);
				Assert.Equal(2, cards.Count);

				Button installPill = cards[0].GetVisualDescendants().OfType<Button>()
					.Single(button => button.IsVisible && button.Classes.Contains("InstallAction"));
				Border installedPill = cards[1].GetVisualDescendants().OfType<Border>()
					.Single(border => border.IsVisible && border.Classes.Contains("StatusBadge"));
				TextBlock installVersion = cards[0].GetVisualDescendants().OfType<TextBlock>()
					.Single(textBlock => textBlock.Text == readyToInstall.VersionText);
				TextBlock installedVersion = cards[1].GetVisualDescendants().OfType<TextBlock>()
					.Single(textBlock => textBlock.Text == installed.VersionText);

				Assert.Equal(GetHorizontalRight(installPill, toolsView), GetHorizontalRight(installedPill, toolsView), 2);
				Assert.Equal(GetHorizontalRight(installVersion, toolsView), GetHorizontalRight(installedVersion, toolsView), 2);
			}
			finally
			{
				window?.Close();
				viewModel.Dispose();
			}
		}

		[AvaloniaFact]
		public void ToolExtensionListDoesNotShiftStatusAndVersionWhenUninstallActionAppears()
		{
			ClaudeHostToolExtensionManager manager = new ClaudeHostToolExtensionManager();
			List<ToolExtensionItemViewModel> readyToInstall = Enumerable.Range(0, 12)
				.Select(index => new ToolExtensionItemViewModel(
					CreateTemplateExtension($"layout-extension-stable-ready-{index}") with { Version = "1.0" },
					manager))
				.ToList();
			using ToolExtensionItemViewModel installed = new ToolExtensionItemViewModel(
				CreateTemplateExtension("layout-extension-stable-installed") with { Version = "2.0" },
				manager);
			installed.StatusText = "Installed";
			installed.ActionText = String.Empty;
			installed.ShowAction = false;
			installed.MatchesInstalledFilter = true;

			using ToolsView toolsView = new ToolsView();
			ToolsWindowViewModel viewModel = new ToolsWindowViewModel
			{
				ShowToolExtensions = true,
			};
			toolsView.DataContext = viewModel;
			foreach (ToolExtensionItemViewModel item in readyToInstall)
			{
				viewModel.FilteredToolExtensions.Add(item);
			}
			viewModel.FilteredToolExtensions.Add(installed);

			Window? window = null;
			try
			{
				window = ShowWindow(toolsView);
				Border initialCard = GetVisibleToolCards(toolsView)[0];
				Button initialPill = initialCard.GetVisualDescendants().OfType<Button>()
					.Single(button => button.IsVisible && button.Classes.Contains("InstallAction"));
				TextBlock initialVersion = initialCard.GetVisualDescendants().OfType<TextBlock>()
					.Single(textBlock => textBlock.Text == readyToInstall[0].VersionText);
				double initialPillRight = GetHorizontalRight(initialPill, toolsView);
				double initialVersionRight = GetHorizontalRight(initialVersion, toolsView);

				ListBox extensionList = toolsView.GetVisualDescendants().OfType<ListBox>()
					.Single(listBox => listBox.Classes.Contains("ToolExtensionList"));
				extensionList.ScrollIntoView(installed);
				window.UpdateLayout();

				Border updatedCard = GetVisibleToolCards(toolsView)
					.First(card => card.GetVisualDescendants().OfType<Button>()
						.Any(button => button.IsVisible && button.Classes.Contains("InstallAction")));
				Button updatedPill = updatedCard.GetVisualDescendants().OfType<Button>()
					.Single(button => button.IsVisible && button.Classes.Contains("InstallAction"));
				TextBlock updatedVersion = updatedCard.GetVisualDescendants().OfType<TextBlock>()
					.Single(textBlock => textBlock.Text == "Version 1.0");

				Assert.True(installed.ShowUninstallActionIcon);
				Assert.Equal(initialPillRight, GetHorizontalRight(updatedPill, toolsView), 2);
				Assert.Equal(initialVersionRight, GetHorizontalRight(updatedVersion, toolsView), 2);
			}
			finally
			{
				window?.Close();
				viewModel.Dispose();
				foreach (ToolExtensionItemViewModel item in readyToInstall)
				{
					item.Dispose();
				}
			}
		}

		[AvaloniaFact]
		public void ToolExtensionListAlignsHostLogosAndStatusBadges()
		{
			ClaudeHostToolExtensionManager manager = new ClaudeHostToolExtensionManager();
			using ToolExtensionItemViewModel readyToInstall = new ToolExtensionItemViewModel(
				CreateTemplateExtension("layout-extension-ready", "Short description.", management: "guide", displayName: "A deliberately wide extension title for layout testing"),
				manager);
			using ToolExtensionItemViewModel installed = new ToolExtensionItemViewModel(
				CreateTemplateExtension("layout-extension-installed", "Another short description.", management: "guide", displayName: "Short extension"),
				manager);
			readyToInstall.StatusText = "Ready to install";
			readyToInstall.ActionText = String.Empty;
			readyToInstall.ShowAction = false;
			installed.StatusText = "Installed";
			installed.ActionText = String.Empty;
			installed.ShowAction = false;
			installed.MatchesInstalledFilter = true;

			using ToolsView toolsView = new ToolsView();
			ToolsWindowViewModel viewModel = new ToolsWindowViewModel
			{
				ShowToolExtensions = true,
			};
			toolsView.DataContext = viewModel;
			viewModel.FilteredToolExtensions.Add(readyToInstall);
			viewModel.FilteredToolExtensions.Add(installed);

			Window? window = null;
			try
			{
				window = ShowWindow(toolsView);
				List<Border> cards = GetVisibleToolCards(toolsView);
				Assert.Equal(2, cards.Count);
				List<Border> hostLogos = cards
					.Select(card => card.GetVisualDescendants().OfType<Border>()
						.Single(border => border.IsVisible && border.Width == 22 && border.Height == 22))
					.ToList();
				List<TextBlock> statusBadges = new List<TextBlock>
				{
					cards[0].GetVisualDescendants().OfType<TextBlock>().Single(textBlock => textBlock.Text == readyToInstall.StatusText),
					cards[1].GetVisualDescendants().OfType<TextBlock>().Single(textBlock => textBlock.Text == installed.StatusText),
				};

				Assert.Equal(GetHorizontalRight(hostLogos[0], toolsView), GetHorizontalRight(hostLogos[1], toolsView), 2);
				Assert.Equal(GetHorizontalRight(statusBadges[0], toolsView), GetHorizontalRight(statusBadges[1], toolsView), 2);
			}
			finally
			{
				window?.Close();
				viewModel.Dispose();
			}
		}

		static ToolsWindowItemViewModel CreateToolItem(
			string id,
			string description = "Tool card description.",
			ToolDeploymentInfo? latest = null,
			CurrentToolDeploymentInfo? current = null)
		{
			LayoutToolCatalogItem item = new LayoutToolCatalogItem
			{
				Id = new ToolId(id),
				Name = "Layout tool",
				Description = description,
				Latest = latest,
				Current = current,
			};
			return new ToolsWindowItemViewModel(item, new LayoutToolCatalog());
		}

		static LayoutToolCatalogItem CreateInstallableToolItem(string id)
		{
			return new LayoutToolCatalogItem
			{
				Id = new ToolId(id),
				Name = "Layout tool",
				Description = "Tool card description.",
				Latest = new ToolDeploymentInfo(new ToolDeploymentId(BinaryId.Parse("000000000000000000000011")), "2.0"),
				SupportsManagedRootSelection = true,
			};
		}

		static LayoutProfileToolCatalogItem CreateInstallableProfileToolItem(string id)
		{
			return new LayoutProfileToolCatalogItem
			{
				Id = new ToolId(id),
				Name = "Layout tool",
				Description = "Tool card description.",
				Latest = new ToolDeploymentInfo(new ToolDeploymentId(BinaryId.Parse("000000000000000000000011")), "2.0"),
				SupportsManagedRootSelection = true,
			};
		}

		static ToolExtensionItemViewModel CreateExtensionItem(string id, string description, string policy = "optional", string management = "guide")
			=> new ToolExtensionItemViewModel(CreateTemplateExtension(id, description, policy, management), NullToolExtensionManager.Instance);

		static void AssertCardHoverBrightens(Window window, Border card)
		{
			Point? cardOffset = card.TranslatePoint(default, window);
			Assert.True(cardOffset.HasValue);
			window.MouseMove(cardOffset.GetValueOrDefault() + new Point(card.Bounds.Width / 2, card.Bounds.Height / 2));
			Assert.Equal(Color.Parse("#303034"), Assert.IsAssignableFrom<ISolidColorBrush>(card.Background).Color);
			window.MouseMove(new Point(1, 1));
			Assert.Equal(Color.Parse("#242428"), Assert.IsAssignableFrom<ISolidColorBrush>(card.Background).Color);
		}

		static Window ShowWindow(Control content)
		{
			Window window = new Window
			{
				Width = 900,
				Height = 500,
				RequestedThemeVariant = ThemeVariant.Dark,
			};
			window.Styles.Add(new FluentAvaloniaTheme());
			window.Content = content;
			window.Show();
			window.UpdateLayout();
			return window;
		}

		static void Tap(TopLevel window, Control control, RawInputModifiers modifiers = RawInputModifiers.None)
		{
			Point? offset = control.TranslatePoint(default, window);
			Assert.True(offset.HasValue, "The tile must be attached to the rendered window before it can be tapped.");

			Point position = new Point(
				offset.GetValueOrDefault().X + control.Bounds.Width / 2,
				offset.GetValueOrDefault().Y + control.Bounds.Height / 2);
			window.MouseDown(position, MouseButton.Left, modifiers);
			window.MouseUp(position, MouseButton.Left, modifiers);
		}

		static double GetVerticalSpacing(Control view)
		{
			List<Border> cards = GetVisibleToolCards(view);
			Assert.Equal(2, cards.Count);

			double firstBottom = GetVerticalOffset(cards[0], view) + cards[0].Bounds.Height;
			double secondTop = GetVerticalOffset(cards[1], view);
			return secondTop - firstBottom;
		}

		static double GetVerticalStride(Control view)
		{
			List<Border> cards = GetVisibleToolCards(view);
			Assert.Equal(2, cards.Count);

			return GetVerticalOffset(cards[1], view) - GetVerticalOffset(cards[0], view);
		}

		static List<Border> GetVisibleToolCards(Control view)
		{
			return view.GetVisualDescendants()
				.OfType<Border>()
				.Where(border => border.Classes.Contains("ToolCard") && border.IsVisible && border.Bounds.Height > 0)
				.OrderBy(border => GetVerticalOffset(border, view))
				.ToList();
		}

		static List<Border> GetVisibleToolTiles(Control view)
		{
			return view.GetVisualDescendants()
				.OfType<Border>()
				.Where(border => border.Classes.Contains("ToolTile") && border.IsVisible && border.Bounds.Height > 0)
				.ToList();
		}

		static bool HasRowActionName(Button button, string action)
		{
			return button.DataContext is ToolsWindowItemViewModel row && AutomationProperties.GetName(button) == action + " " + row.Name;
		}

		static void AssertDescriptionTooltip(Border card, string description)
		{
			TextBlock descriptionText = card.GetVisualDescendants().OfType<TextBlock>().Single(textBlock => textBlock.Text == description);
			TextBlock tooltip = Assert.IsType<TextBlock>(ToolTip.GetTip(descriptionText));
			tooltip.DataContext = card.DataContext;

			Assert.Equal(description, tooltip.Text);
			Assert.Equal(TextWrapping.Wrap, tooltip.TextWrapping);
			Assert.Equal(TextTrimming.None, tooltip.TextTrimming);
			Assert.Equal(0, tooltip.MaxLines);
		}

		static double GetVerticalOffset(Control control, Control root)
		{
			Point? offset = control.TranslatePoint(default, root);
			Assert.True(offset.HasValue, "The card must be attached to the rendered list before measuring it.");
			return offset.GetValueOrDefault().Y;
		}

		static double GetHorizontalRight(Control control, Control root)
		{
			Point? offset = control.TranslatePoint(default, root);
			Assert.True(offset.HasValue, "The control must be attached to the rendered list before measuring it.");
			return offset.GetValueOrDefault().X + control.Bounds.Width;
		}

		class LayoutToolCatalogItem : IToolCatalogItem
		{
			public ToolId Id { get; set; } = new ToolId("layout-tool");
			public string Name { get; set; } = String.Empty;
			public string Description { get; set; } = String.Empty;
			public ToolDeploymentInfo? Latest { get; set; }
			public bool IsInstallReady { get; set; } = true;
			public CurrentToolDeploymentInfo? Current { get; set; }
			public bool SupportsManagedRootSelection { get; set; }
			public string? ManagedToolsRoot { get; set; }
			public string? LifecycleError { get; set; }
			public bool CanRetrySaving { get; set; }
			public bool CanRecheckLocation { get; set; }
			public string? RecoveryAction { get; private set; }
			public Task RetrySavingAsync()
			{
				RecoveryAction = "Retry saving";
				return Task.CompletedTask;
			}
			public Task RecheckLocationAsync()
			{
				RecoveryAction = "Recheck location";
				return Task.CompletedTask;
			}
			public bool CanForgetInstallation { get; set; }
			public int ForgetCalls { get; private set; }
			public CurrentToolDeploymentInfo? ForgottenDeployment { get; private set; }
			public TaskCompletionSource ForgetCompletion { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public Task ForgetInstallationAsync(CurrentToolDeploymentInfo expectedDeployment)
			{
				ForgetCalls++;
				ForgottenDeployment = expectedDeployment;
				Current = null;
				LifecycleError = null;
				CanForgetInstallation = false;
				RaiseChanged();
				ForgetCompletion.TrySetResult();
				return Task.CompletedTask;
			}

			public ManagedToolInstallRequest? InstallRequest { get; private set; }
			public TaskCompletionSource<ManagedToolInstallRequest?>? InstallCompletion { get; set; }
			public Task? InstallTask { get; set; }
			public int InstallCalls { get; private set; }
			public int InstallAsyncCalls { get; private set; }
			public PendingToolDeploymentInfo? Pending { get; init; }
			public ToolSourceInfo? Source { get; init; }
			public IReadOnlyList<string> DependencyNames { get; } = Array.Empty<string>();
			public IReadOnlyList<string> RequiredByNames { get; } = Array.Empty<string>();
			public IReadOnlyList<ToolExtensionInfo> ToolExtensions { get; } = Array.Empty<ToolExtensionInfo>();
			public bool IsPinned { get; init; }
			public int PinOrder { get; init; }
			public event Action? OnItemChanged;
			public void RaiseChanged() => OnItemChanged?.Invoke();

			public void Cancel() { }
			public void Install()
			{
				InstallCalls++;
				InstallCompletion?.TrySetResult(null);
				if (InstallException != null)
				{
					throw InstallException;
				}
			}
			public Exception? InstallException { get; set; }
			public Task InstallAsync(ManagedToolInstallRequest request)
			{
				InstallCalls++;
				InstallAsyncCalls++;
				InstallRequest = request;
				InstallCompletion?.TrySetResult(request);
				return InstallTask ?? (InstallException == null ? Task.CompletedTask : Task.FromException(InstallException));
			}
			public void Uninstall() { }
			public int RunCalls { get; private set; }
			public virtual void Run() => RunCalls++;
			public void OpenDirectory() { }
		}

		sealed class LayoutProfileToolCatalogItem : LayoutToolCatalogItem, IToolProfileCatalogItem
		{
			static readonly IReadOnlyList<ToolLaunchProfile> s_profiles = new[]
			{
				new ToolLaunchProfile
				{
					Id = new ToolLaunchProfileId
					{
						DeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000010")),
						ToolDefinedIndex = 0,
					},
					Name = "First profile",
					Command = new ToolCommand { FileName = "Tool.exe" },
				},
				new ToolLaunchProfile
				{
					Id = new ToolLaunchProfileId
					{
						DeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000010")),
						ToolDefinedIndex = 1,
					},
					Name = "Second profile",
					Command = new ToolCommand { FileName = "Tool.exe" },
				},
			};

			public IToolLaunchSettingsService LaunchSettings { get; set; } = NullToolLaunchSettingsService.Instance;
			public IReadOnlyList<ToolLaunchProfile> AvailableProfiles { get; set; } = s_profiles;
			public bool HasSavedProfileSelection => LaunchSettings.GetSelectedProfile(Id) != null;
			public ToolLaunchProfile? SelectedProfile => LaunchSettings.GetSelectedProfile(Id) is ToolLaunchProfileSelection selection
				? selection.Resolve(AvailableProfiles)
				: AvailableProfiles.Count == 1 ? AvailableProfiles[0] : null;
			public bool CanRun => SelectedProfile != null;
			public IReadOnlyList<ToolLaunchProfile> GetProfiles() => AvailableProfiles;
			public void SelectProfile(ToolLaunchProfileId profileId)
			{
				LaunchSettings.SetSelectedProfile(Id, ToolLaunchProfileSelection.FromProfile(AvailableProfiles.Single(profile => profile.Id == profileId)));
				RaiseChanged();
			}
			public override void Run()
			{
				base.Run();
				if (SelectedProfile is ToolLaunchProfile profile)
				{
					RunProfile(profile.Id);
				}
			}
			public int RunProfileCalls { get; private set; }
			public ToolLaunchProfileId? LastRunProfileId { get; private set; }
			public bool RunProfile(ToolLaunchProfileId profileId)
			{
				RunProfileCalls++;
				LastRunProfileId = profileId;
				return true;
			}
		}

		sealed class LayoutToolCatalog : IToolCatalog
		{
			public bool AutoUpdate { get; set; }
			public Task InitialRefreshCompletedTask { get; } = Task.CompletedTask;
			public IReadOnlyList<IToolCatalogItem> Items { get; init; } = Array.Empty<IToolCatalogItem>();
			public int RequestUpdateCount { get; private set; }
			public event Action? OnItemsChanged;

			public Task<ToolCatalogRefreshResult> RequestUpdateAsync(CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				RequestUpdate();
				return Task.FromResult(ToolCatalogRefreshResult.Success);
			}

			public void RequestUpdate()
			{
				RequestUpdateCount++;
			}
			public void RaiseItemsChanged() => OnItemsChanged?.Invoke();
			public void SetPinned(ToolId id, bool pinned) { }
		}

		sealed class UninstallableToolExtensionManager : IToolExtensionManager
		{
			public bool CanInstall(ToolExtensionInfo extension) => false;
			public bool CanUninstall(ToolExtensionInfo extension) => true;
			public bool CanInstallHost(ToolExtensionInfo extension) => false;
			public ToolExtensionHostInfo? GetHostInfo(ToolExtensionInfo extension) => null;
			public Task<ToolExtensionState> GetStateAsync(ToolExtensionInfo extension, CancellationToken cancellationToken) => Task.FromResult(ToolExtensionState.Installed);
			public void InvalidateStateCache() { }
			public Task<ToolExtensionInstallResult> InstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken) => Task.FromResult(new ToolExtensionInstallResult(false, "Install should not be called."));
			public Task<ToolExtensionInstallResult> UninstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken) => Task.FromResult(new ToolExtensionInstallResult(true, String.Empty));
			public Task<ToolExtensionInstallResult> InstallHostAsync(ToolExtensionInfo extension, CancellationToken cancellationToken) => Task.FromResult(new ToolExtensionInstallResult(false, "Host setup should not be called."));
		}

		sealed class ClaudeHostToolExtensionManager : IToolExtensionManager
		{
			public ToolExtensionState State { get; init; } = ToolExtensionState.NotInstalled;

			readonly ToolExtensionHostInfo _hostInfo = new ToolExtensionHostInfo
			{
				Host = "claude",
				DisplayName = "Claude Plugin",
				Icon = new ToolExtensionHostIconDeploySettings
				{
					Type = "file",
					FileName = "Resources/UnrealEngineLogo.png",
				},
			};

			public bool CanInstall(ToolExtensionInfo extension) => true;
			public bool CanUninstall(ToolExtensionInfo extension) => true;
			public bool CanInstallHost(ToolExtensionInfo extension) => false;
			public ToolExtensionHostInfo? GetHostInfo(ToolExtensionInfo extension) => _hostInfo;
			public Task<ToolExtensionState> GetStateAsync(ToolExtensionInfo extension, CancellationToken cancellationToken) => Task.FromResult(State);
			public void InvalidateStateCache() { }
			public Task<ToolExtensionInstallResult> InstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken) => Task.FromResult(new ToolExtensionInstallResult(true, String.Empty));
			public Task<ToolExtensionInstallResult> UninstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken) => Task.FromResult(new ToolExtensionInstallResult(true, String.Empty));
			public Task<ToolExtensionInstallResult> InstallHostAsync(ToolExtensionInfo extension, CancellationToken cancellationToken) => Task.FromResult(new ToolExtensionInstallResult(false, "Host setup should not be called."));
		}

		static ToolExtensionInfo CreateTemplateExtension(string id = "template-accessibility", string? description = null, string policy = "optional", string management = "guide", string? displayName = null)
		{
			string resolvedDisplayName = displayName ?? "Template accessibility";
			return new ToolExtensionInfo
			{
				ToolId = new ToolId(id),
				ToolName = resolvedDisplayName,
				SourceName = "template-tests",
				Host = "template-host",
				Kind = "pluginPackage",
				Id = id,
				DisplayName = resolvedDisplayName,
				Description = description,
				Policy = policy,
				Management = management,
				Version = "1.0",
				Parameters = new Dictionary<string, string>(),
			};
		}

	}
}
