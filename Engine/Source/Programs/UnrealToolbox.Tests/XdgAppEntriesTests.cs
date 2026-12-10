// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using EpicGames.Core;
using Xunit;

namespace UnrealToolbox.Tests
{
	public sealed class XdgAppEntriesTests : IDisposable
	{
		static readonly string[] s_launchCommand = { "/opt/Unreal Toolbox/UnrealToolbox" };
		static readonly byte[] s_icon = { 0x89, 0x50, 0x4E, 0x47 };

		readonly DirectoryInfo _directory = Directory.CreateTempSubdirectory("UnrealToolbox-XdgEntries-");

		DirectoryReference DataDir => new DirectoryReference(Path.Combine(_directory.FullName, "Data"));
		string ApplicationsDir => Path.Combine(_directory.FullName, "applications");
		string AutostartDir => Path.Combine(_directory.FullName, "autostart");
		string MenuFile => Path.Combine(ApplicationsDir, XdgAppEntries.DesktopFileName);
		string AutostartFile => Path.Combine(AutostartDir, XdgAppEntries.DesktopFileName);

		public void Dispose()
		{
			try
			{
				_directory.Delete(recursive: true);
			}
			catch (IOException)
			{
			}
		}

		void Register(string[]? launchCommand = null)
			=> XdgAppEntries.Register(launchCommand ?? s_launchCommand, DataDir, ApplicationsDir, AutostartDir, () => new MemoryStream(s_icon));

		[Fact]
		public void MenuEntryOpensToolsAndIsListed()
		{
			string[] lines = XdgAppEntries.CreateMenuEntry(s_launchCommand, "/home/user/Epic Games/Toolbox.png").Split('\n');

			Assert.Equal("[Desktop Entry]", lines[0]);
			Assert.Contains("Name=Unreal Toolbox", lines);
			Assert.Contains("Exec=\"/opt/Unreal Toolbox/UnrealToolbox\"", lines);
			Assert.Contains("Icon=/home/user/Epic Games/Toolbox.png", lines);
			Assert.Contains("StartupNotify=false", lines);
			Assert.DoesNotContain(lines, line => line.StartsWith("NoDisplay=", StringComparison.Ordinal));
		}

		[Fact]
		public void LoginEntryStartsQuietlyAndStaysVisibleInStartupSettings()
		{
			string[] lines = XdgAppEntries.CreateAutostartEntry(s_launchCommand, "/tmp/Toolbox.png").Split('\n');

			Assert.Contains("Exec=\"/opt/Unreal Toolbox/UnrealToolbox\" -quiet", lines);
			// Desktop startup settings do not list entries with NoDisplay, so the user could not turn it off there.
			Assert.DoesNotContain(lines, line => line.StartsWith("NoDisplay=", StringComparison.Ordinal));
		}

		[Theory]
		[InlineData(null, false, true)]
		[InlineData(null, true, false)]
		[InlineData("[Desktop Entry]\nExec=/old/UnrealToolbox -quiet\n", true, true)]
		[InlineData("[Desktop Entry]\nExec=/old/UnrealToolbox -quiet\nHidden=true\n", true, false)]
		[InlineData("[Desktop Entry]\nExec=/old/UnrealToolbox -quiet\nX-GNOME-Autostart-enabled=false\n", true, false)]
		public void LoginEntryKeepsTheUsersChoice(string? existingEntry, bool addedBefore, bool expectWrite)
		{
			string? entry = XdgAppEntries.GetAutostartEntry(existingEntry, addedBefore, "new entry");

			Assert.Equal(expectWrite ? "new entry" : null, entry);
		}

		[Fact]
		public void FirstStartAddsTheIconMenuAndLoginEntries()
		{
			Register();

			FileReference icon = FileReference.Combine(DataDir, XdgAppEntries.IconFileName);
			Assert.Equal(s_icon, File.ReadAllBytes(icon.FullName));
			// The temporary path has backslashes on Windows, which the desktop entry escapes.
			Assert.Contains($"Icon={XdgAppEntries.EscapeString(icon.FullName)}", File.ReadAllLines(MenuFile));
			Assert.Contains("-quiet", File.ReadAllText(AutostartFile), StringComparison.Ordinal);
			Assert.True(FileReference.Exists(FileReference.Combine(DataDir, XdgAppEntries.AutostartMarkerFileName)));
		}

		[Fact]
		public void EntriesFollowAMovedBuild()
		{
			Register();
			Register(new[] { "/home/user/UnrealToolbox/UnrealToolbox" });

			Assert.Contains("Exec=/home/user/UnrealToolbox/UnrealToolbox", File.ReadAllLines(MenuFile));
			Assert.Contains("Exec=/home/user/UnrealToolbox/UnrealToolbox -quiet", File.ReadAllLines(AutostartFile));
		}

		[Fact]
		public void DeletedLoginEntryIsNotAddedBack()
		{
			Register();
			File.Delete(AutostartFile);

			Register();

			Assert.False(File.Exists(AutostartFile));
			Assert.True(File.Exists(MenuFile));
		}

		[Fact]
		public void DisabledLoginEntryIsLeftAlone()
		{
			Register();
			string disabled = File.ReadAllText(AutostartFile) + "X-GNOME-Autostart-enabled=false\n";
			File.WriteAllText(AutostartFile, disabled);

			Register(new[] { "/home/user/UnrealToolbox/UnrealToolbox" });

			Assert.Equal(disabled, File.ReadAllText(AutostartFile));
		}
	}
}
