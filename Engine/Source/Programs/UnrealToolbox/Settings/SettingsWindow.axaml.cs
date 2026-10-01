// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Controls;
using Avalonia.Interactivity;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.DependencyInjection;
using UnrealToolbox.Plugins.Tools;

namespace UnrealToolbox
{
	record class SettingsContext(Window? SettingsWindow, IServiceProvider ServiceProvider)
	{
		public static SettingsContext Default { get; } = new SettingsContext(null!, new ServiceCollection().BuildServiceProvider());
	}

	partial class SettingsWindow : Window
	{
		const string GeneralSettingsTag = "UnrealToolbox.GeneralSettings";
		const string AboutTag = "UnrealToolbox.About";

		readonly IServiceProvider? _serviceProvider;
		readonly Dictionary<string, IToolboxPlugin> _typeToPlugin = new Dictionary<string, IToolboxPlugin>();
		readonly Dictionary<IToolboxPlugin, Control> _pluginPages = new Dictionary<IToolboxPlugin, Control>();

		AboutPage? _aboutPage;
		GeneralSettingsPage? _generalSettingsPage;

		public SettingsWindow()
			: this(null!)
		{ }

		public SettingsWindow(IServiceProvider serviceProvider)
		{
			InitializeComponent();
			ConfigureRestrictedIcons();

			_serviceProvider = serviceProvider;
			_aboutNavItem.DataContext = _serviceProvider?.GetService<SelfUpdateViewModel>();
			_aboutNavItem.Tag = AboutTag;
			_navView.SelectionChanged += NavView_SelectionChanged;

			Activated += OnActivated;

			Refresh();
		}

		partial void ConfigureRestrictedIcons();
		partial void ConfigureSettingsIcon(ref FAIconSource icon);

		public void Refresh()
		{
			if (_serviceProvider != null)
			{
				object? selectedItemTag = (_navView.SelectedItem as FANavigationViewItem)?.Tag;

				_typeToPlugin.Clear();

				_navView.MenuItems.Clear();

				// Tools is pinned above Settings; other plugin entries follow.
				FANavigationViewItem? toolsItem = null;
				List<FANavigationViewItem> otherPluginItems = new List<FANavigationViewItem>();

				foreach (IToolboxPlugin plugin in _serviceProvider.GetServices<IToolboxPlugin>())
				{
					if (plugin.HasSettingsPage())
					{
						string typeName = plugin.GetType().FullName!;
						FANavigationViewItem item = new FANavigationViewItem() { Content = plugin.Name, IconSource = plugin.Icon, Tag = typeName };
						_typeToPlugin.Add(typeName, plugin);

						// We may want to introduce a priority for IToolboxPlugin that affects
						// the ordering, but for now we explicitly force Tools to the top
						if (plugin is ToolsPlugin)
						{
							toolsItem = item;
						}
						else
						{
							otherPluginItems.Add(item);
						}
					}
				}

				if (toolsItem != null)
				{
					_navView.MenuItems.Add(toolsItem);
				}

				FAIconSource settingsIcon = new FASymbolIconSource() { Symbol = FASymbol.Settings };
				ConfigureSettingsIcon(ref settingsIcon);
				_navView.MenuItems.Add(new FANavigationViewItem() { Content = "Settings", IconSource = settingsIcon, Tag = GeneralSettingsTag });

				foreach (FANavigationViewItem item in otherPluginItems)
				{
					_navView.MenuItems.Add(item);
				}

				_navView.SelectedItem =
					FindNavigationItemByTag(selectedItemTag)
					?? FindNavigationItemByTag(typeof(ToolsPlugin).FullName!)
					?? _navView.MenuItems[0];

				NavView_UpdateContent();
			}
		}

		void OnActivated(object? sender, EventArgs e)
		{
			if (_serviceProvider != null)
			{
				bool updated = false;
				foreach (IToolboxPlugin plugin in _serviceProvider.GetServices<IToolboxPlugin>())
				{
					updated |= plugin.Refresh();
				}
				if (updated)
				{
					Refresh();
				}
			}
		}

		public void ShowPage(ToolboxPage page)
		{
			if (_serviceProvider == null)
			{
				return;
			}

			FANavigationViewItem? item = FindNavigationItemByTag(GetTagForPage(page));
			if (item == null)
			{
				Refresh();
				item = FindNavigationItemByTag(GetTagForPage(page));
			}

			if (item != null)
			{
				_navView.SelectedItem = item;
				NavView_UpdateContent();
			}
		}

		public void ShowToolsForUgs()
		{
			ShowPage(ToolboxPage.Tools);
			GetRealizedToolsSettingsPage()?.SelectSourceFilter(ToolSourceKind.UnrealGameSync);
		}

		public void ShowTool(IToolCatalogItem item)
		{
			ShowPage(ToolboxPage.Tools);
			GetRealizedToolsSettingsPage()?.ShowTool(item);
		}

		// Navigate to a plugin's settings page by its type (nav items are tagged with the plugin type's FullName).
		// Mirrors ShowPage, but keyed on the plugin type rather than a built-in ToolboxPage.
		public void ShowPluginPage(Type pluginType)
		{
			if (_serviceProvider == null)
			{
				return;
			}

			FANavigationViewItem? item = FindNavigationItemByTag(pluginType.FullName);
			if (item == null)
			{
				Refresh();
				item = FindNavigationItemByTag(pluginType.FullName);
			}

			if (item != null)
			{
				_navView.SelectedItem = item;
				NavView_UpdateContent();
			}
		}

		public void FocusToolsSearch()
		{
			GetRealizedToolsSettingsPage()?.FocusSearch();
		}

		static string GetTagForPage(ToolboxPage page)
			=> page switch
			{
				ToolboxPage.Tools => typeof(ToolsPlugin).FullName!,
				ToolboxPage.GeneralSettings => GeneralSettingsTag,
				ToolboxPage.About => AboutTag,
				_ => GeneralSettingsTag
			};

		FANavigationViewItem? FindNavigationItemByTag(object? tag)
		{
			if (tag == null)
			{
				return null;
			}

			return _navView.MenuItems.OfType<FANavigationViewItem>().FirstOrDefault(x => Object.Equals(x.Tag, tag))
				?? _navView.FooterMenuItems.OfType<FANavigationViewItem>().FirstOrDefault(x => Object.Equals(x.Tag, tag));
		}

		ToolsSettingsPage? GetRealizedToolsSettingsPage()
		{
			if (_typeToPlugin.TryGetValue(typeof(ToolsPlugin).FullName!, out IToolboxPlugin? plugin)
				&& _pluginPages.TryGetValue(plugin, out Control? page))
			{
				return page as ToolsSettingsPage;
			}

			return null;
		}

		private void NavView_SelectionChanged(object? sender, FANavigationViewSelectionChangedEventArgs e)
		{
			if (sender == _navView)
			{
				NavView_UpdateContent();
			}
		}

		private void NavView_UpdateContent()
		{
			if (_serviceProvider != null && _navView.SelectedItem is FANavigationViewItem nvi)
			{
				SettingsContext context = new SettingsContext(this, _serviceProvider);

				string? typeName = (string?)nvi.Tag;
				if (typeName != null && _typeToPlugin.TryGetValue(typeName, out IToolboxPlugin? plugin))
				{
					Control pluginPage = CreatePluginPage(plugin, context);
					_contentHost.Content = pluginPage;
				}
				else if (Object.Equals(nvi.Tag, AboutTag))
				{
					_aboutPage ??= new AboutPage(context);
					_contentHost.Content = _aboutPage;
				}
				else
				{
					_generalSettingsPage ??= new GeneralSettingsPage(context);
					_contentHost.Content = _generalSettingsPage;
				}
			}
		}

		private Control CreatePluginPage(IToolboxPlugin plugin, SettingsContext context)
		{
			Control? pluginPage;
			if (!_pluginPages.TryGetValue(plugin, out pluginPage))
			{
				pluginPage = plugin.CreateSettingsPage(context);
				_pluginPages.Add(plugin, pluginPage);
			}
			return pluginPage;
		}

		void AppMenu_Tools(object? sender, RoutedEventArgs e)
		{
			ShowPage(ToolboxPage.Tools);
			FocusToolsSearch();
		}

		void AppMenu_Settings(object? sender, RoutedEventArgs e)
		{
			ShowPage(ToolboxPage.GeneralSettings);
		}

		void AppMenu_About(object? sender, RoutedEventArgs e)
		{
			ShowPage(ToolboxPage.About);
		}

		void AppMenu_Exit(object? sender, RoutedEventArgs e)
		{
			_serviceProvider?.GetService<IToolboxPluginHost>()?.ExitApplication();
		}

		protected override void OnClosed(EventArgs e)
		{
			// Avalonia doesn't dispose UserControls; without this, pages that subscribe to
			// long-lived services (e.g. ToolsSettingsPage → ToolsWindowViewModel → IToolCatalog,
			// or GeneralSettingsPage → IHordeClientProvider) would be kept alive by those
			// subscriptions every time the window is reopened.
			foreach (Control page in _pluginPages.Values)
			{
				(page as IDisposable)?.Dispose();
			}
			_pluginPages.Clear();

			(_generalSettingsPage as IDisposable)?.Dispose();
			_generalSettingsPage = null;

			(_aboutPage as IDisposable)?.Dispose();
			_aboutPage = null;

			base.OnClosed(e);
		}
	}
}
