// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.ObjectModel;
using Avalonia.Controls;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using FluentAvalonia.UI.Controls;

namespace UnrealToolbox.Plugins.GitHubMarketplace
{
	partial class GitHubMarketplaceSettingsViewModel : ObservableObject
	{
		readonly SettingsContext _context;
		readonly GitHubMarketplacePlugin? _plugin;

		public ObservableCollection<GitHubMarketplaceEntryViewModel> Marketplaces { get; } = new ObservableCollection<GitHubMarketplaceEntryViewModel>();

		[ObservableProperty]
		bool _hasNoMarketplaces = true;

		[ObservableProperty]
		bool _isGhCliMissing;

		public GitHubMarketplaceSettingsViewModel(SettingsContext context, GitHubMarketplacePlugin? plugin)
		{
			_context = context;
			_plugin = plugin;

			_isGhCliMissing = !GitHubToolMarketplace.IsGhCliAvailable();

			if (_plugin != null)
			{
				foreach (GitHubMarketplaceEntry entry in _plugin.Marketplace.Settings.Marketplaces)
				{
					GitHubMarketplaceEntryViewModel entryVm = new GitHubMarketplaceEntryViewModel(this, entry);
					Marketplaces.Add(entryVm);
					_ = entryVm.CheckAccessAsync();
				}
			}

			UpdateHasNoMarketplaces();
		}

		void UpdateHasNoMarketplaces()
		{
			HasNoMarketplaces = Marketplaces.Count == 0;
		}

		[RelayCommand]
		async Task AddMarketplaceAsync()
		{
			TextBox nameTextBox = new TextBox();
			nameTextBox.Watermark = "e.g. Internal Tools";

			TextBox serverUrlTextBox = new TextBox();
			serverUrlTextBox.Watermark = "Leave empty for github.com";

			TextBox indexRepoTextBox = new TextBox();
			indexRepoTextBox.Watermark = "e.g. myorg/tool-index";

			StackPanel panel = new StackPanel();
			panel.Spacing = 10;
			panel.Children.Add(new TextBlock() { Text = "Name" });
			panel.Children.Add(nameTextBox);
			panel.Children.Add(new TextBlock() { Text = "Server URL (for GitHub Enterprise)" });
			panel.Children.Add(serverUrlTextBox);
			panel.Children.Add(new TextBlock() { Text = "Index Repository (owner/repo)" });
			panel.Children.Add(indexRepoTextBox);

			ContentDialog dialog = new ContentDialog()
			{
				Title = "Add GitHub Marketplace",
				Content = panel,
				PrimaryButtonText = "Add",
				CloseButtonText = "Cancel"
			};

			ContentDialogResult result = await dialog.ShowAsync(_context.SettingsWindow);
			if (result == ContentDialogResult.None)
			{
				return;
			}

			string? serverUrl = serverUrlTextBox.Text?.Trim();
			string? indexRepo = indexRepoTextBox.Text?.Trim();

			if (String.IsNullOrEmpty(indexRepo))
			{
				return;
			}

			// Check access before adding
			string? accessError = await GitHubToolMarketplace.CheckAccessAsync(serverUrl, indexRepo);
			if (accessError != null)
			{
				ContentDialog errorDialog = new ContentDialog()
				{
					Title = "Access Check Failed",
					Content = accessError,
					PrimaryButtonText = "Add Anyway",
					CloseButtonText = "Cancel"
				};

				ContentDialogResult errorResult = await errorDialog.ShowAsync(_context.SettingsWindow);
				if (errorResult == ContentDialogResult.None)
				{
					return;
				}
			}

			GitHubMarketplaceEntry entry = new GitHubMarketplaceEntry();
			entry.Name = nameTextBox.Text?.Trim();
			entry.ServerUrl = serverUrl;
			entry.IndexRepo = indexRepo;

			GitHubMarketplaceEntryViewModel entryVm = new GitHubMarketplaceEntryViewModel(this, entry);
			Marketplaces.Add(entryVm);
			UpdateHasNoMarketplaces();
			SaveSettings();

			_ = entryVm.CheckAccessAsync();
		}

		public async Task EditEntryAsync(GitHubMarketplaceEntryViewModel entryVm)
		{
			TextBox nameTextBox = new TextBox();
			nameTextBox.Text = entryVm.Name;

			TextBox serverUrlTextBox = new TextBox();
			serverUrlTextBox.Text = entryVm.ServerUrl;
			serverUrlTextBox.Watermark = "Leave empty for github.com";

			TextBox indexRepoTextBox = new TextBox();
			indexRepoTextBox.Text = entryVm.IndexRepo;

			StackPanel panel = new StackPanel();
			panel.Spacing = 10;
			panel.Children.Add(new TextBlock() { Text = "Name" });
			panel.Children.Add(nameTextBox);
			panel.Children.Add(new TextBlock() { Text = "Server URL (for GitHub Enterprise)" });
			panel.Children.Add(serverUrlTextBox);
			panel.Children.Add(new TextBlock() { Text = "Index Repository (owner/repo)" });
			panel.Children.Add(indexRepoTextBox);

			ContentDialog dialog = new ContentDialog()
			{
				Title = "Edit GitHub Marketplace",
				Content = panel,
				PrimaryButtonText = "Save",
				CloseButtonText = "Cancel"
			};

			ContentDialogResult result = await dialog.ShowAsync(_context.SettingsWindow);
			if (result == ContentDialogResult.None)
			{
				return;
			}

			GitHubMarketplaceEntry updatedEntry = new GitHubMarketplaceEntry();
			updatedEntry.Name = nameTextBox.Text?.Trim();
			updatedEntry.ServerUrl = serverUrlTextBox.Text?.Trim();
			updatedEntry.IndexRepo = indexRepoTextBox.Text?.Trim();

			entryVm.UpdateFrom(updatedEntry);
			SaveSettings();

			_ = entryVm.CheckAccessAsync();
		}

		public void DeleteEntry(GitHubMarketplaceEntryViewModel entryVm)
		{
			Marketplaces.Remove(entryVm);
			UpdateHasNoMarketplaces();
			SaveSettings();
		}

		void SaveSettings()
		{
			if (_plugin == null)
			{
				return;
			}

			GitHubMarketplaceSettings settings = new GitHubMarketplaceSettings();
			foreach (GitHubMarketplaceEntryViewModel entryVm in Marketplaces)
			{
				GitHubMarketplaceEntry entry = new GitHubMarketplaceEntry();
				entry.Name = entryVm.Name;
				entry.ServerUrl = entryVm.ServerUrl;
				entry.IndexRepo = entryVm.IndexRepo;
				settings.Marketplaces.Add(entry);
			}

			_plugin.Marketplace.UpdateSettings(settings);
		}
	}

	partial class GitHubMarketplaceEntryViewModel : ObservableObject
	{
		readonly GitHubMarketplaceSettingsViewModel _parent;

		[ObservableProperty]
		string _name = String.Empty;

		[ObservableProperty]
		string _indexRepo = String.Empty;

		[ObservableProperty]
		string _accessStatus = "Checking...";

		[ObservableProperty]
		bool _accessOk;

		public string ServerUrl { get; set; } = String.Empty;

		public GitHubMarketplaceEntryViewModel(GitHubMarketplaceSettingsViewModel parent, GitHubMarketplaceEntry entry)
		{
			_parent = parent;
			_name = entry.Name ?? String.Empty;
			_indexRepo = entry.IndexRepo ?? String.Empty;
			ServerUrl = entry.ServerUrl ?? String.Empty;
		}

		public void UpdateFrom(GitHubMarketplaceEntry entry)
		{
			Name = entry.Name ?? String.Empty;
			IndexRepo = entry.IndexRepo ?? String.Empty;
			ServerUrl = entry.ServerUrl ?? String.Empty;
			AccessStatus = "Checking...";
			AccessOk = false;
		}

		public async Task CheckAccessAsync()
		{
			AccessStatus = "Checking...";
			AccessOk = false;

			string? serverUrl = String.IsNullOrEmpty(ServerUrl) ? null : ServerUrl;
			string? error = await GitHubToolMarketplace.CheckAccessAsync(serverUrl, IndexRepo);

			if (error == null)
			{
				AccessStatus = "Connected";
				AccessOk = true;
			}
			else
			{
				AccessStatus = error;
				AccessOk = false;
			}
		}

		[RelayCommand]
		async Task EditAsync()
		{
			await _parent.EditEntryAsync(this);
		}

		[RelayCommand]
		void Delete()
		{
			_parent.DeleteEntry(this);
		}
	}
}
