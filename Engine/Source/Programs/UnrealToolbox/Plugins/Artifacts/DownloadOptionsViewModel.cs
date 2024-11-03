// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;
using Avalonia.Controls;
using Avalonia.Platform.Storage;
using CommunityToolkit.Mvvm.ComponentModel;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Artifacts;
using EpicGames.Horde.Storage;
using FluentAvalonia.UI.Controls;

namespace UnrealToolbox.Plugins.Artifacts
{
	partial class DownloadOptionsViewModel : ObservableObject
	{
		readonly Window _window;

		public ArtifactDescriptor? Descriptor { get; private set; }

		public bool ShowInputFile => !String.IsNullOrEmpty(InputFile);

		[ObservableProperty]
		[NotifyPropertyChangedFor(nameof(AllowStart))]
		[NotifyPropertyChangedFor(nameof(ShowInputFile))]
		string? _inputFile;

		[ObservableProperty]
		string _outputDir = Directory.GetCurrentDirectory();

		[ObservableProperty]
		[NotifyPropertyChangedFor(nameof(ShowErrorMessage))]
		string _errorMessage = String.Empty;

		[ObservableProperty]
		bool _showArtifactInfo = false;

		public bool HasArtifactName => !String.IsNullOrEmpty(ArtifactName);

		[ObservableProperty]
		[NotifyPropertyChangedFor(nameof(HasArtifactName))]
		string _artifactName = String.Empty;

		public bool HasArtifactType => !String.IsNullOrEmpty(ArtifactType);

		[ObservableProperty]
		[NotifyPropertyChangedFor(nameof(HasArtifactType))]
		string _artifactType = String.Empty;

		public bool HasArtifactDescription => !String.IsNullOrEmpty(ArtifactDescription);

		[ObservableProperty]
		[NotifyPropertyChangedFor(nameof(HasArtifactDescription))]
		string _artifactDescription = String.Empty;

		public bool HasArtifactJobUrl => !String.IsNullOrEmpty(ArtifactJobUrl);

		[ObservableProperty]
		[NotifyPropertyChangedFor(nameof(HasArtifactJobUrl))]
		string _artifactJobUrl = String.Empty;

		[ObservableProperty]
		string _artifactKeys = String.Empty;

		[ObservableProperty]
		string _artifactMetadata = String.Empty;

		public bool ShowErrorMessage
			=> ErrorMessage.Length > 0;

		public bool AllowStart
			=> !String.IsNullOrEmpty(InputFile);

		readonly IHordeClientProvider? _hordeClientProvider;

		public DownloadOptionsViewModel(Window window, IHordeClientProvider? hordeClientProvider)
		{
			_window = window;
			_hordeClientProvider = hordeClientProvider;
		}

		public DownloadOptions? GetDownloadOptions()
		{
			if (Descriptor == null)
			{
				return null;
			}
			if (String.IsNullOrEmpty(OutputDir))
			{
				return null;
			}

			return new DownloadOptions(Descriptor.BaseUrl, Descriptor.RefName, new DirectoryReference(OutputDir));
		}

		public async Task<bool> SelectUrlAsync()
		{
			TextBox urlTextBox = new TextBox();
			urlTextBox.Text = InputFile;
			urlTextBox.SelectionStart = InputFile?.Length ?? 0;
			urlTextBox.SelectionEnd = InputFile?.Length ?? 0;

			ContentDialog dialog = new ContentDialog()
			{
				Title = "Open URL",
				Content = urlTextBox,
				PrimaryButtonText = "Connect",
				CloseButtonText = "Cancel"
			};

			ContentDialogResult result = await dialog.ShowAsync(_window);
			if (result == ContentDialogResult.None || urlTextBox.Text == null)
			{
				return false;
			}

			try
			{
				Uri url = new Uri(urlTextBox.Text);
				using IHordeClientRef clientRef = _hordeClientProvider!.GetClientRef();
				using HordeHttpClient httpClient = clientRef.Client.CreateHttpClient();

				string path = url.ToString();
				if (url.GetLeftPart(UriPartial.Authority) == httpClient.BaseUrl.GetLeftPart(UriPartial.Authority))
				{
					path = url.PathAndQuery;
				}

				GetArtifactResponse response = await HordeHttpRequest.GetAsync<GetArtifactResponse>(httpClient.HttpClient, path, CancellationToken.None);

				ArtifactName = response.Name.ToString();
				ArtifactType = response.Type.ToString();
				ArtifactDescription = response.Description ?? String.Empty;
				ArtifactJobUrl = String.Empty;

				List<string> keys = (response.Keys ?? new List<string>()).Where(x => !x.StartsWith("job:", StringComparison.OrdinalIgnoreCase)).ToList();
				ArtifactKeys = (keys.Count == 0) ? "(None)" : String.Join(", ", keys);
				ArtifactMetadata = (response.Metadata == null) ? "(None)" : String.Join(", ", response.Metadata);

				InputFile = url.ToString();
				ShowArtifactInfo = true;
				ErrorMessage = String.Empty;

				return true;
			}
			catch (Exception ex)
			{
				ErrorMessage = ex.Message;
				return false;
			}
		}

		public async Task<bool> SelectInputFileAsync()
		{
			FilePickerOpenOptions options = new FilePickerOpenOptions();
			options.AllowMultiple = false;
			options.FileTypeFilter = [new FilePickerFileType("Artifacts") { Patterns = ["*.uartifact"] }];

			IReadOnlyList<IStorageFile> files = await _window.StorageProvider.OpenFilePickerAsync(options);
			if (files.Count == 0)
			{
				return false;
			}

			string? localPath = files[0].TryGetLocalPath();
			if (localPath == null)
			{
				return false;
			}

			InputFile = localPath;

			FileReference file = new FileReference(InputFile);
			if (!FileReference.Exists(file))
			{
				ErrorMessage = "Artifact descriptor not found.";
				return false;
			}

			try
			{
				Descriptor = await ArtifactDescriptor.ReadAsync(file, CancellationToken.None);

				ArtifactName = Descriptor.Name ?? String.Empty;
				ArtifactType = Descriptor.Type ?? String.Empty;
				ArtifactDescription = Descriptor.Description ?? String.Empty;
				ArtifactJobUrl = Descriptor.JobUrl?.ToString() ?? String.Empty;

				List<string> keys = (Descriptor.Keys ?? new List<string>()).Where(x => !x.StartsWith("job:", StringComparison.OrdinalIgnoreCase)).ToList();
				ArtifactKeys = (keys.Count == 0) ? "(None)" : String.Join(", ", keys);
				ArtifactMetadata = (Descriptor.Metadata == null) ? "(None)" : String.Join(", ", Descriptor.Metadata);

				ShowArtifactInfo = true;
				ErrorMessage = String.Empty;
				return true;
			}
			catch (Exception ex)
			{
				ErrorMessage = ex.ToString();
				return false;
			}
		}

		public void OpenJobUrl()
		{
			if (!String.IsNullOrEmpty(ArtifactJobUrl))
			{
				string url = ArtifactJobUrl;
				if (OperatingSystem.IsWindows())
				{
					Process.Start(new ProcessStartInfo(url) { UseShellExecute = true })?.Dispose();
				}
				else if (OperatingSystem.IsLinux())
				{
					Process.Start("xdg-open", url)?.Dispose();
				}
				else if (OperatingSystem.IsMacOS())
				{
					Process.Start("open", url)?.Dispose();
				}
				else
				{
					throw new NotImplementedException();
				}
			}
		}

		public void OpenOutputDir()
		{
			try
			{
				Process.Start(new ProcessStartInfo { FileName = OutputDir, UseShellExecute = true });
			}
			catch (Exception ex)
			{
				ErrorMessage = ex.Message;
			}
		}

		public async Task<bool> SelectOutputDirAsync()
		{
			FolderPickerOpenOptions options = new FolderPickerOpenOptions();
			options.AllowMultiple = false;
			options.SuggestedStartLocation = await _window.StorageProvider.TryGetFolderFromPathAsync(OutputDir);

			IReadOnlyList<IStorageFolder> folders = await _window.StorageProvider.OpenFolderPickerAsync(options);
			if (folders.Count == 0)
			{
				return false;
			}

			string? localPath = folders[0].TryGetLocalPath();
			if (localPath == null)
			{
				return false;
			}

			OutputDir = localPath;
			return true;
		}
	}
}
