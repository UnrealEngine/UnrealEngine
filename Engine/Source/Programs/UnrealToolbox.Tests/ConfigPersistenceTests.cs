// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Text;
using EpicGames.Core;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ConfigPersistenceTests : IDisposable
	{
		readonly DirectoryReference _tempRoot;

		public ConfigPersistenceTests()
		{
			_tempRoot = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", "ConfigPersistence", Guid.NewGuid().ToString("N")));
			DirectoryReference.CreateDirectory(_tempRoot);
		}

		public void Dispose()
		{
			try
			{
				if (DirectoryReference.Exists(_tempRoot))
				{
					Directory.Delete(_tempRoot.FullName, recursive: true);
				}
			}
			catch
			{
				// Another process holding a handle should not fail the test.
			}
		}

		// Local POCO so the test stays valid if real settings types are renamed or removed.
		public class TestSettings
		{
			public bool AutoUpdate { get; set; } = true;
			public string? OutputDir { get; set; }
		}

		[Fact]
		public void JsonConfigUpdateThenLoadInNewInstancePreservesValues()
		{
			// Two JsonConfig instances on the same file simulate close-then-reopen.
			FileReference file = FileReference.Combine(_tempRoot, "test.json");
			TestSettings settings = new TestSettings { AutoUpdate = false, OutputDir = @"C:\Downloads" };

			JsonConfig<TestSettings> writer = new JsonConfig<TestSettings>(file);
			Assert.True(writer.UpdateSettings(settings));

			JsonConfig<TestSettings> reader = new JsonConfig<TestSettings>(file);
			Assert.True(reader.LoadSettings());
			Assert.False(reader.Current.AutoUpdate);
			Assert.Equal(@"C:\Downloads", reader.Current.OutputDir);
		}

		[Fact]
		public void JsonConfigLoadAcceptsUtf8Bom()
		{
			// Existing settings written by text-based tools may include a UTF-8 byte-order mark.
			FileReference file = FileReference.Combine(_tempRoot, "test.json");
			File.WriteAllText(file.FullName, "{\"autoUpdate\":false}", new UTF8Encoding(encoderShouldEmitUTF8Identifier: true));

			JsonConfig<TestSettings> config = new JsonConfig<TestSettings>(file);

			Assert.True(config.LoadSettings());
			Assert.False(config.Current.AutoUpdate);
		}

		[Fact]
		public void JsonConfigLoadFromMissingFileIsNoOpAndKeepsDefaults()
		{
			FileReference file = FileReference.Combine(_tempRoot, "missing.json");
			JsonConfig<TestSettings> config = new JsonConfig<TestSettings>(file);

			Assert.False(FileReference.Exists(file));
			Assert.False(config.LoadSettings());
			Assert.True(config.Current.AutoUpdate);
		}

		[Fact]
		public void GeneralSettingsMissingFileDefaultsNewUsersToDarkThemeAndGlobalManagedToolsFolder()
		{
			FileReference file = FileReference.Combine(_tempRoot, "GeneralSettings.json");
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(file);

			Assert.False(config.LoadSettings());
			Assert.Equal(AppTheme.Dark, config.Current.Theme);
			Assert.True(config.Current.AlwaysUseGlobalManagedToolsRoot);
		}

		[Fact]
		public void GeneralSettingsLegacyFileDefaultsToGlobalManagedToolsFolder()
		{
			FileReference file = FileReference.Combine(_tempRoot, "GeneralSettings.json");
			File.WriteAllText(file.FullName, """{"theme":"Dark"}""");
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(file);

			Assert.True(config.LoadSettings());
			Assert.True(config.Current.AlwaysUseGlobalManagedToolsRoot);
		}

		[Fact]
		public void GeneralSettingsExplicitGlobalManagedToolsFolderOptOutIsPreserved()
		{
			FileReference file = FileReference.Combine(_tempRoot, "GeneralSettings.json");
			File.WriteAllText(file.FullName, """{"alwaysUseGlobalManagedToolsRoot":false}""");
			JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(file);

			Assert.True(config.LoadSettings());
			Assert.False(config.Current.AlwaysUseGlobalManagedToolsRoot);
		}

		[Fact]
		public void JsonConfigUpdateSameValuesTwiceSecondReturnsFalse()
		{
			// The bool return is the caller's signal to skip change notifications.
			FileReference file = FileReference.Combine(_tempRoot, "test.json");
			JsonConfig<TestSettings> config = new JsonConfig<TestSettings>(file);
			TestSettings settings = new TestSettings { AutoUpdate = false };

			Assert.True(config.UpdateSettings(settings));
			Assert.False(config.UpdateSettings(settings));
		}

		[Fact]
		public void JsonConfigFailedWriteKeepsLastPersistedSettings()
		{
			// Callers must never observe a value as current when its write did not complete.
			FileReference file = FileReference.Combine(_tempRoot, "test.json");
			JsonConfig<TestSettings> config = new JsonConfig<TestSettings>(file);
			Assert.True(config.UpdateSettings(new TestSettings { OutputDir = "persisted" }));

			File.Delete(file.FullName);
			Directory.CreateDirectory(file.FullName);
			Exception exception = Assert.ThrowsAny<Exception>(() => config.UpdateSettings(new TestSettings { OutputDir = "not-persisted" }));
			Assert.True(exception is IOException or UnauthorizedAccessException);

			Assert.Equal("persisted", config.Current.OutputDir);
		}

		[Fact]
		public void JsonConfigFailedLoadBlocksWriteUntilSuccessfulReload()
		{
			FileReference file = FileReference.Combine(_tempRoot, "test.json");
			const string malformedJson = "{\"outputDir\":\"malformed\"";
			File.WriteAllText(file.FullName, malformedJson);
			JsonConfig<TestSettings> config = new JsonConfig<TestSettings>(file);

			Assert.False(config.LoadSettings());
			Assert.Throws<InvalidOperationException>(() => config.UpdateSettings(new TestSettings { OutputDir = "not-persisted" }));
			Assert.Equal(malformedJson, File.ReadAllText(file.FullName));

			File.WriteAllText(file.FullName, "{\"outputDir\":\"persisted\"}");
			Assert.True(config.LoadSettings());
			Assert.Equal("persisted", config.Current.OutputDir);
			Assert.True(config.UpdateSettings(new TestSettings { OutputDir = "updated" }));

			JsonConfig<TestSettings> reader = new JsonConfig<TestSettings>(file);
			Assert.True(reader.LoadSettings());
			Assert.Equal("updated", reader.Current.OutputDir);
		}

		[Fact]
		public void JsonConfigRecoversCompletedIncomingTransaction()
		{
			// A failed final move must not discard the completed replacement on the next launch.
			FileReference file = FileReference.Combine(_tempRoot, "test.json");
			FileReference incomingFile = FileReference.Combine(_tempRoot, "test.json.incoming");
			File.WriteAllText(incomingFile.FullName, "{\"autoUpdate\":false,\"outputDir\":\"recovered\"}");

			JsonConfig<TestSettings> config = new JsonConfig<TestSettings>(file);

			Assert.True(config.LoadSettings());
			Assert.False(config.Current.AutoUpdate);
			Assert.Equal("recovered", config.Current.OutputDir);
			Assert.True(FileReference.Exists(file));
			Assert.False(FileReference.Exists(incomingFile));
		}

		[Fact]
		public void JsonConfigFailedReplacementKeepsExistingFile()
		{
			FileReference file = FileReference.Combine(_tempRoot, "test.json");
			JsonConfig<TestSettings> config = new JsonConfig<TestSettings>(file);
			Assert.True(config.UpdateSettings(new TestSettings { OutputDir = "persisted" }));
			byte[] persistedData = File.ReadAllBytes(file.FullName);
			FileReference incomingFile = FileReference.Combine(_tempRoot, "test.json.incoming");
			Directory.CreateDirectory(incomingFile.FullName);

			try
			{
				Exception exception = Assert.ThrowsAny<Exception>(() => config.UpdateSettings(new TestSettings { OutputDir = "replacement" }));
				Assert.True(exception is IOException or UnauthorizedAccessException);

				Assert.Equal(persistedData, File.ReadAllBytes(file.FullName));
				Assert.Equal("persisted", config.Current.OutputDir);
				JsonConfig<TestSettings> reader = new JsonConfig<TestSettings>(file);
				Assert.True(reader.LoadSettings());
				Assert.Equal("persisted", reader.Current.OutputDir);
			}
			finally
			{
				Directory.Delete(incomingFile.FullName, recursive: true);
			}
		}

		[Fact]
		public void JsonConfigNullDocumentKeepsLastPersistedSettings()
		{
			// JSON null is not a settings object and must not replace the last usable state.
			FileReference file = FileReference.Combine(_tempRoot, "test.json");
			JsonConfig<TestSettings> config = new JsonConfig<TestSettings>(file);
			TestSettings persisted = new TestSettings { AutoUpdate = false, OutputDir = "persisted" };
			Assert.True(config.UpdateSettings(persisted));
			File.WriteAllText(file.FullName, "null");

			Assert.False(config.LoadSettings());
			Assert.False(config.Current.AutoUpdate);
			Assert.Equal("persisted", config.Current.OutputDir);
			Assert.True(config.UpdateSettings(persisted));

			JsonConfig<TestSettings> repaired = new JsonConfig<TestSettings>(file);
			Assert.True(repaired.LoadSettings());
			Assert.False(repaired.Current.AutoUpdate);
			Assert.Equal("persisted", repaired.Current.OutputDir);
		}

		[Fact]
		public void DataDirDoesNotContainLegacyHordeTrayAppPath()
		{
			// Legacy path was %localappdata%\Epic Games\Horde\TrayApp; must not be reintroduced.
			string path = Program.DataDir.FullName;

			Assert.DoesNotContain(@"Horde\TrayApp", path, StringComparison.OrdinalIgnoreCase);
			Assert.DoesNotContain(@"Horde/TrayApp", path, StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public void DataDirResolvesUnderEpicGamesUnrealToolbox()
		{
			// Cross-platform: the suffix holds on Linux/macOS too (under $XDG_DATA_HOME /
			// ~/Library/Application Support), so no OS guard is needed.
			string path = Program.DataDir.FullName;

			Assert.EndsWith(
				Path.Combine("Epic Games", "Unreal Toolbox"),
				path,
				StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public void LogFileLivesUnderDataDir()
		{
			string logPath = Program.LogFile.FullName;
			string dataPath = Program.DataDir.FullName;

			Assert.StartsWith(dataPath, logPath, StringComparison.OrdinalIgnoreCase);
			Assert.EndsWith("Log.txt", logPath, StringComparison.OrdinalIgnoreCase);
		}
	}
}
