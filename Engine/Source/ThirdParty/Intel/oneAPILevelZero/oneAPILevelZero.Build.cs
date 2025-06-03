// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;
using System.IO;

public class oneAPILevelZero : ModuleRules
{
	protected virtual string oneAPILevelZeroVersion
	{
		get
		{
			return "1.21.9";
		}
	}

	protected virtual string oneAPILibName
	{
		get
		{
			return "ze_loader";
		}
	}

	protected virtual string IncRootDirectory { get { return ModuleDirectory; } }
	protected virtual string LibRootDirectory { get { return PlatformModuleDirectory; } }

	protected virtual string oneAPILevelZeroIncPath
	{
		get
		{
			return Path.Combine(IncRootDirectory, oneAPILevelZeroVersion, "include");
		}
	}
	protected virtual string oneAPILevelZeroLibPath
	{
		get
		{
			return Path.Combine(LibRootDirectory, oneAPILevelZeroVersion, "lib");
		}
	}

	public oneAPILevelZero(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;


		PublicSystemIncludePaths.Add(oneAPILevelZeroIncPath);

		string LibPath;

		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Windows))
		{
			LibPath = Path.Combine(oneAPILevelZeroLibPath, "Win64");

			LibPath = Path.Combine(LibPath, Target.Architecture.WindowsLibDir);
			LibPath = Target.Configuration == UnrealTargetConfiguration.Debug && Target.bDebugBuildsActuallyUseDebugCRT
				? Path.Combine(LibPath, "Debug", $"{oneAPILibName}.lib")
				: Path.Combine(LibPath, "Release", $"{oneAPILibName}.lib");

			PublicAdditionalLibraries.Add(LibPath);
		}
		else if (Target.IsInPlatformGroup(UnrealPlatformGroup.Unix))
		{
			if (Target.Type == TargetType.Server)
			{
				string Err = string.Format("{0} dedicated server is made to depend on {1}. We want to avoid this, please correct module dependencies.", Target.Platform.ToString(), this.ToString());
				System.Console.WriteLine(Err);
				throw new BuildException(Err);
			}

			LibPath = Target.Configuration == UnrealTargetConfiguration.Debug && Target.bDebugBuildsActuallyUseDebugCRT
				? Path.Combine("Debug", $"lib{oneAPILibName}.a")
				: Path.Combine("Release", $"lib{oneAPILibName}.a");

			PublicAdditionalLibraries.Add(Path.Combine(oneAPILevelZeroLibPath, "Unix", Target.Architecture.LinuxName, LibPath));
		}
	}
}
