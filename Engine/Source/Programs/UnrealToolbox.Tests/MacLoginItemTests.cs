// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Xml.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public sealed class MacLoginItemTests : IDisposable
	{
		const string Executable = "/Applications/Unreal Toolbox.app/Contents/MacOS/UnrealToolbox";

		readonly DirectoryInfo _directory = Directory.CreateTempSubdirectory("UnrealToolbox-LoginItem-");

		DirectoryReference DataDir => DirectoryReference.Combine(new DirectoryReference(_directory.FullName), "Data");

		string LaunchAgentsDir => Path.Combine(_directory.FullName, "Library", "LaunchAgents");

		string PlistFile => Path.Combine(LaunchAgentsDir, MacLoginItem.PlistFileName);

		FileReference Marker => FileReference.Combine(DataDir, MacLoginItem.AutostartMarkerFileName);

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

		static void SkipOnWindows()
			=> Assert.SkipWhen(OperatingSystem.IsWindows(), "The login item is a macOS LaunchAgent with Unix paths.");

		sealed class RecordingLogger : ILogger
		{
			public List<(LogLevel Level, string Message)> Entries { get; } = new List<(LogLevel, string)>();

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;

			public bool IsEnabled(LogLevel logLevel) => true;

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
				=> Entries.Add((logLevel, formatter(state, exception)));
		}

		static XElement GetRootDictionary(string plist)
			=> XDocument.Parse(plist).Root!.Element("dict")!;

		static XElement GetValue(XElement dict, string key)
			=> dict.Elements("key").Single(x => x.Value == key).ElementsAfterSelf().First();

		static string CreatePlist(string body)
			=> "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\">\n<dict>\n" + body + "</dict>\n</plist>\n";

		static string ProgramArguments(string program)
			=> $"\t<key>ProgramArguments</key>\n\t<array>\n\t\t<string>{program}</string>\n\t\t<string>-quiet</string>\n\t</array>\n";

		string CreateOtherInstalledCopy()
		{
			string other = Path.Combine(_directory.FullName, "Other Toolbox.app", "Contents", "MacOS", "UnrealToolbox");
			Directory.CreateDirectory(Path.GetDirectoryName(other)!);
			File.WriteAllText(other, "");
			return other;
		}

		[Fact]
		public void LaunchAgentHasTheKeysLaunchdNeeds()
		{
			string plist = MacLoginItem.CreateLaunchAgent(Executable);
			XElement dict = GetRootDictionary(plist);

			Assert.StartsWith("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n", plist, StringComparison.Ordinal);
			Assert.Equal("string", GetValue(dict, "Label").Name.LocalName);
			Assert.Equal(MacLoginItem.Label, GetValue(dict, "Label").Value);
			XElement programArguments = GetValue(dict, "ProgramArguments");
			Assert.Equal("array", programArguments.Name.LocalName);
			Assert.Equal(new[] { Executable, "-quiet" }, programArguments.Elements().Select(x => x.Name.LocalName == "string" ? x.Value : x.Name.LocalName));
			Assert.Equal("true", GetValue(dict, "RunAtLoad").Name.LocalName);
			Assert.Equal("string", GetValue(dict, "LimitLoadToSessionType").Name.LocalName);
			Assert.Equal("Aqua", GetValue(dict, "LimitLoadToSessionType").Value);
			Assert.Equal("string", GetValue(dict, "ProcessType").Name.LocalName);
			Assert.Equal("Interactive", GetValue(dict, "ProcessType").Value);
			Assert.Equal("true", GetValue(dict, "AbandonProcessGroup").Name.LocalName);
			XElement associatedBundles = GetValue(dict, "AssociatedBundleIdentifiers");
			Assert.Equal("array", associatedBundles.Name.LocalName);
			Assert.Equal(new[] { MacLoginItem.BundleIdentifier }, associatedBundles.Elements("string").Select(x => x.Value));
			Assert.DoesNotContain(dict.Elements("key"), x => x.Value == "KeepAlive");
		}

		[Fact]
		public void LaunchAgentEscapesTheExecutablePath()
		{
			const string Path = "/Users/a&b/<Toolbox>/Unreal Toolbox.app/Contents/MacOS/UnrealToolbox";

			XElement dict = GetRootDictionary(MacLoginItem.CreateLaunchAgent(Path));

			Assert.Equal(Path, GetValue(dict, "ProgramArguments").Elements("string").First().Value);
		}

		[Fact]
		public void LaunchAgentRejectsControlCharacters()
		{
			Assert.Throws<ArgumentException>(() => MacLoginItem.CreateLaunchAgent("/Applications/Unreal\nToolbox.app/Contents/MacOS/UnrealToolbox"));
		}

		[Fact]
		public void LaunchAgentPassesPlutil()
		{
			Assert.SkipUnless(File.Exists("/usr/bin/plutil"), "plutil is part of macOS.");
			string file = Path.Combine(_directory.FullName, MacLoginItem.PlistFileName);
			File.WriteAllText(file, MacLoginItem.CreateLaunchAgent(Executable));

			using Process plutil = Process.Start(new ProcessStartInfo("/usr/bin/plutil", new[] { "-lint", file }) { RedirectStandardOutput = true })!;
			string output = plutil.StandardOutput.ReadToEnd();
			plutil.WaitForExit();

			Assert.True(plutil.ExitCode == 0, output);
		}

		[Fact]
		public void FirstWriteCreatesTheFolderTheItemAndTheMarker()
		{
			SkipOnWindows();
			Assert.False(Directory.Exists(LaunchAgentsDir));

			Assert.True(MacLoginItem.Write(Executable, DataDir, LaunchAgentsDir, NullLogger.Instance));

			byte[] written = File.ReadAllBytes(PlistFile);
			Assert.Equal(Encoding.UTF8.GetBytes(MacLoginItem.CreateLaunchAgent(Executable)), written);
			Assert.NotEqual(0xEF, written[0]);
			Assert.True(FileReference.Exists(Marker));
			Assert.Equal(UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.GroupRead | UnixFileMode.OtherRead, File.GetUnixFileMode(PlistFile));
			Assert.False(File.Exists(Path.Combine(LaunchAgentsDir, MacLoginItem.TemporaryFileName)));
		}

		[Fact]
		public void EmptyItemFileIsReplaced()
		{
			SkipOnWindows();
			Directory.CreateDirectory(LaunchAgentsDir);
			File.WriteAllText(PlistFile, "\n");
			DirectoryReference.CreateDirectory(DataDir);
			FileReference.WriteAllText(Marker, "");

			Assert.True(MacLoginItem.Write(Executable, DataDir, LaunchAgentsDir, NullLogger.Instance));

			Assert.Equal(MacLoginItem.CreateLaunchAgent(Executable), File.ReadAllText(PlistFile));
		}

		// Write must leave a file it decided not to replace exactly as it was.
		void AssertWriteLeavesItemAlone(string content)
		{
			Directory.CreateDirectory(LaunchAgentsDir);
			File.WriteAllText(PlistFile, content);
			DateTime writeTime = new DateTime(2020, 1, 1, 0, 0, 0, DateTimeKind.Utc);
			File.SetLastWriteTimeUtc(PlistFile, writeTime);

			Assert.False(MacLoginItem.Write(Executable, DataDir, LaunchAgentsDir, NullLogger.Instance));

			Assert.Equal(content, File.ReadAllText(PlistFile));
			Assert.Equal(writeTime, File.GetLastWriteTimeUtc(PlistFile));
		}

		[Fact]
		public void IdenticalItemIsNotRewrittenButItsMarkerIsRestored()
		{
			SkipOnWindows();
			Assert.True(MacLoginItem.Write(Executable, DataDir, LaunchAgentsDir, NullLogger.Instance));
			DateTime writeTime = new DateTime(2020, 1, 1, 0, 0, 0, DateTimeKind.Utc);
			File.SetLastWriteTimeUtc(PlistFile, writeTime);
			FileReference.Delete(Marker);

			Assert.True(MacLoginItem.Write(Executable, DataDir, LaunchAgentsDir, NullLogger.Instance));

			Assert.Equal(writeTime, File.GetLastWriteTimeUtc(PlistFile));
			Assert.True(FileReference.Exists(Marker));
		}

		[Fact]
		public void MovedAppRewritesItsItem()
		{
			SkipOnWindows();
			const string OldExecutable = "/Users/user/Downloads/Unreal Toolbox.app/Contents/MacOS/UnrealToolbox";
			Assert.True(MacLoginItem.Write(OldExecutable, DataDir, LaunchAgentsDir, NullLogger.Instance));

			Assert.True(MacLoginItem.Write(Executable, DataDir, LaunchAgentsDir, NullLogger.Instance));

			Assert.Equal(MacLoginItem.CreateLaunchAgent(Executable), File.ReadAllText(PlistFile));
		}

		[Fact]
		public void RemovedItemIsNotAddedBack()
		{
			SkipOnWindows();
			Assert.Null(MacLoginItem.GetLaunchAgent(null, addedBefore: true, Executable, out bool unreadable));
			Assert.False(unreadable);

			Assert.True(MacLoginItem.Write(Executable, DataDir, LaunchAgentsDir, NullLogger.Instance));
			File.Delete(PlistFile);
			Assert.False(MacLoginItem.Write(Executable, DataDir, LaunchAgentsDir, NullLogger.Instance));
			Assert.False(File.Exists(PlistFile));
		}

		[Fact]
		public void MissingItemWithoutAMarkerIsAdded()
		{
			Assert.Equal(MacLoginItem.CreateLaunchAgent(Executable), MacLoginItem.GetLaunchAgent(null, addedBefore: false, Executable, out bool unreadable));
			Assert.False(unreadable);
		}

		[Fact]
		public void BinaryPlistIsLeftAlone()
		{
			SkipOnWindows();
			Directory.CreateDirectory(LaunchAgentsDir);
			// The start of a binary plist that defaults writes: the magic, a one-entry dictionary marker and non-UTF-8 bytes.
			byte[] binary = "bplist00"u8.ToArray().Concat(new byte[] { 0xD1, 0x01, 0x02, 0x58, 0x44, 0x69, 0x73, 0x61, 0x62, 0x6C, 0x65, 0x64, 0x09, 0x08, 0x0B, 0xFF }).ToArray();
			File.WriteAllBytes(PlistFile, binary);
			RecordingLogger logger = new RecordingLogger();

			Assert.False(MacLoginItem.Write(Executable, DataDir, LaunchAgentsDir, logger));

			Assert.Equal(binary, File.ReadAllBytes(PlistFile));
			Assert.Contains(logger.Entries, x => x.Level == LogLevel.Warning && x.Message.Contains("not an XML property list", StringComparison.Ordinal));
		}

		[Fact]
		public void MalformedPlistIsLeftAlone()
		{
			SkipOnWindows();
			const string Malformed = "<plist><dict><key>Label</key>";
			Assert.Null(MacLoginItem.GetLaunchAgent(Malformed, addedBefore: true, Executable, out bool unreadable));
			Assert.True(unreadable);

			AssertWriteLeavesItemAlone(Malformed);
		}

		[Fact]
		public void DisabledItemIsLeftAlone()
		{
			SkipOnWindows();
			string disabled = CreatePlist(ProgramArguments(Executable) + "\t<key>Disabled</key>\n\t<true/>\n");

			Assert.Null(MacLoginItem.GetLaunchAgent(disabled, addedBefore: true, Executable, out bool unreadable));
			Assert.False(unreadable);

			AssertWriteLeavesItemAlone(disabled);
		}

		[Fact]
		public void ItemForAnotherInstalledCopyIsLeftAlone()
		{
			SkipOnWindows();
			string other = CreateOtherInstalledCopy();
			string programArguments = CreatePlist(ProgramArguments(other));
			string program = CreatePlist($"\t<key>Program</key>\n\t<string>{other}</string>\n");

			Assert.Null(MacLoginItem.GetLaunchAgent(programArguments, addedBefore: true, Executable, out _));
			Assert.Null(MacLoginItem.GetLaunchAgent(program, addedBefore: true, Executable, out _));

			AssertWriteLeavesItemAlone(programArguments);
			AssertWriteLeavesItemAlone(program);
		}

		[Fact]
		public void ProgramTakesPrecedenceOverProgramArgumentsAsInLaunchd()
		{
			SkipOnWindows();
			string other = CreateOtherInstalledCopy();
			string plist = CreatePlist($"\t<key>Program</key>\n\t<string>{Executable}</string>\n" + ProgramArguments(other));

			Assert.Equal(MacLoginItem.CreateLaunchAgent(Executable), MacLoginItem.GetLaunchAgent(plist, addedBefore: true, Executable, out _));
		}

		[Theory]
		[InlineData(Executable)]
		[InlineData("/Users/user/Downloads/Unreal Toolbox.app/Contents/MacOS/UnrealToolbox")]
		public void ItemForThisCopyOrAMissingOneIsReplaced(string program)
		{
			Assert.Equal(MacLoginItem.CreateLaunchAgent(Executable), MacLoginItem.GetLaunchAgent(CreatePlist(ProgramArguments(program)), addedBefore: true, Executable, out bool unreadable));
			Assert.False(unreadable);
		}

		[Theory]
		[InlineData("")]
		[InlineData("\t<key>ProgramArguments</key>\n\t<array/>\n")]
		[InlineData("\t<key>ProgramArguments</key>\n\t<array>\n\t\t<integer>1</integer>\n\t</array>\n")]
		public void ItemWithoutAProgramIsReplaced(string body)
		{
			SkipOnWindows();
			Assert.Equal(MacLoginItem.CreateLaunchAgent(Executable), MacLoginItem.GetLaunchAgent(CreatePlist(body), addedBefore: true, Executable, out _));

			Directory.CreateDirectory(LaunchAgentsDir);
			File.WriteAllText(PlistFile, CreatePlist(body));
			Assert.True(MacLoginItem.Write(Executable, DataDir, LaunchAgentsDir, NullLogger.Instance));
			Assert.Equal(MacLoginItem.CreateLaunchAgent(Executable), File.ReadAllText(PlistFile));
		}

		[Theory]
		[InlineData(Executable, true, true, "side-by-side copy", LogLevel.Debug)]
		[InlineData("/Users/user/UnrealToolbox/bin/Development/net10.0/UnrealToolbox", false, true, "Toolbox is not running from an app bundle", LogLevel.Debug)]
		[InlineData(null, false, true, "Toolbox is not running from an app bundle", LogLevel.Debug)]
		[InlineData("/Volumes/Unreal Toolbox/Unreal Toolbox.app/Contents/MacOS/UnrealToolbox", false, true, "running from a mounted volume", LogLevel.Information)]
		[InlineData("/private/var/folders/lq/x/T/AppTranslocation/0A1B/d/Unreal Toolbox.app/Contents/MacOS/UnrealToolbox", false, true, "move Unreal Toolbox to Applications with Finder", LogLevel.Warning)]
		[InlineData(Executable, false, false, "treated as a development build", LogLevel.Information)]
		public void CopiesThatCannotStartAtLoginAreSkippedWithTheirReason(string? processPath, bool hasDataDirOverride, bool isVersioned, string reason, LogLevel level)
		{
			SkipOnWindows();
			MacLoginItem.SkipReason? skipReason = MacLoginItem.GetSkipReason(processPath, hasDataDirOverride, isVersioned);
			Assert.NotNull(skipReason);
			Assert.Contains(reason, skipReason.Message, StringComparison.Ordinal);
			Assert.Equal(level, skipReason.Level);

			RecordingLogger logger = new RecordingLogger();
			Assert.False(MacLoginItem.Register(processPath, LaunchAgentsDir, DataDir, hasDataDirOverride, isVersioned, logger));

			(LogLevel loggedLevel, string message) = Assert.Single(logger.Entries);
			Assert.Equal(level, loggedLevel);
			Assert.Contains(reason, message, StringComparison.Ordinal);
			Assert.False(Directory.Exists(LaunchAgentsDir));
			Assert.False(FileReference.Exists(Marker));
		}

		[Fact]
		public void InstalledBundleIsNotSkipped()
		{
			SkipOnWindows();
			Assert.Null(MacLoginItem.GetSkipReason(Executable, hasDataDirOverride: false, isVersioned: true));
		}

		[Fact]
		public void InstalledBundleIsAddedToLoginItems()
		{
			SkipOnWindows();
			RecordingLogger logger = new RecordingLogger();

			Assert.True(MacLoginItem.Register(Executable, LaunchAgentsDir, DataDir, hasDataDirOverride: false, isVersioned: true, logger));

			Assert.Equal(MacLoginItem.CreateLaunchAgent(Executable), File.ReadAllText(PlistFile));
			Assert.True(FileReference.Exists(Marker));
			Assert.Contains(logger.Entries, x => x.Level == LogLevel.Information && x.Message.Contains("Added Unreal Toolbox to login items", StringComparison.Ordinal));
		}

		[Fact]
		public void MissingLaunchAgentsFolderIsReported()
		{
			SkipOnWindows();
			RecordingLogger logger = new RecordingLogger();

			Assert.False(MacLoginItem.Register(Executable, launchAgentsDir: null, DataDir, hasDataDirOverride: false, isVersioned: true, logger));

			Assert.Equal(LogLevel.Warning, Assert.Single(logger.Entries).Level);
		}

		[Fact]
		public void WriteFailureIsLoggedAndNotThrown()
		{
			SkipOnWindows();
			// A file where the LaunchAgents folder should be makes creating the folder fail.
			string blocked = Path.Combine(_directory.FullName, "Blocked");
			File.WriteAllText(blocked, "");
			RecordingLogger logger = new RecordingLogger();

			Assert.False(MacLoginItem.Register(Executable, Path.Combine(blocked, "LaunchAgents"), DataDir, hasDataDirOverride: false, isVersioned: true, logger));

			Assert.Equal(LogLevel.Warning, Assert.Single(logger.Entries).Level);
			Assert.False(FileReference.Exists(Marker));
		}

		[Fact]
		public void ReadOnlyLaunchAgentsFolderIsLoggedAndNotThrown()
		{
			SkipOnWindows();
			Assert.SkipWhen(Environment.UserName == "root", "root can write to a read-only folder.");
			Directory.CreateDirectory(LaunchAgentsDir);
			File.SetUnixFileMode(LaunchAgentsDir, UnixFileMode.UserRead | UnixFileMode.UserExecute);
			RecordingLogger logger = new RecordingLogger();
			try
			{
				Assert.False(MacLoginItem.Register(Executable, LaunchAgentsDir, DataDir, hasDataDirOverride: false, isVersioned: true, logger));

				Assert.Equal(LogLevel.Warning, Assert.Single(logger.Entries).Level);
				Assert.False(File.Exists(PlistFile));
				Assert.False(FileReference.Exists(Marker));
			}
			finally
			{
				File.SetUnixFileMode(LaunchAgentsDir, UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute);
			}
		}

		[Theory]
		[InlineData("/Users/user/Library/Application Support", "/Users/user/Library/LaunchAgents")]
		[InlineData("/Users/user/Library/Application Support/", "/Users/user/Library/LaunchAgents")]
		[InlineData("", null)]
		[InlineData("Library/Application Support", null)]
		public void LaunchAgentsFolderIsNextToApplicationSupport(string localApplicationData, string? expected)
		{
			SkipOnWindows();
			Assert.Equal(expected, MacLoginItem.GetLaunchAgentsDirectory(localApplicationData));
		}

		[Fact]
		public void BuildWithoutAProcessPathIsUnversioned()
		{
			Assert.False(MacLoginItem.IsVersioned(null));
		}
	}
}
