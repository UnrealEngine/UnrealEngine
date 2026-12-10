// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using EpicGames.Core;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class JsonConfigRecoveryTests : IDisposable
	{
		readonly DirectoryReference _tempRoot = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", "JsonConfigRecovery", Guid.NewGuid().ToString("N")));

		public JsonConfigRecoveryTests()
		{
			DirectoryReference.CreateDirectory(_tempRoot);
		}

		public void Dispose()
		{
			Directory.Delete(_tempRoot.FullName, recursive: true);
		}

		public class TestSettings
		{
			public bool AutoUpdate { get; set; } = true;
			public string? OutputDir { get; set; }
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void FailedTransactionRecoveryPreservesSettingsUntilReload(bool throwOnError)
		{
			// A completed transaction may be the only saved copy after an interrupted replacement.
			FileReference file = FileReference.Combine(_tempRoot, "test.json");
			FileReference incomingFile = FileReference.Combine(_tempRoot, "test.json.incoming");
			const string savedJson = "{\"autoUpdate\":false,\"outputDir\":\"saved-folder\"}";
			File.WriteAllText(incomingFile.FullName, savedJson);
			Directory.CreateDirectory(file.FullName);
			JsonConfig<TestSettings> config = new JsonConfig<TestSettings>(file);

			bool loaded = false;
			Exception? loadException = Record.Exception(() => loaded = config.LoadSettings(throwOnError));
			Directory.Delete(file.FullName);

			// Removing the obstruction must not enable saving defaults over unread settings.
			Exception? saveException = Record.Exception(() => config.UpdateSettings(new TestSettings()));
			Assert.True(FileReference.Exists(incomingFile), "Failed recovery must preserve the only saved settings copy.");
			Assert.Equal(savedJson, File.ReadAllText(incomingFile.FullName));
			Assert.IsType<InvalidOperationException>(saveException);
			Assert.False(loaded);
			if (throwOnError)
			{
				Assert.IsType<IOException>(loadException);
			}
			else
			{
				Assert.Null(loadException);
			}

			Assert.True(config.LoadSettings(throwOnError: true));
			Assert.False(config.Current.AutoUpdate);
			Assert.Equal("saved-folder", config.Current.OutputDir);
			Assert.False(FileReference.Exists(incomingFile));
			Assert.True(config.UpdateSettings(new TestSettings { AutoUpdate = false, OutputDir = "updated-folder" }));

			JsonConfig<TestSettings> reader = new JsonConfig<TestSettings>(file);
			Assert.True(reader.LoadSettings(throwOnError: true));
			Assert.False(reader.Current.AutoUpdate);
			Assert.Equal("updated-folder", reader.Current.OutputDir);
		}

		[Fact]
		public void LockedTransactionRecoveryPreservesSettingsAfterLockIsReleased()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows mandatory file locking.");
			FileReference file = FileReference.Combine(_tempRoot, "test.json");
			FileReference incomingFile = FileReference.Combine(_tempRoot, "test.json.incoming");
			const string savedJson = "{\"autoUpdate\":false,\"outputDir\":\"saved-folder\"}";
			File.WriteAllText(incomingFile.FullName, savedJson);
			JsonConfig<TestSettings> config = new JsonConfig<TestSettings>(file);

			using (FileStream readLock = new FileStream(incomingFile.FullName, FileMode.Open, FileAccess.Read, FileShare.Read))
			{
				Assert.False(config.LoadSettings());
			}

			Exception? saveException = Record.Exception(() => config.UpdateSettings(new TestSettings()));
			Assert.True(FileReference.Exists(incomingFile), "A temporary file lock must not cause saved settings to be overwritten.");
			Assert.Equal(savedJson, File.ReadAllText(incomingFile.FullName));
			Assert.IsType<InvalidOperationException>(saveException);
			Assert.True(config.LoadSettings(throwOnError: true));
			Assert.False(config.Current.AutoUpdate);
			Assert.Equal("saved-folder", config.Current.OutputDir);
		}
	}
}
