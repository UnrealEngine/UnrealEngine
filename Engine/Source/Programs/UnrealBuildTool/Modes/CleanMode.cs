// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;
using UnrealBuildBase;
using UnrealBuildBase.DirectoryScanning;
using static UnrealBuildTool.DataDrivenPlatformInfo;

namespace UnrealBuildTool
{
	/// <summary>
	/// Cleans build products and intermediates for the target. This deletes files which are named consistently with the target being built
	/// (e.g. UnrealEditor-Foo-Win64-Debug.dll) rather than an actual record of previous build products. It also deletes the saved
	/// directory scans that find the rules files and plugins.
	/// </summary>
	internal sealed class CleanMode : IToolMode<CleanMode>
	{
		public static string Name => "Clean";
		public static ToolModeOptions Options => ToolModeOptions.XmlConfig | ToolModeOptions.BuildPlatforms | ToolModeOptions.SingleInstance;

#pragma warning disable IDE0044 // Make field readonly - these private static fields are set by command-line parsing.
		/// <summary>
		/// Whether to avoid cleaning targets
		/// </summary>
		[CommandLine("-SkipRulesCompile")]
		bool _skipRulesCompile = false;
#pragma warning restore IDE0044

		/// <summary>
		/// Skip pre build targets; just do the main target.
		/// </summary>
		[CommandLine("-SkipPreBuildTargets")]
		public bool SkipPreBuildTargets = false;

		/// <summary>
		/// If true, also deletes the generated code directories.
		/// </summary>
		[CommandLine("-CleanGenerated")]
		public bool CleanGenerated { get; set; } = false;

		/// <summary>
		/// If true, lists entries to be cleaned but does not clean them.
		/// </summary>
		[CommandLine("-DryRun")]
		public bool DryRun { get; set; } = false;

		/// <summary>
		/// Main entry point
		/// </summary>
		/// <param name="arguments">Command-line arguments</param>
		/// <returns>One of the values of ECompilationResult</returns>
		/// <param name="logger"></param>
		public Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			arguments.ApplyTo(this);

			// Create the build configuration object, and read the settings
			BuildConfiguration buildConfiguration = new();
			XmlConfig.ApplyTo(buildConfiguration);
			arguments.ApplyTo(buildConfiguration);

			// Parse all the targets being built
			List<TargetDescriptor> targetDescriptors = TargetDescriptor.ParseCommandLine(arguments, buildConfiguration, logger);

			Clean(targetDescriptors, buildConfiguration, logger);

			return Task.FromResult(0);
		}

		public void Clean(List<TargetDescriptor> targetDescriptors, BuildConfiguration buildConfiguration, ILogger logger)
		{
			using TelemetrySpan scope = UbtTracer.StartActiveSpan("CleanMode.Clean()");

			if (targetDescriptors.Count == 0)
			{
				throw new BuildException("No targets specified to clean");
			}

			// Print out warning in Xcode to stop user from trying to make build folder deletable
			if (Environment.GetEnvironmentVariable("UE_BUILD_FROM_XCODE") == "1" && Unreal.IsEngineInstalled())
			{
				logger.LogInformation("~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~");
				logger.LogInformation("NOTICE: Please disregard the Xcode prepare clean failed message, we do NOT want Engine/Binaries/Mac to be deletable.");
				logger.LogInformation("NOTICE: Cleaning UnrealEditor.app will cause UE fail to launch, you will then need to repair it from Epic Games Launcher.");
				logger.LogInformation("~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~");
			}

			// Output the list of targets that we're cleaning
			logger.LogInformation("Cleaning {TargetNames} binaries...", StringUtils.FormatList(targetDescriptors.Select(x => x.Name).Distinct()));

			// First, so that the searches for the paths to clean don't use anything saved before the clean
			DeleteSavedDirectoryScans(logger);

			// Loop through all the targets, and clean them all
			HashSet<FileReference> filesToDelete = [];
			HashSet<DirectoryReference> directoriesToDelete = [];

			List<FileReference> preCleanScripts = [];
			List<FileReference> postCleanScripts = [];
			HashSet<DirectoryReference> makefileDirectories = [];

			using (UbtTracer.StartActiveSpan("Find paths to clean"))
			{
				for (int idx = 0; idx < targetDescriptors.Count; ++idx)
				{
					TargetDescriptor targetDescriptor = targetDescriptors[idx];

					// Create the rules assembly
					RulesAssembly rulesAssembly = RulesCompiler.CreateTargetRulesAssembly(targetDescriptor.ProjectFile, targetDescriptor.Name, _skipRulesCompile, buildConfiguration.ForceRulesCompile, buildConfiguration.UsePrecompiled, targetDescriptor.ForeignPlugin, targetDescriptor.BuildPluginAsLocal, logger);

					// Create the rules object
					ReadOnlyTargetRules target = new(rulesAssembly.CreateTargetRules(targetDescriptor.Name, targetDescriptor.Platform, targetDescriptor.Configuration, targetDescriptor.Architectures, targetDescriptor.ProjectFile, targetDescriptor.AdditionalArguments, logger, targetDescriptor.IsTestsTarget));

					// Get the intermediate environment for this target
					UnrealIntermediateEnvironment intermediateEnvironment = targetDescriptor.IntermediateEnvironment != UnrealIntermediateEnvironment.Default ? targetDescriptor.IntermediateEnvironment : target.IntermediateEnvironment;

					if (!SkipPreBuildTargets && target.PreBuildTargets.Count > 0)
					{
						foreach (TargetInfo preBuildTarget in target.PreBuildTargets)
						{
							TargetDescriptor newTarget = TargetDescriptor.FromTargetInfo(preBuildTarget);
							if (!targetDescriptors.Contains(newTarget))
							{
								targetDescriptors.Add(newTarget);
							}
						}
					}

					RestrictedFolder[] restrictedFolders =
					[
						RestrictedFolder.EpicInternal,
						RestrictedFolder.CarefullyRedist,
						RestrictedFolder.LimitedAccess,
						RestrictedFolder.NotForLicensees,
						RestrictedFolder.NoRedist,
					];

					// Find the base folders that can contain binaries
					HashSet<DirectoryReference> baseDirs = [Unreal.EngineDirectory];

					foreach (RestrictedFolder folder in restrictedFolders)
					{
						baseDirs.Add(DirectoryReference.Combine(Unreal.EngineDirectory, "Restricted", folder.ToString()));
					}

					foreach (string platform in GetAllPlatformInfos().Keys)
					{
						baseDirs.Add(DirectoryReference.Combine(Unreal.EngineDirectory, "Platforms", platform));
					}

					foreach (FileReference plugin in PluginsBase.EnumeratePlugins(target.ProjectFile))
					{
						baseDirs.Add(plugin.Directory);
					}

					if (target.ProjectFile != null)
					{
						baseDirs.Add(target.ProjectFile.Directory);
					}

					// If we're running a precompiled build, remove anything under the engine folder
					List<DirectoryReference> readOnlyDirectories = [.. baseDirs.Where(x => rulesAssembly.IsReadOnly(x))];
					baseDirs.ExceptWith(readOnlyDirectories);

					// Get all the names which can prefix build products
					List<string> namePrefixes = [];
					if (target.Type != TargetType.Program)
					{
						namePrefixes.Add(UEBuildTarget.GetAppNameForTargetType(target.Type));
					}
					namePrefixes.Add(target.Name);

					// Module tests targets build into the intermediate folder and binaries of their shared family, such as ModuleTests
					if (target.InnerTestTargetRules?.ModuleTestsFamily is string moduleTestsFamily)
					{
						namePrefixes.Add(moduleTestsFamily);

						// One in its own build environment writes everything to its project, so the family's binaries elsewhere, in the engine above all, belong to other targets
						if (target.BuildEnvironment == TargetBuildEnvironment.Unique && target.ProjectFile != null)
						{
							DirectoryReference projectDirectory = target.ProjectFile.Directory;
							baseDirs.RemoveWhere(x => !x.IsUnderDirectory(projectDirectory));
						}
					}

					// Get the suffixes for this configuration
					List<string> nameSuffixes = [];
					if (target.Configuration == target.UndecoratedConfiguration)
					{
						nameSuffixes.Add("");
					}
					nameSuffixes.Add(String.Format("-{0}-{1}", target.Platform.ToString(), target.Configuration.ToString()));
					if (UnrealArchitectureConfig.ForPlatform(target.Platform).RequiresArchitectureFilenames(target.Architectures))
					{
						nameSuffixes.AddRange(nameSuffixes.ToArray().Select(x => x + target.Architecture.ToString()));
					}

					// Add all the makefiles and caches to be deleted
					FileReference makefileLocation = TargetMakefile.GetLocation(target.ProjectFile, target.Name, target.Platform, target.Architectures, target.Configuration, intermediateEnvironment);
					filesToDelete.Add(makefileLocation);
					filesToDelete.UnionWith(SourceFileMetadataCache.GetFilesToClean(target.ProjectFile));
					makefileDirectories.Add(makefileLocation.Directory);

					// Find any clean scripts the last build wrote next to the makefile
					string scriptExtension = (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64) ? ".bat" : ".sh";
					FileReference preCleanScript = FileReference.Combine(makefileLocation.Directory, $"{UEBuildTarget.PreCleanScriptPrefix}{scriptExtension}");
					FileReference postCleanScript = FileReference.Combine(makefileLocation.Directory, $"{UEBuildTarget.PostCleanScriptPrefix}{scriptExtension}");
					if (FileReference.Exists(preCleanScript))
					{
						preCleanScripts.Add(preCleanScript);
					}
					if (FileReference.Exists(postCleanScript))
					{
						postCleanScripts.Add(postCleanScript);
					}

					// External plugins write their intermediates, including their generated code, to the project's Intermediate/External folder
					List<(DirectoryReference baseDir, bool external)> intermediateBaseDirs = [.. baseDirs.Select(x => (x, false))];
					DirectoryReference externalBaseDir = target.ProjectFile?.Directory ?? Unreal.EngineDirectory;
					if (baseDirs.Contains(externalBaseDir))
					{
						intermediateBaseDirs.Add((externalBaseDir, true));
					}

					// Add all the intermediate folders to be deleted
					foreach ((DirectoryReference baseDir, bool external) in intermediateBaseDirs)
					{
						foreach (string namePrefix in namePrefixes)
						{
							string namePrefixWithEnv = UEBuildTarget.GetTargetIntermediateFolderName(namePrefix, intermediateEnvironment);
							if (CleanGenerated)
							{
								// This path generally isn't used
								DirectoryReference generatedCodeDir = DirectoryReference.Combine(baseDir, UEBuildTarget.GetPlatformIntermediateFolder(target.Platform, target.Architectures, external), namePrefixWithEnv, "Inc");
								if (DirectoryReference.Exists(generatedCodeDir))
								{
									directoriesToDelete.Add(generatedCodeDir);
								}

								// This will cause a rebuild for unity, nonunity and iwyu targets since they share this folder.
								generatedCodeDir = DirectoryReference.Combine(baseDir, UEBuildTarget.GetPlatformIntermediateFolder(target.Platform, null, external), namePrefix, "Inc");
								if (DirectoryReference.Exists(generatedCodeDir))
								{
									directoriesToDelete.Add(generatedCodeDir);
								}
							}

							DirectoryReference intermediateDir = DirectoryReference.Combine(baseDir, UEBuildTarget.GetPlatformIntermediateFolder(target.Platform, target.Architectures, external), namePrefixWithEnv, target.Configuration.ToString());
							if (DirectoryReference.Exists(intermediateDir))
							{
								directoriesToDelete.Add(intermediateDir);
							}
						}
					}

					// List of additional files and directories to clean, specified by the target platform
					List<FileReference> additionalFilesToDelete = [];
					List<DirectoryReference> additionalDirectoriesToDelete = [];

					// Add all the build products from this target
					string[] namePrefixesArray = [.. namePrefixes.Distinct()];
					string[] nameSuffixesArray = [.. nameSuffixes.Distinct()];
					foreach (DirectoryReference baseDir in baseDirs)
					{
						DirectoryReference binariesDir = DirectoryReference.Combine(baseDir, "Binaries", target.Platform.ToString());
						if (DirectoryReference.Exists(binariesDir))
						{
							UEBuildPlatform.GetBuildPlatform(target.Platform).FindBuildProductsToClean(binariesDir, namePrefixesArray, nameSuffixesArray, additionalFilesToDelete, additionalDirectoriesToDelete);
						}
					}

					// Get all the additional intermediate folders created by this platform
					UEBuildPlatform.GetBuildPlatform(target.Platform).FindAdditionalBuildProductsToClean(target, additionalFilesToDelete, additionalDirectoriesToDelete);

					// Add the platform's files and directories to the main list
					filesToDelete.UnionWith(additionalFilesToDelete);
					directoriesToDelete.UnionWith(additionalDirectoriesToDelete);
				}
			}

			RunCleanScript(preCleanScripts, DryRun, logger);

			// Defer deleting the makefile directories until the post-clean scripts have run, since the scripts live there
			if (!DryRun)
			{
				directoriesToDelete.ExceptWith(makefileDirectories);
			}

			// Ensure no overlap between directories
			using (UbtTracer.StartActiveSpan("Ensure no directory overlap"))
			{
				HashSet<DirectoryReference> subdirectoriesToDelete = new(directoriesToDelete.Count);
				foreach (DirectoryReference directory in directoriesToDelete)
				{
					// Is this directory a subdirectory of some other directory that is being deleted?
					for (DirectoryReference? directoryWalker = directory.ParentDirectory; directoryWalker != null; directoryWalker = directoryWalker.ParentDirectory)
					{
						if (directoriesToDelete.Contains(directoryWalker))
						{
							subdirectoriesToDelete.Add(directory);
							break;
						}
					}
				}
				directoriesToDelete.ExceptWith(subdirectoriesToDelete);
			}

			// Remove any files that are contained within one of the directories
			using (UbtTracer.StartActiveSpan("Ensure no file overlap"))
			{
				filesToDelete.RemoveWhere(file =>
				{
					// Is this file in a subdirectory of some directory that is being deleted?
					for (DirectoryReference? directoryWalker = file.Directory; directoryWalker != null; directoryWalker = directoryWalker.ParentDirectory)
					{
						if (directoriesToDelete.Contains(directoryWalker))
						{
							return true;
						}
					}
					return false;
				});
			}

			LogLevel deleteLogLevel = DryRun ? LogLevel.Information : LogLevel.Debug;

			Task deleteDirectories = Task.Run(() =>
			{
				using TelemetrySpan deleteDirectoriesSpan = UbtTracer.StartActiveSpan($"Delete {directoriesToDelete.Count} directories");
				Parallel.ForEach(directoriesToDelete, directoryToDelete =>
				{
					using TelemetrySpan deleteDirectorySpan = UbtTracer.StartActiveSpan($"Delete directory '{directoryToDelete}'");

					if (DirectoryReference.Exists(directoryToDelete))
					{
						logger.Log(deleteLogLevel, "    Deleting {DirectoryToDelete}...", $"{directoryToDelete}{Path.DirectorySeparatorChar}");

						if (DryRun)
						{
							return;
						}

						try
						{
							FileUtils.ForceDeleteDirectory(directoryToDelete);
						}
						catch (Exception ex)
						{
							throw new BuildException(ex, "Unable to delete {0} ({1})", directoryToDelete, ex.Message.TrimEnd());
						}
					}
				});
			});

			Task deleteFiles = Task.Run(() =>
			{
				using TelemetrySpan timer = UbtTracer.StartActiveSpan($"Delete {filesToDelete.Count} files");
				Parallel.ForEach(filesToDelete, fileToDelete =>
				{
					if (FileReference.Exists(fileToDelete))
					{
						logger.Log(deleteLogLevel, "    Deleting {FileToDelete}...", fileToDelete);

						if (DryRun)
						{
							return;
						}

						try
						{
							FileUtils.ForceDeleteFile(fileToDelete);
						}
						catch (Exception ex)
						{
							throw new BuildException(ex, "Unable to delete {0} ({1})", fileToDelete, ex.Message.TrimEnd());
						}
					}
				});
			});

			deleteDirectories.Wait();
			deleteFiles.Wait();

			RunCleanScript(postCleanScripts, DryRun, logger);

			if (DryRun)
			{
				return;
			}

			// Delete the makefile directories
			foreach (DirectoryReference makefileDirectory in makefileDirectories.Where(DirectoryReference.Exists))
			{
				FileUtils.ForceDeleteDirectory(makefileDirectory);
			}

			// A rebuild goes on to build in this process, and finding the paths to clean cached info for files that are now deleted
			DirectoryItem.ResetAllCachedInfo_SLOW();

			// Also clean all the remote targets
			for (int idx = 0; idx < targetDescriptors.Count; idx++)
			{
				TargetDescriptor targetDescriptor = targetDescriptors[idx];
				if (RemoteMac.HandlesTargetPlatform(targetDescriptor.Platform))
				{
					RemoteMac remoteMac = new(targetDescriptor.ProjectFile, logger);
					remoteMac.Clean(targetDescriptor, logger);
				}
			}

			// Again, since the searches above saved what they found, and the clean should leave nothing saved
			DeleteSavedDirectoryScans(logger);
		}

		/// <summary>
		/// Runs the given clean scripts in the host platform's shell. On a dry run, lists the commands each script would run instead.
		/// </summary>
		private static void RunCleanScript(List<FileReference> scripts, bool dryRun, ILogger logger)
		{
			if (dryRun)
			{
				foreach (FileReference script in scripts)
				{
					logger.LogInformation("    Running {Script}:", script);
					foreach (string command in File.ReadAllLines(script.FullName))
					{
						logger.LogInformation("        {Command}", command);
					}
				}
				return;
			}

			Utils.ExecuteCustomBuildSteps([.. scripts], logger);
		}

		/// <summary>
		/// Deletes the saved directory scans, so that later searches for plugins and rules files run in full. On a dry run,
		/// lists their directory instead.
		/// </summary>
		/// <param name="logger">Logger for output</param>
		/// <exception cref="BuildException">The saved scans couldn't be deleted</exception>
		private void DeleteSavedDirectoryScans(ILogger logger)
		{
			logger.Log(DryRun ? LogLevel.Information : LogLevel.Debug, "    Deleting {DirectoryToDelete}...", $"{DirectoryScanner.DefaultCacheDirectory}{Path.DirectorySeparatorChar}");
			if (!DryRun)
			{
				try
				{
					DirectoryScanner.DeleteSavedScans();
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
					throw new BuildException(ex, "Unable to delete {0} ({1})", DirectoryScanner.DefaultCacheDirectory, ex.Message.TrimEnd());
				}
			}
		}
	}
}

