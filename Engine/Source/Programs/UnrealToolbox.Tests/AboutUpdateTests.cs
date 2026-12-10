// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Linq;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.Threading;
using Avalonia.VisualTree;
using FluentAvalonia.Styling;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.DependencyInjection;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class AboutUpdateTests
	{
		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void AboutReflectsReadyUpdatesAndInvokesTheSharedRestartAction(bool initiallyAvailable)
		{
			int restartRequests = 0;
			SelfUpdateViewModel viewModel = new SelfUpdateViewModel(() => restartRequests++)
			{
				IsUpdateAvailable = initiallyAvailable
			};
			using ServiceProvider services = new ServiceCollection()
				.AddSingleton<IHordeClientProvider, NullHordeClientProvider>()
				.AddSingleton(viewModel)
				.BuildServiceProvider();
			Application application = Assert.IsAssignableFrom<Application>(Application.Current);
			FluentAvaloniaTheme theme = new FluentAvaloniaTheme();
			application.Styles.Add(theme);
			SettingsWindow? window = null;
			try
			{
				window = new SettingsWindow(services);
				window.Show();
				window.ShowPage(ToolboxPage.About);
				window.UpdateLayout();
				Dispatcher.UIThread.RunJobs();
				FANavigationViewItem aboutItem = Assert.IsType<FANavigationViewItem>(window.FindControl<FANavigationViewItem>("_aboutNavItem"));
				FAInfoBadge badge = Assert.IsType<FAInfoBadge>(aboutItem.InfoBadge);
				ContentControl contentHost = Assert.IsType<ContentControl>(window.FindControl<ContentControl>("_contentHost"));
				AboutPage page = Assert.IsType<AboutPage>(contentHost.Content);
				Button button = Assert.IsType<Button>(page.FindControl<Button>("_updateAndRestartButton"));

				Assert.Equal(initiallyAvailable, badge.IsVisible);
				Assert.Equal(initiallyAvailable, button.IsVisible);
				Assert.Equal(initiallyAvailable, button.IsEnabled);
				Assert.Equal(initiallyAvailable, viewModel.UpdateAndRestartCommand.CanExecute(null));
				Assert.Equal(0, restartRequests);

				viewModel.IsUpdateAvailable = true;
				Assert.True(badge.IsVisible);
				window.UpdateLayout();
				Viewbox icon = Assert.Single(aboutItem.GetVisualDescendants().OfType<Viewbox>(), control => control.Name == "IconBox");
				Point badgeCenter = Assert.IsType<Point>(badge.TranslatePoint(new Point(badge.Bounds.Width / 2, badge.Bounds.Height / 2), aboutItem));
				Point iconCorner = Assert.IsType<Point>(icon.TranslatePoint(new Point(icon.Bounds.Width, 0), aboutItem));
				Assert.InRange(badge.Bounds.Width, 4, 8);
				Assert.Equal(badge.Bounds.Width, badge.Bounds.Height);
				Assert.Equal(iconCorner.X, badgeCenter.X, precision: 1);
				Assert.Equal(iconCorner.Y, badgeCenter.Y, precision: 1);
				Assert.True(button.IsVisible);
				Assert.True(button.IsEnabled);
				Assert.Equal("About (update available)", AutomationProperties.GetName(aboutItem));
				Assert.NotNull(button.Command);
				Assert.Same(viewModel.UpdateAndRestartCommand, button.Command);
				button.Command.Execute(null);
				Assert.Equal(1, restartRequests);

				AboutPage reopenedPage = new AboutPage(new SettingsContext(null, services));
				Assert.True(Assert.IsType<Button>(reopenedPage.FindControl<Button>("_updateAndRestartButton")).IsVisible);

				viewModel.IsUpdateAvailable = false;
				Assert.False(badge.IsVisible);
				Assert.False(button.IsVisible);
				Assert.False(button.IsEnabled);
				Assert.False(viewModel.UpdateAndRestartCommand.CanExecute(null));
				Assert.Equal("About", AutomationProperties.GetName(aboutItem));
			}
			finally
			{
				application.Styles.Remove(theme);
				window?.Close();
			}
		}

		[AvaloniaFact]
		public void DisabledSelfUpdateDoesNotOfferAnUpdateAction()
		{
			SettingsWindow window = new SettingsWindow();
			try
			{
				FANavigationViewItem aboutItem = Assert.IsType<FANavigationViewItem>(window.FindControl<FANavigationViewItem>("_aboutNavItem"));
				Assert.False(Assert.IsType<FAInfoBadge>(aboutItem.InfoBadge).IsVisible);
				AboutPage page = new AboutPage();
				Button button = Assert.IsType<Button>(page.FindControl<Button>("_updateAndRestartButton"));
				Assert.False(button.IsVisible);
				Assert.False(button.IsEnabled);
				Assert.Null(button.Command);
			}
			finally
			{
				window.Close();
			}
		}
	}
}
