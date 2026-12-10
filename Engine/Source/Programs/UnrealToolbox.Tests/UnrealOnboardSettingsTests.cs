// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using EpicGames.Core;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers <see cref="UnrealOnboardSettings"/> persistence via <see cref="JsonConfig{T}"/>: an old on-disk file
	/// carrying the retired single <c>p4ManifestPath</c> string loads without throwing (the unknown key is dropped and
	/// <see cref="UnrealOnboardSettings.P4ManifestPaths"/> defaults empty), and the new list round-trips.
	/// </summary>
	public class UnrealOnboardSettingsTests
	{
		[Fact]
		public void Old_single_manifest_path_field_loads_without_throwing_and_defaults_empty()
		{
			FileReference file = TempFile();
			try
			{
				File.WriteAllText(file.FullName, "{\"p4ManifestPath\":\"//depot/catalog/manifest.json\",\"deployToolId\":\"deploy-tool-windows\"}");
				JsonConfig<UnrealOnboardSettings> config = new JsonConfig<UnrealOnboardSettings>(file);

				bool loaded = config.LoadSettings();

				Assert.True(loaded);
				Assert.NotNull(config.Current.P4ManifestPaths);
				Assert.Empty(config.Current.P4ManifestPaths);
				Assert.Equal("deploy-tool-windows", config.Current.DeployToolId);
			}
			finally
			{
				DeleteTempFile(file);
			}
		}

		[Fact]
		public void Manifest_paths_list_round_trips()
		{
			FileReference file = TempFile();
			try
			{
				JsonConfig<UnrealOnboardSettings> config = new JsonConfig<UnrealOnboardSettings>(file);
				UnrealOnboardSettings settings = config.Current;
				settings.P4ManifestPaths = new List<string> { "//depot/a/manifest.json", "//depot/b/manifest.json" };
				config.UpdateSettings(settings);

				JsonConfig<UnrealOnboardSettings> reloaded = new JsonConfig<UnrealOnboardSettings>(file);
				reloaded.LoadSettings();

				Assert.Equal(new[] { "//depot/a/manifest.json", "//depot/b/manifest.json" }, reloaded.Current.P4ManifestPaths);
			}
			finally
			{
				DeleteTempFile(file);
			}
		}

		[Fact]
		public void Default_manifest_paths_is_empty_not_null()
		{
			Assert.NotNull(new UnrealOnboardSettings().P4ManifestPaths);
			Assert.Empty(new UnrealOnboardSettings().P4ManifestPaths);
		}

		static FileReference TempFile() => new FileReference(Path.Combine(Path.GetTempPath(), $"uc-settings-{Guid.NewGuid():N}.json"));

		static void DeleteTempFile(FileReference file)
		{
			try
			{
				FileReference.Delete(file);
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
			}
		}
	}
}
