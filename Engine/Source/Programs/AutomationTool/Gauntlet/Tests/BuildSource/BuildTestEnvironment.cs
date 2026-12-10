// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using EpicGames.Core;
using Gauntlet.SelfTest;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool;

namespace Gauntlet.Tests.BuildSource
{
	internal sealed class BuildTestEnvironment : IDisposable
	{
		// Not "FixtureGame": a Linux staged search would take the project folder for an executable.
		public const string ProjectName = "GameFixture";

		public static readonly FileReference ProjectFile = new FileReference(
			Path.Combine(Path.GetTempPath(), "GauntletFixtureProject", ProjectName + ".uproject"));

		public static readonly DirectoryReference UnrealPath = new DirectoryReference(Path.Combine(Path.GetTempPath(), "GauntletFixtureRoot"));

		public static readonly UnrealTargetPlatform Host = BuildHostPlatform.Current.Platform;

		private readonly Params SavedParams;

		public BuildTestEnvironment(params string[] Args)
		{
			SavedParams = Globals.Params;
			Globals.Params = new Params(Args);
		}

		public void Dispose()
		{
			Globals.Params = SavedParams;
		}

		public static UnrealTargetPlatform OtherPlatform()
		{
			return Host == UnrealTargetPlatform.Win64 ? UnrealTargetPlatform.Linux : UnrealTargetPlatform.Win64;
		}

		public static FakeBuild MakeBuild(UnrealTargetPlatform Platform, UnrealTargetRole Role,
			UnrealTargetConfiguration Configuration = UnrealTargetConfiguration.Development)
		{
			return new FakeBuild(Platform, Configuration, Role);
		}

		public static UnrealBuildSource CreateSource(params IBuild[] Builds)
		{
			return FakeBuildSource.Create(ProjectName, ProjectFile, UnrealPath, Builds);
		}

		public static string UnresolvedMessage(string Reference)
		{
			return $"Unable to resolve {Reference} to a valid build";
		}

		public static void EnsureAutomationPlatforms()
		{
			MethodInfo? Init = typeof(AutomationTool.Platform).GetMethod("InitializePlatforms", BindingFlags.NonPublic | BindingFlags.Static);
			Assert.IsNotNull(Init);
			Init.Invoke(null, new object[] { new HashSet<Assembly>() });
		}
	}
}
