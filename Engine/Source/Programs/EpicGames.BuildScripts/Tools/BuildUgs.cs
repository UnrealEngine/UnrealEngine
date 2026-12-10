// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using AutomationTool;
using EpicGames.BuildGraph;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using EpicGames.Horde.Utilities;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;
using UnrealBuildTool;

namespace EpicGames.BuildScripts.Tools;

/// <summary>
/// Builds, tests, and publishes UnrealGameSync.
/// </summary>
public class BuildUgs : BgGraphBuilder
{
	private class Options
	{
		/// <summary>
		/// Stream to submit binaries to.
		/// </summary>
		[CommandLine("-SubmitToStream=")]
		public string SubmitToStream { get; set; } = "";

		/// <summary>
		/// Depot branch to submit binaries to.
		/// </summary>
		[CommandLine("-SubmitToBranch=")]
		public string SubmitToBranch { get; set; } = "";

		/// <summary>
		/// Include the launcher installer in the regular client distribution.
		/// </summary>
		[CommandLine("-IncludeInstaller=")]
		public bool IncludeInstaller { get; set; } = false;

		/// <summary>
		/// Settings file for publishing Windows and Linux tools to Horde.
		/// </summary>
		[CommandLine("-HordeSettings=")]
		public FileReference? HordeSettings { get; set; }

		/// <summary>
		/// Settings file for publishing Mac tools to Horde.
		/// </summary>
		[CommandLine("-HordeSettingsMac=")]
		public FileReference? HordeSettingsMac { get; set; }

		/// <summary>
		/// Sign Windows binaries and the installer when running on a build machine.
		/// </summary>
		[CommandLine("-SignBinaries=")]
		public bool SignBinaries { get; set; } = false;
	}

	private static DirectoryReference UgsDir =>
		DirectoryReference.Combine(Unreal.RootDirectory, "Engine", "Source", "Programs", "UnrealGameSync");

	private static DirectoryReference UgsOutputDir =>
		DirectoryReference.Combine(Unreal.RootDirectory, "LocalBuilds", "UnrealGameSync");

	private static DirectoryReference UgsZipOutputDir =>
		DirectoryReference.Combine(Unreal.RootDirectory, "LocalBuilds", "UnrealGameSyncZip");

	private static DirectoryReference UgsCmdOutputDir =>
		DirectoryReference.Combine(Unreal.RootDirectory, "LocalBuilds", "UnrealGameSyncCmd");

	private static DirectoryReference InstallerDir =>
		DirectoryReference.Combine(UgsDir, "Installer");

	private static DirectoryReference InstallerPublishDir =>
		DirectoryReference.Combine(Unreal.RootDirectory, "LocalBuilds", "UnrealGameSyncInstaller");

	private static FileReference InstallerFile =>
		FileReference.Combine(InstallerDir, "bin", "Release", "UnrealGameSync.msi");

	private static FileReference PublishedInstallerFile =>
		FileReference.Combine(InstallerPublishDir, "UnrealGameSync.msi");

	private static FileReference UgsCmdProject =>
		FileReference.Combine(UgsDir, "UnrealGameSyncCmd", "UnrealGameSyncCmd.csproj");

	/// <inheritdoc/>
	public override BgGraph CreateGraph()
	{
		CommandLineArguments arguments = new(Environment.GetCommandLineArgs());
		Options options = arguments.ApplyTo<Options>(Logger);

		BgAgent ugsAgent = new(name: "UnrealGameSync Agent", type: "Win64");

		BgNode buildUgsNode = ugsAgent.AddNode(
			name: "Build UnrealGameSync",
			func: () => BuildUgsAsync(options.SignBinaries)
		);

		BgNode testSharedNode = ugsAgent.AddNode(
			name: "Test UnrealGameSyncShared",
			func: TestSharedAsync
		);

		BgNode installerNode = ugsAgent.AddNode(
			name: "Build UnrealGameSync Installer",
			func: () => BuildInstallerAsync(options.SignBinaries)
		).Requires(buildUgsNode);

		BgNode publishInstallerNode = ugsAgent.AddNode(
			name: "Publish UnrealGameSync Installer Horde",
			func: () => PublishInstallerAsync(options.HordeSettings)
		).Requires(installerNode);

		BgNode zipNode = ugsAgent.AddNode(
			name: "Build UnrealGameSync Zip",
			func: () => BuildZipAsync(options.IncludeInstaller)
		).Requires(buildUgsNode);

		if (options.IncludeInstaller)
		{
			zipNode = zipNode.Requires(installerNode);
		}

		BgNode publishUnstableNode = ugsAgent.AddNode(
			name: "Publish Unstable",
			func: () => SubmitClientAsync(
				"UnstableRelease",
				options.SubmitToStream,
				options.SubmitToBranch
			)
		).Requires(buildUgsNode);

		BgNode publishUnstableZipNode = ugsAgent.AddNode(
			name: "Publish Unstable Zip",
			func: () => SubmitZipAsync(
				"UnstableRelease",
				options.SubmitToStream,
				options.SubmitToBranch
			)
		).Requires(zipNode);

		BgNode publishLiveNode = ugsAgent.AddNode(
			name: "Publish Live",
			func: () => SubmitClientAsync(
				"Release",
				options.SubmitToStream,
				options.SubmitToBranch
			)
		).Requires(buildUgsNode);

		BgNode publishLiveZipNode = ugsAgent.AddNode(
			name: "Publish Live Zip",
			func: () => SubmitZipAsync(
				"Release",
				options.SubmitToStream,
				options.SubmitToBranch
			)
		).Requires(zipNode);

		BgNode publishLiveHordeNode = ugsAgent.AddNode(
			name: "Publish Live Horde",
			func: () => PublishClientAsync(options.HordeSettings)
		).Requires(zipNode);

		BgNode buildLinuxNode = ugsAgent.AddNode(
			name: "Build UnrealGameSyncCmd Linux",
			func: () => BuildCommandLineAsync(
				"Linux",
				"linux-x64",
				"ugs-linux.zip"
			)
		);

		BgNode publishLinuxNode = ugsAgent.AddNode(
			name: "Publish UnrealGameSyncCmd Linux",
			func: () => PublishLinuxAsync(options.HordeSettings)
		).Requires(buildLinuxNode);

		BgAgent macAgent = new(name: "UnrealGameSync Mac Agent", type: "Mac");

		BgNode buildMacX64Node = macAgent.AddNode(
			name: "Build UnrealGameSyncCmd Mac-X64",
			func: () => BuildCommandLineAsync("Mac-X64", "osx-x64", "ugs-mac-x64.zip")
		);

		BgNode buildMacArm64Node = macAgent.AddNode(
			name: "Build UnrealGameSyncCmd Mac-Arm64",
			func: () => BuildCommandLineAsync("Mac-Arm64", "osx-arm64", "ugs-mac-arm64.zip")
		);

		BgNode publishMacNode = macAgent.AddNode(
			name: "Publish UnrealGameSyncCmd Mac",
			func: () => PublishMacAsync(options.HordeSettingsMac)
		).Requires(buildMacX64Node, buildMacArm64Node);

		List<BgNode> allNodes =
		[
			buildUgsNode,
			testSharedNode,
			installerNode,
			publishInstallerNode,
			zipNode,
			publishUnstableNode,
			publishUnstableZipNode,
			publishLiveNode,
			publishLiveZipNode,
			publishLiveHordeNode,
			buildLinuxNode,
			publishLinuxNode,
			buildMacX64Node,
			buildMacArm64Node,
			publishMacNode,
		];

		List<BgAggregate> aggregates =
		[
			new BgAggregate("Publish Unstable With Zip", [publishUnstableNode, publishUnstableZipNode]),
			new BgAggregate("Publish Live With Zip", [publishLiveNode, publishLiveZipNode]),
			new BgAggregate("Build And Test UnrealGameSync", [buildUgsNode, testSharedNode]),
		];

		return new BgGraph(allNodes, aggregates);
	}

	private static Task<FileSet> BuildUgsAsync(bool signBinaries)
	{
		if (DirectoryReference.Exists(UgsOutputDir))
		{
			DirectoryReference.Delete(UgsOutputDir, recursive: true);
		}

		FileReference ugsProject = FileReference.Combine(UgsDir, "UnrealGameSync", "UnrealGameSync.csproj");
		string informationalVersion = GetInformationalVersion();
		List<string> versionArguments = GetVersionArguments(informationalVersion);

		// Publish to the same directory in this order so the Windows client is the final distribution.
		List<(FileReference Project, string Configuration, string Runtime, bool SelfContained)> builds =
		[
			(UgsCmdProject, "Release", "osx-x64", false),
			(UgsCmdProject, "Release", "linux-x64", false),
			(UgsCmdProject, "Release", "win-x64", true),
			(ugsProject, "ReleaseAutoUpdate", "win-x64", true),
		];

		foreach ((FileReference project, string configuration, string runtime, bool selfContained) in builds)
		{
			List<string> arguments = GetPublishArguments(
				project,
				UgsOutputDir,
				configuration,
				runtime,
				selfContained,
				versionArguments
			);
			DotNetCommand.Run(CommandLineArguments.Join(arguments), workingDirectory: Unreal.RootDirectory);
		}

		FileSet files = FileSet.FromDirectory(UgsOutputDir);
		if (CommandUtils.IsBuildMachine && signBinaries)
		{
			CodeSign.SignMultipleFilesIfEXEOrDLL([.. files]);
		}
		
		return Task.FromResult(files);
	}

	private static Task TestSharedAsync()
	{
		FileReference project = FileReference.Combine(
			UgsDir,
			"UnrealGameSyncShared.Tests",
			"UnrealGameSyncShared.Tests.csproj"
		);
		
		List<string> arguments =
		[
			"test",
			project.FullName,
			"-c",
			"Release",
			"--nologo",
			"--logger:trx",
			"--logger:console;verbosity=normal",
		];
		
		DotNetCommand.Run(CommandLineArguments.Join(arguments), workingDirectory: Unreal.RootDirectory);
		
		return Task.CompletedTask;
	}

	private static Task<FileSet> BuildInstallerAsync(bool signBinaries)
	{
		DirectoryReference wixDir = DirectoryReference.Combine(
			Unreal.RootDirectory,
			"Engine",
			"Source",
			"ThirdParty",
			"WiX",
			"3.8"
		);
		FileReference wixExtension = FileReference.Combine(wixDir, "WixUtilExtension.dll");

		List<string> heatArguments =
		[
			"dir",
			UgsOutputDir.FullName,
			"-cg",
			"UGSLauncher_Project",
			"-dr",
			"INSTALLFOLDER",
			"-scom",
			"-sreg",
			"-srd",
			"-var",
			"var.BasePath",
			"-gg",
			"-sfrag",
			"-out",
			"obj/Release/UGSLauncher.wxs",
		];

		List<string> candleArguments =
		[
			$"-dBasePath={UgsOutputDir}",
			"-out",
			@"obj\Release\",
			"-dConfiguration=Release",
			"-dPlatform=x64",
			"-arch",
			"x86",
			"-ext",
			wixExtension.FullName,
			"Product.wxs",
			"obj/Release/UGSLauncher.wxs",
		];

		List<string> lightArguments =
		[
			"-out",
			"bin/Release/UnrealGameSync.msi",
			"-pdbout",
			"bin/Release/UnrealGameSync.wixpdb",
			"-cultures:null",
			"-ext",
			wixExtension.FullName,
			"-sice:ICE69",
			@"obj\Release\Product.wixobj",
			@"obj\Release\UGSLauncher.wixobj",
		];

		List<(string Executable, List<string> Arguments)> commands =
		[
			("heat.exe", heatArguments),
			("candle.exe", candleArguments),
			("light.exe", lightArguments),
		];

		foreach ((string executable, List<string> arguments) in commands)
		{
			IProcessResult result = CommandUtils.Run(
				FileReference.Combine(wixDir, executable).FullName,
				CommandLineArguments.Join(arguments),
				WorkingDir: InstallerDir.FullName
			);
			
			if (result.ExitCode != 0)
			{
				throw new AutomationException(
					"{0} terminated with an exit code indicating an error ({1})",
					executable,
					result.ExitCode
				);
			}
		}

		CommandUtils.ThreadedCopyFiles([InstallerFile], [PublishedInstallerFile]);

		if (CommandUtils.IsBuildMachine && signBinaries)
		{
			CodeSign.SignMultipleFilesIfEXEOrDLL([PublishedInstallerFile]);
		}

		// Preserve both copies: the regular distribution uses the original MSI; Horde uses the signed copy.
		return Task.FromResult(FileSet.FromFiles(Unreal.RootDirectory, [InstallerFile, PublishedInstallerFile]));
	}

	private static Task<FileSet> BuildZipAsync(bool includeInstaller)
	{
		if (includeInstaller)
		{
			CommandUtils.ThreadedCopyFiles(
				[InstallerFile],
				[FileReference.Combine(UgsOutputDir, "UnrealGameSync.msi")]
			);
		}

		FileReference zipFile = FileReference.Combine(UgsZipOutputDir, "Ugs.zip");
		List<FileReference> files = DirectoryReference.EnumerateFiles(
			UgsOutputDir,
			"*",
			SearchOption.AllDirectories
		).ToList();

		Logger.LogInformation("Adding {NumFiles} files to {ZipFile}...", files.Count, zipFile);
		CommandUtils.ZipFiles(zipFile, UgsOutputDir, files);

		return Task.FromResult(FileSet.FromFile(Unreal.RootDirectory, zipFile));
	}

	private static Task<FileSet> BuildCommandLineAsync(string outputSubdir, string runtime, string zipName)
	{
		DirectoryReference outputDir = DirectoryReference.Combine(UgsCmdOutputDir, outputSubdir);
		if (DirectoryReference.Exists(outputDir))
		{
			DirectoryReference.Delete(outputDir, recursive: true);
		}

		string informationalVersion = GetInformationalVersion();
		List<string> arguments = GetPublishArguments(
			UgsCmdProject,
			outputDir,
			"Release",
			runtime,
			true,
			GetVersionArguments(informationalVersion)
		);
		
		DotNetCommand.Run(CommandLineArguments.Join(arguments), workingDirectory: Unreal.RootDirectory);

		FileReference manifestFile = FileReference.Combine(outputDir, "Toolbox.json");
		FileReference.WriteAllText(manifestFile, GetToolboxManifestForRuntime(FileReference.ReadAllText(manifestFile), runtime));

		bool isMac = runtime.StartsWith("osx-", StringComparison.Ordinal);
		if (isMac)
		{
			// Mac signing does not depend on SignBinaries or IsBuildMachine.
			CodeSign.SignMacFileOrFolder(FileReference.Combine(outputDir, "ugs").FullName);
		}

		FileReference zipFile = FileReference.Combine(UgsCmdOutputDir, zipName);
		List<FileReference> files = DirectoryReference.EnumerateFiles(
			outputDir,
			"*",
			SearchOption.AllDirectories
		).ToList();
		
		HashSet<FileReference> executableFiles = BgTaskImpl.ResolveFilespec(
			outputDir,
			isMac ? "ugs;*.dylib;*.sh" : "ugs;*.so;*.sh",
			new Dictionary<string, HashSet<FileReference>>()
		);

		Logger.LogInformation("Adding {NumFiles} files to {ZipFile}...", files.Count, zipFile);
		CommandUtils.ZipFiles(zipFile, outputDir, files, executableFiles);

		return Task.FromResult(FileSet.FromFile(Unreal.RootDirectory, zipFile));
	}

	/// <summary>
	/// Points the shared Toolbox.json at the extensionless ugs apphost that non-Windows publishes produce.
	/// </summary>
	internal static string GetToolboxManifestForRuntime(string manifest, string runtime)
	{
		if (runtime.StartsWith("win-", StringComparison.Ordinal))
		{
			return manifest;
		}
		return manifest.Replace("\"ugs.exe\"", "\"ugs\"", StringComparison.Ordinal);
	}

	private static Task SubmitClientAsync(
		string channel,
		string submitToStream,
		string submitToBranch
	)
	{
		List<FileReference> files = CommandUtils.ResolveFilespec(
			Unreal.RootDirectory,
			$"{UgsOutputDir}/...",
			null
		).ToList();

		CommandUtils.SubmitFiles(
			files,
			$"Updating UGS from CL {GetChange()}",
			workspace: "Temp",
			rootDir: UgsOutputDir,
			stream: submitToStream,
			branch: string.IsNullOrEmpty(submitToBranch) ? "" : $"{submitToBranch}/{channel}"
		);

		return Task.CompletedTask;
	}

	private static Task<FileSet> SubmitZipAsync(
		string channel,
		string submitToStream,
		string submitToBranch
	)
	{
		FileReference zipFile = FileReference.Combine(UgsZipOutputDir, $"{channel}.zip");
		
		CommandUtils.ThreadedCopyFiles([FileReference.Combine(UgsZipOutputDir, "Ugs.zip")], [zipFile]);

		CommandUtils.SubmitFiles(
			[zipFile],
			$"Updating UGS from CL {GetChange()} (Zip)",
			workspace: "Temp",
			rootDir: UgsZipOutputDir,
			stream: submitToStream,
			branch: submitToBranch
		);

		return Task.FromResult(FileSet.FromFile(Unreal.RootDirectory, zipFile));
	}

	private static Task PublishClientAsync(FileReference? settings)
	{
		FileReference zipFile = FileReference.Combine(UgsZipOutputDir, "Ugs.zip");
		return DeployToolAsync("ugs-win", zipFile, settings);
	}

	private static async Task<FileSet> PublishInstallerAsync(FileReference? settings)
	{
		if (settings == null)
		{
			throw new AutomationException("Missing -HordeSettings=... argument");
		}
		FileReference zipFile = FileReference.Combine(UgsZipOutputDir, "UgsInstaller.zip");

		Logger.LogInformation("Adding 1 files to {ZipFile}...", zipFile);
		CommandUtils.ZipFiles(zipFile, InstallerPublishDir, [PublishedInstallerFile]);

		FileSet files = FileSet.FromFile(Unreal.RootDirectory, zipFile);

		await DeployToolAsync("ugs", zipFile, settings);
		return files;
	}

	private static Task PublishLinuxAsync(FileReference? settings)
	{
		FileReference zipFile = FileReference.Combine(UgsCmdOutputDir, "ugs-linux.zip");
		return DeployToolAsync("ugs-linux", zipFile, settings);
	}

	private static async Task PublishMacAsync(FileReference? settings)
	{
		if (settings == null)
		{
			throw new AutomationException("Missing -HordeSettingsMac=... argument");
		}
		
		await DeployToolAsync("ugs-mac", FileReference.Combine(UgsCmdOutputDir, "ugs-mac-x64.zip"), settings);
		await DeployToolAsync("ugs-mac-arm64", FileReference.Combine(UgsCmdOutputDir, "ugs-mac-arm64.zip"), settings);
	}

	private static async Task DeployToolAsync(string id, FileReference archive, FileReference? settings)
	{
		if (settings == null)
		{
			throw new AutomationException("Missing -HordeSettings=... argument");
		}
		string informationalVersion = GetInformationalVersion();
		await CommandUtils.DeployToolAsync(new ToolId(id), informationalVersion, file: archive, settingsFile: settings);
	}

	private static int GetChange()
	{
		return CommandUtils.P4Enabled ? CommandUtils.P4Env.Changelist
			: CommandUtils.TryGetLoreChangelist(out int mirroredChangelist) ? mirroredChangelist
			: (Int32.TryParse(Environment.GetEnvironmentVariable(EnvVarNames.Changelist), out int change) ? change : 0);
	}

	internal static string GetInformationalVersion()
	{
		string? branch = CommandUtils.P4Enabled || CommandUtils.LoreEnabled
			? CommandUtils.CurrentDepotBranch
			: Environment.GetEnvironmentVariable(EnvVarNames.BuildRootP4);
		
		string escapedBranch = string.IsNullOrEmpty(branch) ? "Unknown" : CommandUtils.EscapePath(branch);
		string version = $"{escapedBranch}-CL-{GetChange()}";
		int? preflightChange = HordeEnvVars.PreflightChange;
		
		return preflightChange.HasValue ? $"{version}-PF-{preflightChange.Value}" : version;
	}

	private static List<string> GetVersionArguments(string informationalVersion)
	{
		FileReference versionFile = BuildVersion.GetDefaultFileName();
		if (!BuildVersion.TryRead(versionFile, out BuildVersion? version))
		{
			throw new AutomationException("Unable to read engine version from {0}", versionFile);
		}
		return
		[
			$"/p:Version={version.MajorVersion}.{version.MinorVersion}.{version.PatchVersion}.0",
			$"/p:InformationalVersion={informationalVersion}",
		];
	}

	internal static List<string> GetPublishArguments(
		FileReference project,
		DirectoryReference outputDir,
		string configuration,
		string runtime,
		bool selfContained,
		IEnumerable<string> versionArguments
	)
	{
		return
		[
			"publish",
			project.FullName,
			$"--output={outputDir}",
			selfContained ? "--self-contained" : "--no-self-contained",
			"-c",
			configuration,
			"-r",
			runtime,
			// The SDK only optimizes a configuration named Release, and the property also reaches every referenced project, so the
			// ReleaseAutoUpdate client and the libraries it shares with the command-line tool are optimized too.
			"/p:Optimize=true",
			.. versionArguments,
		];
	}
}
