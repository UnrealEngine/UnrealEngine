// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;
using Avalonia.Controls;

namespace UnrealToolbox
{
	partial class AboutPage : UserControl
	{
		public AboutPage()
			: this(SettingsContext.Default)
		{
		}

		public AboutPage(SettingsContext _)
		{
			InitializeComponent();

			string version = Program.Update?.CurrentVersionString ?? "No version information present.";
			_versionText.Text = version;

			string settingsDir = Program.DataDir.FullName;
			_settingsDirButton.Click += (sender, args) => OpenFolder(settingsDir);
			_settingsDirButton.Content = settingsDir;

			if (Program.LogFile != null)
			{
				string logFile = Program.LogFile.FullName;
				_logFileButton.Click += (sender, args) => OpenFile(logFile);
				_logFileButton.Content = logFile;
			}
		}

		private static void OpenFolder(string path)
		{
			if (OperatingSystem.IsWindows())
			{
				Process.Start("explorer.exe", path);
			}
			else if (OperatingSystem.IsLinux())
			{
				Process.Start("xdg-open", path);
			}
			else if (OperatingSystem.IsMacOS())
			{
				Process.Start("open", path);
			}
		}

		private static void OpenFile(string path)
		{
			if (OperatingSystem.IsWindows())
			{
				Process.Start(new ProcessStartInfo(path) { UseShellExecute = true });
			}
			else if (OperatingSystem.IsLinux())
			{
				Process.Start("xdg-open", path);
			}
			else if (OperatingSystem.IsMacOS())
			{
				Process.Start("open", path);
			}
		}
	}
}
