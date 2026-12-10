// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Security;
using System.Text;
using System.Xml;
using System.Xml.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	/// <summary>
	/// Starts Toolbox when the user logs in to macOS, the equivalent of the Run key the Windows installer adds and the autostart entry
	/// on Linux. A per-user LaunchAgent starts the bundle's executable with -quiet; macOS lists it under Login Items, Allow in the Background.
	/// </summary>
	static class MacLoginItem
	{
		internal const string Label = "com.epicgames.UnrealToolbox.LoginItem";

		internal const string PlistFileName = Label + ".plist";

		// Dot-prefixed and not ending in .plist, so Background Task Management does not see the file while it is written.
		internal const string TemporaryFileName = "." + PlistFileName + ".tmp";

		// Records that the login item was added, so an item the user deleted is not added back.
		internal const string AutostartMarkerFileName = "Autostart.added";

		internal const string BundleIdentifier = "com.epicgames.UnrealToolbox";

		internal sealed record SkipReason(string Message, LogLevel Level);

		public static bool Register(DirectoryReference dataDir, ILogger logger)
		{
			string? processPath = Environment.ProcessPath;
			bool isVersioned;
			try
			{
				isVersioned = IsVersioned(processPath);
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException)
			{
				logger.LogDebug(ex, "Unable to read the version of {ProcessPath}", processPath);
				isVersioned = false;
			}
			string? launchAgentsDir = GetLaunchAgentsDirectory(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData));
			return Register(processPath, launchAgentsDir, dataDir, Program.DataDirOverride != null, isVersioned, logger);
		}

		/// <summary>
		/// Adds or updates the login item for this executable. Returns whether the item in place starts it.
		/// </summary>
		internal static bool Register(string? processPath, string? launchAgentsDir, DirectoryReference dataDir, bool hasDataDirOverride, bool isVersioned, ILogger logger)
		{
			SkipReason? skipReason = GetSkipReason(processPath, hasDataDirOverride, isVersioned);
			if (skipReason != null)
			{
				logger.Log(skipReason.Level, "Not adding Unreal Toolbox to login items: {Reason}", skipReason.Message);
				return false;
			}
			if (launchAgentsDir == null)
			{
				logger.LogWarning("Not adding Unreal Toolbox to login items: the LaunchAgents folder could not be found");
				return false;
			}
			try
			{
				return Write(processPath!, dataDir, launchAgentsDir, logger);
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or XmlException or NotSupportedException)
			{
				logger.LogWarning(ex, "Unable to add Unreal Toolbox to login items");
				return false;
			}
		}

		/// <summary>
		/// Gets why this copy should not have a login item, or null if it should. A login item must start a stable, installed copy.
		/// </summary>
		internal static SkipReason? GetSkipReason(string? processPath, bool hasDataDirOverride, bool isVersioned)
		{
			if (hasDataDirOverride)
			{
				return new SkipReason("this is a side-by-side copy with its own data directory", LogLevel.Debug);
			}
			// An installed bundle without a version is a local build, or a package missing Version.json, which support needs to see.
			return GetLocationSkipReason(processPath) ?? (isVersioned ? null : new SkipReason("this build has no version (Contents/MacOS/Version.json), so it is treated as a development build", LogLevel.Information));
		}

		/// <summary>
		/// Gets why the executable's location cannot be started at login, or null for an app bundle outside a disk image and App Translocation.
		/// </summary>
		internal static SkipReason? GetLocationSkipReason(string? processPath)
		{
			if (!IsInAppBundle(processPath))
			{
				return new SkipReason("Toolbox is not running from an app bundle", LogLevel.Debug);
			}
			if (processPath!.StartsWith("/Volumes/", StringComparison.Ordinal))
			{
				// A disk image or an external drive, either of which may not be mounted at login.
				return new SkipReason("Toolbox is running from a mounted volume (a disk image or an external drive)", LogLevel.Information);
			}
			if (processPath.Contains("/AppTranslocation/", StringComparison.Ordinal))
			{
				return new SkipReason("macOS is running Toolbox from a temporary, read-only copy; move Unreal Toolbox to Applications with Finder", LogLevel.Warning);
			}
			return null;
		}

		static bool IsInAppBundle(string? processPath)
		{
			if (String.IsNullOrEmpty(processPath) || !Path.IsPathFullyQualified(processPath))
			{
				return false;
			}
			string? macOSDir = Path.GetDirectoryName(processPath);
			string? contentsDir = Path.GetDirectoryName(macOSDir);
			string? bundleDir = Path.GetDirectoryName(contentsDir);
			return Path.GetFileName(macOSDir) == "MacOS" && Path.GetFileName(contentsDir) == "Contents"
				&& bundleDir != null && bundleDir.EndsWith(".app", StringComparison.OrdinalIgnoreCase);
		}

		internal static bool IsVersioned(string? processPath)
		{
			string? appDir = processPath == null ? null : Path.GetDirectoryName(processPath);
			return appDir != null && SelfUpdateState.CanUpdate(new DirectoryReference(appDir));
		}

		/// <summary>
		/// Gets ~/Library/LaunchAgents from the parent of ~/Library/Application Support. .NET finds that folder without reading HOME,
		/// so the login item goes next to the data directory's base even when HOME is changed.
		/// </summary>
		internal static string? GetLaunchAgentsDirectory(string localApplicationData)
		{
			if (String.IsNullOrEmpty(localApplicationData) || !Path.IsPathFullyQualified(localApplicationData))
			{
				return null;
			}
			string? libraryDir = Path.GetDirectoryName(Path.TrimEndingDirectorySeparator(localApplicationData));
			return libraryDir == null ? null : Path.Combine(libraryDir, "LaunchAgents");
		}

		/// <summary>
		/// Writes the login item unless the user removed or disabled it or another installed copy owns it, then records that it was added.
		/// Returns whether the item in place starts this executable.
		/// </summary>
		internal static bool Write(string executable, DirectoryReference dataDir, string launchAgentsDir, ILogger logger)
		{
			string file = Path.Combine(launchAgentsDir, PlistFileName);
			FileReference marker = FileReference.Combine(dataDir, AutostartMarkerFileName);
			string? existing = File.Exists(file) ? File.ReadAllText(file) : null;
			string? entry = GetLaunchAgent(existing, FileReference.Exists(marker), executable, out bool unreadable);
			if (unreadable)
			{
				logger.LogWarning("Leaving {File} unchanged because it is not an XML property list", file);
				return false;
			}
			if (entry == null)
			{
				return false;
			}

			if (!String.Equals(existing, entry, StringComparison.Ordinal))
			{
				Directory.CreateDirectory(launchAgentsDir);
				string temporaryFile = Path.Combine(launchAgentsDir, TemporaryFileName);
				FileStreamOptions options = new FileStreamOptions { Mode = FileMode.Create, Access = FileAccess.Write };
				if (!OperatingSystem.IsWindows())
				{
					// launchd ignores a LaunchAgent that other users can write.
					options.UnixCreateMode = UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.GroupRead | UnixFileMode.OtherRead;
				}
				using (StreamWriter writer = new StreamWriter(temporaryFile, new UTF8Encoding(false), options))
				{
					writer.Write(entry);
				}
				if (!OperatingSystem.IsWindows())
				{
					// UnixCreateMode only applies to a new file, so set it again in case a temporary file was left behind.
					File.SetUnixFileMode(temporaryFile, options.UnixCreateMode!.Value);
				}
				File.Move(temporaryFile, file, overwrite: true);
				logger.LogInformation("Added Unreal Toolbox to login items: {File}", file);
			}
			// The login item is in place, so a failure to record it is not a failure to add it; the next launch writes the marker again.
			try
			{
				if (!FileReference.Exists(marker))
				{
					DirectoryReference.CreateDirectory(dataDir);
					FileReference.WriteAllText(marker, "");
				}
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				logger.LogWarning(ex, "Unable to record that Unreal Toolbox was added to login items in {Marker}", marker);
			}
			return true;
		}

		/// <summary>
		/// Gets the login item to write, or null to leave the file as it is. The first matching case wins: a removed item stays removed;
		/// a file that is not an XML property list, such as a binary one written by defaults, is left alone; so is one with Disabled set,
		/// or one whose program is another copy that still exists. Otherwise the item is written for this executable.
		/// </summary>
		internal static string? GetLaunchAgent(string? existing, bool addedBefore, string executable, out bool unreadable)
		{
			unreadable = false;
			// An empty file is not a property list launchd can load either, so it counts as missing rather than as a user's edit.
			if (String.IsNullOrWhiteSpace(existing))
			{
				return addedBefore && existing == null ? null : CreateLaunchAgent(executable);
			}

			XElement? dict = TryGetRootDictionary(existing);
			if (dict == null)
			{
				unreadable = true;
				return null;
			}
			if (GetValue(dict, "Disabled")?.Name.LocalName == "true")
			{
				return null;
			}
			string? program = GetProgram(dict);
			if (program != null && !String.Equals(program, executable, StringComparison.Ordinal) && File.Exists(program))
			{
				return null;
			}
			return CreateLaunchAgent(executable);
		}

		static XElement? TryGetRootDictionary(string text)
		{
			XmlReaderSettings settings = new XmlReaderSettings { DtdProcessing = DtdProcessing.Ignore, XmlResolver = null };
			try
			{
				using StringReader stringReader = new StringReader(text);
				using XmlReader reader = XmlReader.Create(stringReader, settings);
				XElement root = XDocument.Load(reader).Root!;
				return root.Name.LocalName == "plist" ? root.Element("dict") : null;
			}
			catch (XmlException)
			{
				return null;
			}
		}

		// A plist dictionary is a sequence of <key> elements, each followed by its value element.
		static XElement? GetValue(XElement dict, string key)
			=> dict.Elements("key").FirstOrDefault(x => x.Value == key)?.ElementsAfterSelf().FirstOrDefault();

		// launchd runs Program when it is present, and otherwise the first of ProgramArguments.
		static string? GetProgram(XElement dict)
		{
			XElement? program = GetValue(dict, "Program");
			if (program?.Name.LocalName == "string")
			{
				return program.Value;
			}
			XElement? first = GetValue(dict, "ProgramArguments")?.Elements().FirstOrDefault();
			return first?.Name.LocalName == "string" ? first.Value : null;
		}

		internal static string CreateLaunchAgent(string executable)
		{
			StringBuilder builder = new StringBuilder();
			builder.Append("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
			builder.Append("<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n");
			builder.Append("<plist version=\"1.0\">\n");
			builder.Append("<dict>\n");
			builder.Append($"\t<key>Label</key>\n\t<string>{Label}</string>\n");
			builder.Append($"\t<key>ProgramArguments</key>\n\t<array>\n\t\t<string>{EscapeString(executable)}</string>\n\t\t<string>-quiet</string>\n\t</array>\n");
			builder.Append("\t<key>RunAtLoad</key>\n\t<true/>\n");
			builder.Append("\t<key>LimitLoadToSessionType</key>\n\t<string>Aqua</string>\n");
			builder.Append("\t<key>ProcessType</key>\n\t<string>Interactive</string>\n");
			// Tools that Toolbox starts stay in its process group. Without this, launchd ends them when Toolbox exits.
			builder.Append("\t<key>AbandonProcessGroup</key>\n\t<true/>\n");
			// Shows the item as Unreal Toolbox in System Settings.
			builder.Append($"\t<key>AssociatedBundleIdentifiers</key>\n\t<array>\n\t\t<string>{BundleIdentifier}</string>\n\t</array>\n");
			builder.Append("</dict>\n");
			builder.Append("</plist>\n");
			return builder.ToString();
		}

		static string EscapeString(string value)
		{
			if (value.Any(Char.IsControl))
			{
				throw new ArgumentException("Property list values cannot contain control characters.", nameof(value));
			}
			return SecurityElement.Escape(value);
		}
	}
}
