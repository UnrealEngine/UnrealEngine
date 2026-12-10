// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildTool.GDK;

namespace UnrealBuildTool
{
	class MSGamingToolChain : VCToolChain
	{
		protected virtual bool SupportsContentOnlyProjects => false; // there is no content-only project support for Win64+GDK because it requires bespoke target.cs files

		public MSGamingToolChain(ReadOnlyTargetRules target, ILogger logger)
			: base(target, logger)
		{
		}

		public override void GetVersionInfo(List<string> lines)
		{
			base.GetVersionInfo(lines);

			string? gdkEdition = GDKExports.GetSDKVersion();
			if (gdkEdition != null)
			{
				string currentGDKDir = GDKExports.GetCurrentGSDKDir();
				lines.Add($"Using GDK version {gdkEdition} ({currentGDKDir}).");
			}
			else
			{
				lines.Add("GameDKCoreLatest or GameDKLatest environment variable not found - is the GDK installed?");
			}
		}

		protected override void AppendLinkArguments(LinkEnvironment linkEnvironment, List<string> arguments)
		{
			base.AppendLinkArguments(linkEnvironment, arguments);

			// do not strip the PDB path from the executable if we want to debug it (otherwise it can't find the symbols when attempting to debug an installed package build)
			if (linkEnvironment.CreateDebugInfo && linkEnvironment.Configuration != CppConfiguration.Shipping)
			{
				arguments.Remove("/PDBALTPATH:%_PDB%");
			}
		}

		public override void FinalizeOutput(ReadOnlyTargetRules target, TargetMakefileBuilder makefileBuilder, DirectoryReference exeDir)
		{
			base.FinalizeOutput(target, makefileBuilder, exeDir);

			// Look up the project
			FileReference? projectFile = target.ProjectFile;
			if (SupportsContentOnlyProjects)
			{
				projectFile = GDKContentOnlyProjectSupport.GetProjectFileFromTarget(target, Logger) ?? projectFile;
			}

			// Create a placeholder MicrosoftGame.config to be used during F5 debugging, and for Program targets. It does not reference executables because it could be shared between several configurations.
			// This allows the game to run while using assets from the Saved/Cooked folder, without needing -basedir= to point to a Staged build
			if ((Environment.CommandLine.Contains("-frommsbuild", StringComparison.OrdinalIgnoreCase) && projectFile != null) || target.Type == TargetType.Program)
			{
				DirectoryReference executableDirectory = makefileBuilder.Makefile.ExecutableFile.Directory;
				Action genAction = GDKGameConfigGeneratorMode.CreateAction(makefileBuilder, target.Platform, executableDirectory, target.Name, projectFile, customConfig:target.CustomConfig);
				genAction.CommandDescription = "Generate MicrosoftGame.config";
				genAction.CanExecuteInUBA = false; // TODO: Fails with some missing file, revisit
			}
		}

		protected override void ModifyFinalLinkArguments(LinkEnvironment linkEnvironment, List<string> arguments, bool buildImportLibraryOnly)
		{
			base.ModifyFinalLinkArguments(linkEnvironment, arguments, buildImportLibraryOnly);

			// optionally audit the GDK editions of any libs we link to
			GDKEditionAudit.VerifyLinkEnvironment(EnvVars, linkEnvironment, buildImportLibraryOnly, Logger);
		}

		public override void PrepareRuntimeDependencies(List<RuntimeDependency> runtimeDependencies, Dictionary<FileReference, FileReference> targetFileToSourceFile, DirectoryReference exeDir)
		{
			base.PrepareRuntimeDependencies(runtimeDependencies, targetFileToSourceFile, exeDir);

			// optionally audit the GDK editions of any libs we depend on
			GDKEditionAudit.VerifyRuntimeDependencies(EnvVars, Target.Platform, targetFileToSourceFile.Values.Distinct(), Logger);
		}

		public override void SetUpGlobalEnvironment(ReadOnlyTargetRules target, CppCompileEnvironment globalCompileEnvironment, LinkEnvironment globalLinkEnvironment)
		{
			base.SetUpGlobalEnvironment(target, globalCompileEnvironment, globalLinkEnvironment);

			DirectoryReference? platformGDK = GDKExports.GetCurrentGSDKDirectory();
			if (platformGDK != null)
			{
				globalCompileEnvironment.RootPaths.AddFolderName(CppRootPathFolder.PlatformSDK, $"{target.Platform}SDK");
				globalLinkEnvironment.RootPaths.AddFolderName(CppRootPathFolder.PlatformSDK, $"{target.Platform}SDK");
				globalCompileEnvironment.RootPaths[CppRootPathFolder.PlatformSDK] = platformGDK;
				globalLinkEnvironment.RootPaths[CppRootPathFolder.PlatformSDK] = platformGDK;

				// the directory name is the GDK edition
				EpicGames.UBA.Utils.RegisterPathHash(platformGDK, platformGDK.GetDirectoryName());
			}
		}
	}
}