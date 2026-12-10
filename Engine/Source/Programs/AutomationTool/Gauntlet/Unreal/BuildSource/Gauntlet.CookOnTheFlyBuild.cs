// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnrealBuildTool;

namespace Gauntlet
{
	/// <summary>
	/// A build that runs monolithic executables directly from the workspace's project Binaries folder,
	/// with cooked data provided on demand by a cook-on-the-fly server (see -build=cotf).
	///
	/// Derives from NativeStagedBuild so that per-platform device install/run paths treat it as a
	/// run-in-place build with no file copying. ExecutablePath is absolute (BuildPath is a scratch
	/// directory, kept separate from the workspace so device artifact cleaning can never touch real
	/// project files).
	/// </summary>
	public class CookOnTheFlyBuild : NativeStagedBuild
	{
		/// <summary>
		/// True when this executable is a shared 'Game' target (e.g. LyraGame.exe) rather than a
		/// dedicated Client/Server target. Shared game targets are preferred for client roles to
		/// match staged-build behavior (a 'Windows' staged folder contains the Game executable),
		/// and because dedicated Client targets cannot host sessions.
		/// </summary>
		public bool IsSharedGameTarget { get; protected set; }

		public override int PreferenceOrder { get { return IsSharedGameTarget ? 1 : 2; } }

		public CookOnTheFlyBuild(UnrealTargetPlatform InPlatform, UnrealTargetConfiguration InConfig, UnrealTargetRole InRole,
			string InScratchPath, string InAbsoluteExecutablePath, string InFlavor = "", bool InIsSharedGameTarget = false)
			: base(InPlatform, InConfig, InRole, InScratchPath, InAbsoluteExecutablePath, InFlavor)
		{
			IsSharedGameTarget = InIsSharedGameTarget;
		}

		/// <summary>
		/// Discovers cook-on-the-fly runnable executables in a workspace project's Binaries/&lt;Platform&gt; folder.
		/// One build is returned per executable whose name maps to a Gauntlet role/configuration
		/// (e.g. LyraGame.exe, LyraClient.exe, LyraServer-Win64-Test.exe).
		/// </summary>
		/// <param name="InPlatform">Platform to discover executables for</param>
		/// <param name="InProjectName">Project name, e.g. Lyra</param>
		/// <param name="InProjectDir">Absolute path to the directory containing the .uproject</param>
		/// <param name="InScratchPath">Scratch directory to use as the build's nominal BuildPath</param>
		public static IEnumerable<CookOnTheFlyBuild> CreateFromWorkspace(UnrealTargetPlatform InPlatform, string InProjectName, string InProjectDir, string InScratchPath)
		{
			List<CookOnTheFlyBuild> Builds = new List<CookOnTheFlyBuild>();

			string BinariesDir = Path.Combine(InProjectDir, "Binaries", InPlatform.ToString());

			if (!Directory.Exists(BinariesDir))
			{
				Log.Info("CookOnTheFly: no workspace binaries folder at {Path}", BinariesDir);
				return Builds;
			}

			string Extension = AutomationTool.Platform.GetExeExtension(InPlatform);
			// ShortName must be derived exactly as UnrealHelpers.GetUnrealConfigFromFileName derives it
			// (every 'Game' occurrence removed, not just a trailing suffix): the glob below is only a
			// prefilter for that matcher, and both must accept the same executable names.
			string ShortName = System.Text.RegularExpressions.Regex.Replace(InProjectName, "Game", "", System.Text.RegularExpressions.RegexOptions.IgnoreCase);

			DirectoryInfo Di = new DirectoryInfo(BinariesDir);
			IEnumerable<FileInfo> Candidates = Di.GetFiles(ShortName + "*" + Extension);

			foreach (FileInfo App in Candidates)
			{
				UnrealHelpers.ConfigInfo Info = UnrealHelpers.GetUnrealConfigFromFileName(InProjectName, App.Name);

				if (Info.Configuration == UnrealTargetConfiguration.Unknown || Info.RoleType == UnrealTargetRole.Unknown)
				{
					continue;
				}

				// Only monolithic cooked-data roles are runnable this way
				if (!Info.RoleType.IsClient() && !Info.RoleType.IsServer())
				{
					continue;
				}

				if (Builds.Any(B => B.Configuration == Info.Configuration && B.Role == Info.RoleType && B.Flavor == Info.Flavor && B.IsSharedGameTarget == Info.SharedBuild))
				{
					continue;
				}

				Builds.Add(new CookOnTheFlyBuild(InPlatform, Info.Configuration, Info.RoleType, InScratchPath, App.FullName, Info.Flavor, Info.SharedBuild));
			}

			return Builds;
		}
	}
}
