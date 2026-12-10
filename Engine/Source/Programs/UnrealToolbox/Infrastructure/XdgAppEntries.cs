// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	/// <summary>
	/// Adds Toolbox to the Linux application menu and starts it when the user logs in, the equivalent of the Start menu shortcut
	/// and Run key that the Windows installer adds. The entries point at this build, so they are rewritten at each startup.
	/// </summary>
	static class XdgAppEntries
	{
		internal const string DesktopFileName = "com.epicgames.UnrealToolbox.desktop";

		// Records that the login entry was added, so an entry the user deleted is not added back.
		internal const string AutostartMarkerFileName = "Autostart.added";

		internal const string IconFileName = "Toolbox.png";

		public static void Register(IReadOnlyList<string> launchCommand, DirectoryReference dataDir, Func<Stream> openIcon, ILogger logger)
		{
			string applicationsDir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "applications");
			string autostartDir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "autostart");
			try
			{
				Register(launchCommand, dataDir, applicationsDir, autostartDir, openIcon);
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException)
			{
				logger.LogWarning(ex, "Unable to add Unreal Toolbox to the application menu and login items");
			}
		}

		internal static void Register(IReadOnlyList<string> launchCommand, DirectoryReference dataDir, string applicationsDir, string autostartDir, Func<Stream> openIcon)
		{
			FileReference iconFile = FileReference.Combine(dataDir, IconFileName);
			DirectoryReference.CreateDirectory(dataDir);
			using (Stream icon = openIcon())
			{
				using MemoryStream iconData = new MemoryStream();
				icon.CopyTo(iconData);
				WriteIfChanged(iconFile.FullName, iconData.ToArray());
			}

			WriteIfChanged(Path.Combine(applicationsDir, DesktopFileName), Encoding.UTF8.GetBytes(CreateMenuEntry(launchCommand, iconFile.FullName)));

			string autostartFile = Path.Combine(autostartDir, DesktopFileName);
			FileReference marker = FileReference.Combine(dataDir, AutostartMarkerFileName);
			string? existingEntry = File.Exists(autostartFile) ? File.ReadAllText(autostartFile) : null;
			string? autostartEntry = GetAutostartEntry(existingEntry, FileReference.Exists(marker), CreateAutostartEntry(launchCommand, iconFile.FullName));
			if (autostartEntry != null)
			{
				WriteIfChanged(autostartFile, Encoding.UTF8.GetBytes(autostartEntry));
				if (!FileReference.Exists(marker))
				{
					FileReference.WriteAllText(marker, "");
				}
			}
		}

		internal static string CreateMenuEntry(IReadOnlyList<string> launchCommand, string iconFile)
		{
			StringBuilder builder = new StringBuilder();
			builder.Append("[Desktop Entry]\n");
			builder.Append("Type=Application\n");
			builder.Append("Name=Unreal Toolbox\n");
			builder.Append("Comment=Find, install and run Unreal tools\n");
			// Without -quiet, Toolbox opens Tools, whether it starts now or is already running.
			builder.Append($"Exec={GetExec(launchCommand)}\n");
			builder.Append($"Icon={EscapeString(iconFile)}\n");
			builder.Append("Categories=Development;\n");
			// A Toolbox that is already running only shows its window, so a startup notification would wait for a window that never maps.
			builder.Append("StartupNotify=false\n");
			builder.Append("Terminal=false\n");
			return builder.ToString();
		}

		internal static string CreateAutostartEntry(IReadOnlyList<string> launchCommand, string iconFile)
		{
			StringBuilder builder = new StringBuilder();
			builder.Append("[Desktop Entry]\n");
			builder.Append("Type=Application\n");
			builder.Append("Name=Unreal Toolbox\n");
			builder.Append("Comment=Starts Unreal Toolbox in the tray when you log in\n");
			builder.Append($"Exec={GetExec(launchCommand)} -quiet\n");
			builder.Append($"Icon={EscapeString(iconFile)}\n");
			builder.Append("Terminal=false\n");
			return builder.ToString();
		}

		/// <summary>
		/// Gets the login entry to write, or null to leave it as it is. Desktop startup settings turn a login item off by deleting it or
		/// by adding Hidden=true or X-GNOME-Autostart-enabled=false, and Toolbox keeps that choice.
		/// </summary>
		internal static string? GetAutostartEntry(string? existingEntry, bool addedBefore, string entry)
		{
			if (existingEntry == null)
			{
				return addedBefore ? null : entry;
			}
			if (existingEntry.Split('\n').Select(line => line.Trim()).Any(line => line.Equals("Hidden=true", StringComparison.OrdinalIgnoreCase) || line.Equals("X-GNOME-Autostart-enabled=false", StringComparison.OrdinalIgnoreCase)))
			{
				return null;
			}
			return entry;
		}

		static string GetExec(IReadOnlyList<string> launchCommand)
			=> String.Join(' ', launchCommand.Select(XdgUrlSchemes.QuoteExecArgument));

		// Desktop entry string values escape a backslash as \\.
		internal static string EscapeString(string value)
		{
			if (value.Any(Char.IsControl))
			{
				throw new ArgumentException("Desktop entry values cannot contain control characters.", nameof(value));
			}
			return value.Replace("\\", "\\\\", StringComparison.Ordinal);
		}

		static void WriteIfChanged(string file, byte[] data)
		{
			if (!File.Exists(file) || !File.ReadAllBytes(file).AsSpan().SequenceEqual(data))
			{
				Directory.CreateDirectory(Path.GetDirectoryName(file)!);
				File.WriteAllBytes(file, data);
			}
		}
	}
}
