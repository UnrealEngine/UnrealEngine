// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using System.Text.RegularExpressions;
using UnrealBuildTool;

namespace Gauntlet.SelfTest
{
	/// <summary>
	/// Writes an empty desktop staged-build layout to a temp folder, so build discovery can run without a real build.
	/// </summary>
	internal sealed class StagedBuildFixture : IDisposable
	{
		private static readonly Dictionary<UnrealTargetPlatform, string> PlatformFolderPrefixes = new Dictionary<UnrealTargetPlatform, string>
		{
			[UnrealTargetPlatform.Win64] = "Windows",
			[UnrealTargetPlatform.Linux] = "Linux",
			[UnrealTargetPlatform.Mac] = "Mac",
		};

		public string RootPath { get; }

		public string OwnedPath { get; }

		public string ProjectName { get; }

		public StagedBuildFixture(string InBuildName, string InProjectName, IEnumerable<UnrealTargetPlatform> InPlatforms,
			IEnumerable<UnrealTargetConfiguration> InConfigurations)
		{
			// The staged source also matches the root folder name against platform names
			foreach (string PlatformName in PlatformFolderPrefixes.Values)
			{
				if (InBuildName.Contains(PlatformName, StringComparison.OrdinalIgnoreCase))
				{
					throw new ArgumentException($"Build name {InBuildName} must not contain {PlatformName}", nameof(InBuildName));
				}
			}

			List<UnrealTargetPlatform> Platforms = new List<UnrealTargetPlatform>(InPlatforms);
			foreach (UnrealTargetPlatform Platform in Platforms)
			{
				if (!PlatformFolderPrefixes.ContainsKey(Platform))
				{
					throw new ArgumentException($"Unsupported fixture platform {Platform}", nameof(InPlatforms));
				}
			}

			ProjectName = InProjectName;
			OwnedPath = Path.Combine(Path.GetTempPath(), "GauntletFixture-" + Guid.NewGuid().ToString("N"));
			RootPath = Path.Combine(OwnedPath, InBuildName);

			string ShortName = Regex.Replace(InProjectName, "Game", "", RegexOptions.IgnoreCase);
			List<UnrealTargetConfiguration> Configurations = new List<UnrealTargetConfiguration>(InConfigurations);

			foreach (UnrealTargetPlatform Platform in Platforms)
			{
				string PlatformFolder = PlatformFolderPrefixes[Platform];

				foreach (string Role in new[] { "Client", "Server" })
				{
					string ProjectFolder = Path.Combine(RootPath, PlatformFolder + Role, InProjectName);
					Directory.CreateDirectory(Path.Combine(ProjectFolder, "Content"));
					string BinaryFolder = Path.Combine(ProjectFolder, "Binaries", Platform.ToString());
					Directory.CreateDirectory(BinaryFolder);

					foreach (UnrealTargetConfiguration Configuration in Configurations)
					{
						string Suffix = Configuration == UnrealTargetConfiguration.Development ? "" : $"-{Platform}-{Configuration}";
						string Exe = Path.Combine(BinaryFolder, ShortName + Role + Suffix);

						if (Platform == UnrealTargetPlatform.Win64)
						{
							File.WriteAllBytes(Exe + ".exe", Array.Empty<byte>());
						}
						else if (Platform == UnrealTargetPlatform.Linux)
						{
							File.WriteAllBytes(Exe, Array.Empty<byte>());
						}
						else
						{
							Directory.CreateDirectory(Path.Combine(Exe + ".app", "Contents", "MacOS"));
						}
					}
				}
			}
		}

		public void WriteArtifactMetadata(string Branch, string Change, string Preflight, string BuildName)
		{
			Dictionary<string, string> Metadata = new Dictionary<string, string>
			{
				["branch"] = Branch,
				["change"] = Change,
				["preflight"] = Preflight,
				["buildName"] = BuildName,
			};
			File.WriteAllText(Path.Combine(RootPath, "artifactmetadata.json"), JsonSerializer.Serialize(Metadata));
		}

		public void Dispose()
		{
			if (Directory.Exists(OwnedPath))
			{
				Directory.Delete(OwnedPath, true);
			}
		}
	}
}
