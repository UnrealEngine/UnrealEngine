// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Concurrent;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class MacToolChainSettings : AppleToolChainSettings
	{
		public override string GetTargetVersionForTargetType(TargetType Type) => ((ApplePlatformSDK)UEBuildPlatformSDK.GetSDKForPlatform("Mac")!).GetBuildTargetVersion(Type);

		/// <summary>
		/// Which version of the Mac OS X to allow at run time
		/// </summary>
		public static string MinMacBuildVersion(TargetType targetType)
		{
			return ((ApplePlatformSDK)UEBuildPlatformSDK.GetSDKForPlatform("Mac")!).GetBuildTargetVersion(targetType);
		}

		/// <summary>
		/// Minimum version of Mac OS X to actually run on, running on earlier versions will display the system minimum version error dialog and exit.
		/// </summary>
		public static string MinMacDeploymentVersion(TargetType targetType)
		{
			return ((ApplePlatformSDK)UEBuildPlatformSDK.GetSDKForPlatform("Mac")!).GetDeploymentTargetVersion(targetType);
		}

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="bVerbose">Whether to output verbose logging</param>
		/// <param name="logger">Logger for output</param>
		public MacToolChainSettings(bool bVerbose, ILogger logger)
			// passing 0.0 for target version because we have per-target versions when making the Tuple
			: base("MacOSX", null, "macos", "0.0", bVerbose, logger)
		{
		}
	}

	/// <summary>
	/// Mac toolchain wrapper
	/// </summary>
	class MacToolChain : AppleToolChain
	{
		public MacToolChain(ReadOnlyTargetRules? target, ClangToolChainOptions inOptions, ILogger inLogger)
			: base(target, () => new MacToolChainSettings(true, inLogger), inOptions, inLogger)
		{
		}

		/// <summary>
		/// Which compiler\linker frontend to use
		/// </summary>
		private const string MacCompiler = "clang++";

		/// <summary>
		/// Which archiver to use
		/// </summary>
		private const string MacArchiver = "libtool";

		protected override string XnuPlatformDefine => "XNU_PLATFORM_MacOSX";

		protected override ClangToolChainInfo GetToolChainInfo()
		{
			FileReference compilerPath = FileReference.Combine(AppleToolChainSettings.ToolchainDir, MacCompiler);
			FileReference archiverPath = FileReference.Combine(AppleToolChainSettings.ToolchainDir, MacArchiver);
			return new AppleToolChainInfo(UnrealTargetPlatform.Mac, ApplePlatformSDK.DeveloperDir, compilerPath, archiverPath, Logger);
		}

		public static DirectoryReference FindProductDirectory(FileReference? projectFile, DirectoryReference binaryDir, string? nameIfProgram)
		{
			// a project file is always used if there is one
			if (projectFile != null)
			{
				return projectFile.Directory;
			}
			// look to see if this is a program, and hunt down where the Programs directory is
			if (nameIfProgram != null)
			{
				return FindProgramDirectoryFromSource(binaryDir, nameIfProgram, true) ?? Unreal.EngineDirectory;
			}
			return Unreal.EngineDirectory;
		}

		public static DirectoryReference? FindProgramDirectoryFromSource(DirectoryReference startingDir, string programName, bool bCreateIfNotFound)
		{
			DirectoryReference? programFinder = startingDir;
			while (programFinder != null &&
!String.Equals(programFinder.GetDirectoryName(), "Source", StringComparison.OrdinalIgnoreCase) &&
!String.Equals(programFinder.GetDirectoryName(), "Intermediate", StringComparison.OrdinalIgnoreCase) &&
!String.Equals(programFinder.GetDirectoryName(), "Binaries", StringComparison.OrdinalIgnoreCase))
			{
				programFinder = programFinder.ParentDirectory;
			}

			// we are now at Source or similar directory, go up one more, then into Programs, and finally the "project" directory
			if (programFinder != null)
			{
				DirectoryReference programsDir = DirectoryReference.Combine(programFinder, "../Programs");
				// if it doesn't exist, something went wrong, and we can't use this. throw an exception to catch it, for now
				if (!DirectoryReference.Exists(programsDir))
				{
					throw new BuildException($"Unable to find Programs directory for {programName}, when starting in {startingDir}");
				}

				programFinder = DirectoryReference.Combine(programsDir, programName);
				// if it exists, we have a ProductDir we can use for plists, icons, etc
				if (!DirectoryReference.Exists(programFinder))
				{
					if (bCreateIfNotFound)
					{
						DirectoryReference.CreateDirectory(programFinder);
						return programFinder;
					}
				}
				else
				{
					return programFinder;
				}
			}

			return null;
		}

		public override ReadOnlyAppleTargetRules GetAppleTargetRules(ReadOnlyTargetRules InTarget)
		{
			return InTarget.MacPlatform;
		}

		/// <inheritdoc/>
		protected override void GetCompileArguments_WarningsAndErrors(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			base.GetCompileArguments_WarningsAndErrors(CompileEnvironment, Arguments);

			//Arguments.Add("-Wsign-compare"); // fed up of not seeing the signed/unsigned warnings we get on Windows - lets enable them here too.
		}

		/// <inheritdoc/>
		protected override void GetCompileArguments_Debugging(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			base.GetCompileArguments_Debugging(CompileEnvironment, Arguments);

			// TODO: Mac always enables exceptions, is this correct?
			if (!CompileEnvironment.bEnableExceptions)
			{
				Arguments.Remove("-fno-exceptions");
				Arguments.Remove("-DPLATFORM_EXCEPTIONS_DISABLED=1");
			}
			Arguments.Add("-fexceptions");
			Arguments.Add("-DPLATFORM_EXCEPTIONS_DISABLED=0");

			if (CompileEnvironment.bHideSymbolsByDefault)
			{
				// With merge modules we use -exported_symbols_list to control visibility instead.
				// Apple ld64 / ld-prime cannot promote private_extern (hidden) symbols back to default
				// the way GNU ld --version-script can on Linux, so symbols MUST be compiled with default
				// visibility for -exported_symbols_list to keep them exported in the merged dylib.
				if (!bMergeModules)
				{
					Arguments.Add("-fvisibility-ms-compat");
				}
				Arguments.Add("-fvisibility-inlines-hidden");
			}
		}

		/// <inheritdoc/>
		protected override void GetCompileArguments_AdditionalArgs(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			if (!String.IsNullOrWhiteSpace(CompileEnvironment.AdditionalArguments))
			{
				string escapedAdditionalArgs = String.Empty;
				foreach (string additionalArg in CompileEnvironment.AdditionalArguments.Split([' '], StringSplitOptions.RemoveEmptyEntries))
				{
					Match definitionMatch = Regex.Match(additionalArg, "-D\"?(?<Name>.*)=(?<Value>.*)\"?");
					if (definitionMatch.Success)
					{
						escapedAdditionalArgs += String.Format(" -D{0}=\"{1}\"", definitionMatch.Groups["Name"].Value, definitionMatch.Groups["Value"].Value);
					}
					else
					{
						escapedAdditionalArgs += " " + additionalArg;
					}
				}

				if (!String.IsNullOrWhiteSpace(escapedAdditionalArgs))
				{
					Arguments.Add(escapedAdditionalArgs);
				}
			}
		}

		/// <inheritdoc/>
		protected override void GetCompileArguments_Global(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			bool bIsUsingPortableSDK = false;
			GetCompileArguments_Global(CompileEnvironment, Arguments, bIsUsingPortableSDK);
		}

		private void GetCompileArguments_Global(CppCompileEnvironment compileEnvironment, List<string> arguments, bool bIsUsingPortableSDK)
		{
			base.GetCompileArguments_Global(compileEnvironment, arguments);

			CppRootPaths rootPaths = compileEnvironment.RootPaths;

			arguments.Add("-fasm-blocks");

			// Disable FMA contraction on arm builds in order to preserve consistency with x64
			// derived data builds.
			// This is also added to the x64 builds in case someone ever adds -mfma.
			arguments.Add("-ffp-contract=off");

			// Pass through architecture and OS info
			arguments.Add("" + FormatArchitectureArg(compileEnvironment.Architectures));

			// Clang modules depend on SDK paths unavailable on remote workers
			if (bIsUsingPortableSDK)
			{
				AddPortableToolchainIncludePaths(compileEnvironment, arguments);
			}
			else
			{
				arguments.Add($"-isysroot \"{NormalizeCommandLinePath(Settings.GetSDKPath(compileEnvironment.Architecture), rootPaths)}\"");
				
				List<string> frameworksSearchPaths = [];
				foreach (UEBuildFramework framework in compileEnvironment.AdditionalFrameworks)
				{
					FileReference frameworkPath = new(Path.GetFullPath(framework.Name));
					if (!frameworksSearchPaths.Contains(frameworkPath.Directory.FullName))
					{
						arguments.Add($"-F \"{NormalizeCommandLinePath(frameworkPath.Directory, rootPaths)}\"");
						frameworksSearchPaths.Add(frameworkPath.Directory.FullName);
					}
				}
			}
		}

		protected override void GetCompileArguments_PortableToolchain(CppCompileEnvironment CompileEnvironment, List<string> Arguments)
		{
			bool bIsUsingPortableSDK = true;
			GetCompileArguments_Global(CompileEnvironment, Arguments, bIsUsingPortableSDK);
		}

		void AddFrameworkToLinkCommand(LinkEnvironment linkEnvironment, List<string> linkArguments, string frameworkName, string arg = "-framework")
		{
			if (frameworkName.EndsWith(".framework", StringComparison.Ordinal))
			{
				FileReference frameworkPath = new(frameworkName);
				linkArguments.Add($"-F \"{NormalizeCommandLinePath(frameworkPath.Directory, linkEnvironment.RootPaths)}\"");
				frameworkName = Path.GetFileNameWithoutExtension(frameworkName);
			}
			linkArguments.Add($"{arg} \"{frameworkName}\"");
		}

		protected override void GetLinkArguments_Sanitizers(LinkEnvironment linkEnvironment, List<string> arguments)
		{
			base.GetLinkArguments_Sanitizers(linkEnvironment, arguments);

			if (Options.HasFlag(ClangToolChainOptions.EnableAddressSanitizer) ||
				Options.HasFlag(ClangToolChainOptions.EnableThreadSanitizer) ||
				Options.HasFlag(ClangToolChainOptions.EnableUndefinedBehaviorSanitizer) ||
				Options.HasFlag(ClangToolChainOptions.EnableLibFuzzer))
			{
				arguments.Add("-g");
			}
		}

		protected override void GetLinkArguments_Global(LinkEnvironment LinkEnvironment, List<string> Arguments)
		{
			base.GetLinkArguments_Global(LinkEnvironment, Arguments);

			if (LinkEnvironment.bIsBuildingDLL)
			{
				Arguments.Add("-dynamiclib");
			}

			if (LinkEnvironment.Configuration == CppConfiguration.Debug)
			{
				// Apple's Clang is not supposed to run the de-duplication pass when linking in debug configs. Xcode adds this flag automatically, we need it as well, otherwise linking would take very long
				Arguments.Add("-Wl,-no_deduplicate");
			}

			// Needed to make sure install_name_tool will be able to update paths in Mach-O headers
			Arguments.Add("-headerpad_max_install_names");
		}

		public static string LoadEngineDisplayVersion(bool bIgnorePatchVersion = false)
		{
			BuildVersion? version;
			if (BuildVersion.TryRead(BuildVersion.GetDefaultFileName(), out version))
			{
				return $"{version.MajorVersion}.{version.MinorVersion}.{(bIgnorePatchVersion ? 0 : version.PatchVersion)}";
			}
			else
			{
				return "4.0.0";
			}
		}

		private string LoadEngineAPIVersion()
		{
			if (BuildVersion.TryRead(BuildVersion.GetDefaultFileName(), out BuildVersion? version))
			{
				if ((Target?.bPrecompile == true || version.IsPromotedBuild) && version.EffectiveCompatibleChangelist > 0)
				{
					int cl = version.EffectiveCompatibleChangelist;
					return $"{cl / (100 * 100)}.{(cl / 100) % 100}.{cl % 100}";
				}
			}
			return LoadEngineDisplayVersion(true);
		}

		private string GetGameNameFromExecutablePath(string exePath)
		{
			string exeName = Path.GetFileName(exePath);
			string[] exeNameParts = exeName.Split('-');
			string gameName = exeNameParts[0];

			if (gameName == "EpicGamesBootstrapLauncher")
			{
				gameName = "EpicGamesLauncher";
			}
			else if (gameName == "UE" && ProjectFile != null)
			{
				gameName = ProjectFile.GetFileNameWithoutAnyExtensions();
			}

			return gameName;
		}

		private void AddLibraryPathToRPaths(string library, string exeAbsolutePath, ref List<string> rpaths, List<string> linkArguments, bool bIsBuildingAppBundle, ILogger logger)
		{
			string libraryFullPath = Path.GetFullPath(library);
			string libraryDir = Path.GetDirectoryName(libraryFullPath)!;
			string exeDir = Path.GetDirectoryName(exeAbsolutePath)!;

			// Only dylibs and frameworks, and only those that are outside of Engine/Binaries/Mac and Engine/Source/ThirdParty, and outside of the folder where the executable is need an additional RPATH entry
			if ((library.EndsWith("dylib", StringComparison.Ordinal) || library.EndsWith(".framework", StringComparison.Ordinal))
				&& !libraryFullPath.Contains("/Engine/Source/ThirdParty/", StringComparison.Ordinal) && libraryDir != exeDir && !rpaths.Contains(libraryDir))
			{
				// macOS gatekeeper erroneously complains about not seeing the CEF3 framework in the codesigned Launcher because it's only present in one of the folders specified in RPATHs.
				// To work around this we will only add a single RPATH entry for it, for the framework stored in .app/Contents/UE/ subfolder of the packaged app bundle
				bool bCanUseMultipleRPATHs = !exeAbsolutePath.Contains("EpicGamesLauncher-Mac-Shipping", StringComparison.Ordinal) || !library.Contains("CEF3", StringComparison.Ordinal);

				// First, add a path relative to the executable.
				string finalExeDir = exeDir;
				if (bIsBuildingAppBundle)
				{
					finalExeDir = exeAbsolutePath + ".app/Contents/MacOS";
				}
				string relativePath = Utils.MakePathRelativeTo(libraryDir, finalExeDir).Replace("\\", "/", StringComparison.Ordinal);

				if (bCanUseMultipleRPATHs)
				{
					linkArguments.Add("-rpath \"@loader_path/" + relativePath + "\"");

					// We are referencing plugins that need to be relative to the engine not the dylib we are building
					// To be safe leave the previous relative loader_path in place and add a relative engine executable path
					if (!bIsBuildingAppBundle && libraryDir.Contains("/Engine/Plugins/", StringComparison.Ordinal) && exeAbsolutePath.EndsWith("dylib", StringComparison.Ordinal))
					{
						int engineDirStrIndex = libraryDir.IndexOf("Engine", StringComparison.Ordinal);
						if (engineDirStrIndex >= 0)
						{
							linkArguments.Add("-rpath \"@executable_path/../../../../../../" + libraryDir.Substring(engineDirStrIndex) + "\"");
						}
					}
				}

				// If building an app bundle, we also need an RPATH for use in packaged game and a separate one for staged builds
				if (bIsBuildingAppBundle)
				{
					string engineDir = Unreal.RootDirectory.ToString();
					string? projectDir = ProjectFile?.Directory.FullName;

					// In packaged games dylibs are stored in Contents/UE subfolders, for example in GameName.app/Contents/UE/Engine/Binaries/ThirdParty/PhysX/Mac
					string bundleUEDir = Path.GetFullPath(exeDir + "/../../Contents/UE");
					string? bundleLibraryDir = null;
					if (libraryDir.StartsWith(engineDir + "/", StringComparison.Ordinal))
					{
						bundleLibraryDir = libraryDir.Replace(engineDir, bundleUEDir, StringComparison.Ordinal);
					}
					else if (projectDir != null && libraryDir.StartsWith(projectDir + "/", StringComparison.Ordinal))
					{
						string gameName = GetGameNameFromExecutablePath(exeAbsolutePath);
						bundleLibraryDir = libraryDir.Replace(projectDir, bundleUEDir + "/" + gameName, StringComparison.Ordinal);
					}

					if (bundleLibraryDir != null)
					{
						string bundleRelativeDir = Utils.MakePathRelativeTo(bundleLibraryDir, exeDir).Replace("\\", "/", StringComparison.Ordinal);
						linkArguments.Add("-rpath \"@loader_path/" + bundleRelativeDir + "\"");
					}
					else
					{
						logger.LogWarning("Unexpected third party dylib location when generating RPATH entries: {LibraryFullPath}. Skipping.", libraryFullPath);
					}

					// For staged code-based games we need additional entry if the game is not stored directly in the engine's root directory
					if (bCanUseMultipleRPATHs)
					{
						string stagedUEDir = Path.GetFullPath(exeDir + "/../../../../../..");
						string stagedLibraryDir = libraryDir.Replace(engineDir, stagedUEDir, StringComparison.Ordinal);
						string stagedRelativeDir = Utils.MakePathRelativeTo(stagedLibraryDir, exeDir).Replace("\\", "/", StringComparison.Ordinal);
						if (stagedRelativeDir != relativePath)
						{
							linkArguments.Add("-rpath \"@loader_path/" + stagedRelativeDir + "\"");
						}
					}
				}

				rpaths.Add(libraryDir);
			}
		}

		public override FileItem[] LinkImportLibrary(LinkEnvironment LinkEnvironment, IActionGraphBuilder Graph)
		{
			// we actually create Actions for every dylib, but we never return a FileItem. Instead depend on a Link action
			// linking to the stub dylib to make thie action take place. If we returned FileItems here, UBT would link a 
			// stub lib for every dylub even if not needed by anything
			if (LinkEnvironment.bIsBuildingDLL)
			{
				LinkAllFiles(LinkEnvironment, true, Graph);
			}

			return [];
		}

		public override FileItem? LinkFiles(LinkEnvironment LinkEnvironment, bool bBuildImportLibraryOnly, IActionGraphBuilder Graph)
		{
			return null;
		}

		public override FileItem[] LinkAllFiles(LinkEnvironment LinkEnvironment, bool bBuildImportLibraryOnly, IActionGraphBuilder Graph)
		{
			List<FileItem> outputFiles = [];
			// To solve the problem with cross dependencies, for now we create a broken dylib that does not link with other engine dylibs.
			// This is fixed in later step, FixDylibDependencies. For this and to know what libraries to copy whilst creating an app bundle,
			// we gather the list of engine dylibs.
			List<string> engineAndGameLibraries = [];

			bool bIsBuildingLibrary = LinkEnvironment.bIsBuildingLibrary || bBuildImportLibraryOnly;
			bool bIsBuildingAppBundle = !LinkEnvironment.bIsBuildingDLL && !LinkEnvironment.bIsBuildingLibrary && !LinkEnvironment.bIsBuildingConsoleApplication;
			FileReference linkerPath = bIsBuildingLibrary ? Info.Archiver : Info.Clang;

			if (LinkEnvironment.Architectures.bIsMultiArch)
			{
				List<FileItem> perArchOutputFiles = [];
				foreach (UnrealArch arch in LinkEnvironment.Architectures.Architectures)
				{
					LinkEnvironment archEnvironment = new(LinkEnvironment, arch);
					if (!bBuildImportLibraryOnly)
					{
						archEnvironment.OutputFilePaths = [.. LinkEnvironment.OutputFilePaths.Select(x => new FileReference($"{LinkEnvironment.IntermediateDirectory}/{Path.GetFileName(x.FullName)}_{arch}"))];
					}

					perArchOutputFiles.Add(LinkArchitectureFiles(archEnvironment, LinkEnvironment.OutputFilePath, bBuildImportLibraryOnly, Graph));
				}

				if (bBuildImportLibraryOnly)
				{
					return [.. perArchOutputFiles];
				}

				FileItem outputFileItem = FileItem.GetItemByFileReference(LinkEnvironment.OutputFilePath);
				outputFiles.Add(outputFileItem);

				Action lipoAction = Graph.CreateAction(ActionType.Link);
				lipoAction.PrerequisiteItems.UnionWith(perArchOutputFiles);
				lipoAction.ProducedItems.Add(outputFileItem);
				lipoAction.WorkingDirectory = GetMacDevSrcRoot();
				lipoAction.CommandPath = FileReference.Combine(Info.Clang.Directory, "lipo");
				lipoAction.CommandDescription = (bBuildImportLibraryOnly ? "LipoStub" : "Lipo");
				lipoAction.CommandVersion = Info.ClangVersionString;
				lipoAction.CommandArguments = String.Join(" ", perArchOutputFiles.Select(x => $"\"{x}\"")) + $" -create -output \"{outputFileItem.AbsolutePath}\"";
				lipoAction.StatusDescription = Path.GetFileName(outputFileItem.AbsolutePath);
				lipoAction.bCanExecuteRemotely = false;
			}
			else
			{
				outputFiles.Add(LinkArchitectureFiles(LinkEnvironment, LinkEnvironment.OutputFilePath, bBuildImportLibraryOnly, Graph));
			}

			if (!DirectoryReference.Exists(LinkEnvironment.IntermediateDirectory!))
			{
				DirectoryReference.CreateDirectory(LinkEnvironment.IntermediateDirectory!);
			}

			return [.. outputFiles];
		}

		private FileItem MakeStubItem(LinkEnvironment linkEnvironment, string dylibPath)
		{
			FileReference dylibPathRef = new(dylibPath);
			bool bIsEngineDylib = dylibPathRef.IsUnderDirectory(Unreal.EngineDirectory);

			string intermediateDirectory = (ProjectFile == null || linkEnvironment.OutputFilePaths.All(x => x.IsUnderDirectory(Unreal.EngineDirectory)) || bIsEngineDylib ? Unreal.EngineDirectory : ProjectFile.Directory) + "/Intermediate/Build/Mac";
			string dylibFilename = Path.GetFileName(dylibPath);

			string appName = Path.GetFileNameWithoutExtension(dylibFilename);
			int firstDash = appName.IndexOf('-', StringComparison.Ordinal);
			if (firstDash != -1)
			{
				appName = appName.Substring(0, firstDash);
			}

			const string LibPrefix = "lib";
			if (appName.StartsWith(LibPrefix, StringComparison.Ordinal))
			{
				appName = appName.Substring(LibPrefix.Length);
			}
			return FileItem.GetItemByPath(Path.Combine(intermediateDirectory, linkEnvironment.Architecture.ToString(), appName, linkEnvironment.Configuration.ToString(), "Stubs", dylibFilename));
		}

		private FileItem LinkArchitectureFiles(LinkEnvironment linkEnvironment, FileReference multiArchOutputFile, bool bBuildImportLibraryOnly, IActionGraphBuilder graph)
		{
			List<FileItem> inputFiles = linkEnvironment.InputFiles;

			// with precompiled builds, we end up trying to link the arm64 and x64 versions of the engine .o files. Remove the wrong one
			// until we can separate out the .o files by architecture
			string archToRemove = linkEnvironment.Architecture == UnrealArch.Arm64 ? "x64" : "arm64";
			inputFiles.RemoveAll(x => x.Location.ContainsName(archToRemove, 0));

			// Create an action that invokes the linker.
			Action linkAction = graph.CreateAction(ActionType.Link);
			linkAction.RootPaths = linkEnvironment.RootPaths;

			FileReference linkerPath = linkEnvironment.bIsBuildingLibrary ? Info.Archiver : Info.Clang;

			linkAction.WorkingDirectory = GetMacDevSrcRoot();
			linkAction.CommandPath = linkerPath;
			string arch = UnrealArchitectureConfig.ForPlatform(UnrealTargetPlatform.Mac).ConvertToReadableArchitecture(linkEnvironment.Architecture);
			linkAction.CommandDescription = $"{(bBuildImportLibraryOnly ? "LinkStub" : "Link")} [{arch}]";
			linkAction.CommandVersion = Info.ClangVersionString;
			linkAction.bProducesImportLibrary = bBuildImportLibraryOnly || linkEnvironment.bIsBuildingDLL;
			linkAction.bCanExecuteInUBA = true;
			linkAction.CacheBucket = GetCacheBucket(Target, linkEnvironment);
			linkAction.ArtifactMode = ArtifactMode.Enabled;
			// Cached links restore only declared outputs, which don't include the retained LTO objects.
			if (RetainsLTOObjects(linkEnvironment, bBuildImportLibraryOnly))
			{
				linkAction.ArtifactMode = ArtifactMode.None;
			}

			List<string> linkArguments = [];
			if (linkEnvironment.bIsBuildingLibrary)
			{
				GetArchiveArguments_Global(linkEnvironment, linkArguments);
			}
			else
			{
				GetLinkArguments_Global(linkEnvironment, linkArguments);
			}

			if (linkEnvironment.bIsBuildingDLL)
			{
				linkArguments.Add("-current_version " + LoadEngineAPIVersion());
				linkArguments.Add("-compatibility_version " + LoadEngineDisplayVersion(true));
			}

			// Tell the action that we're building an import library here and it should conditionally be
			// ignored as a prerequisite for other actions
			linkAction.bProducesImportLibrary = bBuildImportLibraryOnly || linkEnvironment.bIsBuildingDLL;

			// Add the output file as a production of the link action.
			FileItem outputFile;
			if (bBuildImportLibraryOnly)
			{
				outputFile = MakeStubItem(linkEnvironment, linkEnvironment.OutputFilePath.FullName);
			}
			else
			{
				outputFile = FileItem.GetItemByFileReference(linkEnvironment.OutputFilePath);
			}

			string dylibsPath = "@rpath";

			string absolutePath = multiArchOutputFile.FullName.Replace("\\", "/", StringComparison.Ordinal);
			if (!linkEnvironment.bIsBuildingLibrary)
			{
				linkArguments.Add("-rpath @loader_path/ -rpath @executable_path/");
			}

			bool bIsBuildingAppBundle = !linkEnvironment.bIsBuildingDLL && !linkEnvironment.bIsBuildingLibrary && !linkEnvironment.bIsBuildingConsoleApplication;
			if (bIsBuildingAppBundle)
			{
				linkArguments.Add("-rpath @executable_path/../../../");
			}

			List<string> rpaths = [];

			// static libs and stub dylibs don't need to look other libs
			if (bBuildImportLibraryOnly)
			{
				linkArguments.Add("-undefined dynamic_lookup");
				linkArguments.Add("-Wl,-no_fixup_chains");
			}
			else if (!linkEnvironment.bIsBuildingLibrary)
			{
				IEnumerable<string> additionalLibraries = Enumerable.Concat(linkEnvironment.SystemLibraries, linkEnvironment.Libraries.Select(x => x.FullName));

				// @todo set this to false if we have any rpath issues, or maybe set it to false when making Monolithic
				// we will remove the old path entirely after a lot of wide testing
				bool bCanUseSimpleRPaths = linkEnvironment.LinkType == TargetLinkType.Monolithic;
				if (bCanUseSimpleRPaths)
				{
					string stagedBundlePrefix = bIsBuildingAppBundle ? "../UE/"  : "";
					string unstagedBundlePrefix = bIsBuildingAppBundle ? "../../../" : "";

					HashSet<DirectoryReference> usedDestDirs = [];
					HashSet<FileReference> usedSourceLibs = [];
					void ProcessLib(FileReference sourceLib, FileReference destLib, FileReference referencingFile)
					{
						if (String.Equals(sourceLib.GetExtension(), ".dylib", StringComparison.OrdinalIgnoreCase))
						{
							DirectoryReference destDir = destLib.Directory;
							if (usedSourceLibs.Contains(sourceLib) || usedDestDirs.Contains(destDir))
							{
								return;
							}

							usedDestDirs.Add(destDir);
							usedSourceLibs.Add(sourceLib);

							string rpathEntry;
							// handle staged rpaths
							if (ProjectFile != null && destDir.IsUnderDirectory(ProjectFile.Directory))
							{
								rpathEntry = stagedBundlePrefix + ProjectFile.GetFileNameWithoutAnyExtensions() + "/" + destDir.MakeRelativeTo(ProjectFile.Directory);
							}
							else
							{
								rpathEntry = stagedBundlePrefix + destDir.MakeRelativeTo(Unreal.EngineDirectory.ParentDirectory!);
							}
							linkArguments.Add($"-rpath \"@executable_path/{rpathEntry}\"");

							// handle unstaged paths
							rpathEntry = unstagedBundlePrefix + destDir.MakeRelativeTo(referencingFile.Directory);
							linkArguments.Add($"-rpath \"@loader_path/{rpathEntry}\"");
						}
					}

					// first look in the RuntimeDependency list to look for remapped locations, anything not remapped we will deal with 
					// after this loop
					foreach (ModuleRules.RuntimeDependency srcDep in linkEnvironment.RuntimeDependencies)
					{
						FileReference destPath = new(srcDep.Path);
						FileReference sourcePath = srcDep.SourcePath == null ? destPath : new FileReference(srcDep.SourcePath);
						ProcessLib(sourcePath, destPath, multiArchOutputFile);
					}
					foreach (string additionalLibrary in additionalLibraries)
					{
						FileReference libPath = new(additionalLibrary);
						ProcessLib(libPath, libPath, multiArchOutputFile);
					}
				}

				// Add the additional libraries to the argument list.
				foreach (string additionalLibrary in additionalLibraries)
				{
					if (!String.IsNullOrEmpty(Path.GetDirectoryName(additionalLibrary)) &&
							 (Path.GetDirectoryName(additionalLibrary)!.Contains("Binaries/Mac", StringComparison.Ordinal) ||
							 Path.GetDirectoryName(additionalLibrary)!.Contains("Binaries\\Mac", StringComparison.Ordinal)))
					{
						// It's an engine or game dylib. Save it for later
						FileItem linkedLib;
						if (linkEnvironment.bIsCrossReferenced)
						{
							linkedLib = MakeStubItem(linkEnvironment, additionalLibrary);
						}
						else
						{
							linkedLib = FileItem.GetItemByPath(additionalLibrary);
						}

						linkAction.PrerequisiteItems.Add(linkedLib);
						linkArguments.Add($"\"{NormalizeCommandLinePath(linkedLib, linkEnvironment.RootPaths)}\"");
					}
					else if (additionalLibrary.Contains(".framework/", StringComparison.Ordinal))
					{
						linkArguments.Add($"\"{NormalizeCommandLinePath(FileItem.GetItemByPath(additionalLibrary), linkEnvironment.RootPaths)}\"");
					}
					else if (String.IsNullOrEmpty(Path.GetDirectoryName(additionalLibrary)) && String.IsNullOrEmpty(Path.GetExtension(additionalLibrary)))
					{
						linkArguments.Add(String.Format("-l\"{0}\"", additionalLibrary));
					}
					else
					{
						linkArguments.Add($"\"{NormalizeCommandLinePath(FileItem.GetItemByPath(additionalLibrary), linkEnvironment.RootPaths)}\"");
					}

					if (!bCanUseSimpleRPaths)
					{
						AddLibraryPathToRPaths(additionalLibrary, absolutePath, ref rpaths, linkArguments, bIsBuildingAppBundle, Logger);
					}
				}

				foreach (string additionalLibrary in linkEnvironment.DelayLoadDLLs)
				{
					linkArguments.Add($"-weak_library \"{NormalizeCommandLinePath(FileItem.GetItemByPath(additionalLibrary), linkEnvironment.RootPaths)}\"");

					if (!bCanUseSimpleRPaths)
					{
						AddLibraryPathToRPaths(additionalLibrary, absolutePath, ref rpaths, linkArguments, bIsBuildingAppBundle, Logger);
					}
				}

				// Add frameworks
				Dictionary<string, bool> allFrameworks = [];
				foreach (string framework in linkEnvironment.Frameworks)
				{
					if (!allFrameworks.ContainsKey(framework))
					{
						allFrameworks.Add(framework, false);
					}
				}
				foreach (UEBuildFramework framework in linkEnvironment.AdditionalFrameworks)
				{
					if (framework.ZipFile != null)
					{
						FileItem extractedTokenFile = ExtractFramework(framework, linkEnvironment.RootPaths, graph);
						linkAction.PrerequisiteItems.Add(extractedTokenFile);
					}

					if (framework.bLinkFramework && !allFrameworks.ContainsKey(framework.Name))
					{
						allFrameworks.Add(framework.Name, false);
					}
				}
				foreach (string framework in linkEnvironment.WeakFrameworks)
				{
					if (!allFrameworks.ContainsKey(framework))
					{
						allFrameworks.Add(framework, true);
					}
				}

				foreach (KeyValuePair<string, bool> framework in allFrameworks)
				{
					AddFrameworkToLinkCommand(linkEnvironment, linkArguments, framework.Key, framework.Value ? "-weak_framework" : "-framework");
					AddLibraryPathToRPaths(framework.Key, absolutePath, ref rpaths, linkArguments, bIsBuildingAppBundle, Logger);
				}

				// Write the MAP file to the output directory.
				if (linkEnvironment.bCreateMapFile)
				{
					string mapFileBaseName = outputFile.AbsolutePath;

					int appIdx = mapFileBaseName.IndexOf(".app/Contents/MacOS", StringComparison.Ordinal);
					if (appIdx != -1)
					{
						mapFileBaseName = mapFileBaseName.Substring(0, appIdx);
					}

					FileReference mapFilePath = new(mapFileBaseName + ".map");
					FileItem mapFile = FileItem.GetItemByFileReference(mapFilePath);
					linkArguments.Add(String.Format("-Wl,-map,\"{0}\"", mapFilePath));
					linkAction.ProducedItems.Add(mapFile);
				}
			}

			if (linkEnvironment.bIsBuildingDLL)
			{
				// Add the output file to the command-line.
				string? installName = linkEnvironment.InstallName;
				installName ??= String.Format("{0}/{1}", dylibsPath, Path.GetFileName(outputFile.AbsolutePath).Replace($".dylib_{linkEnvironment.Architecture}", ".dylib", StringComparison.Ordinal));
				linkArguments.Add(String.Format("-install_name \"{0}\"", installName));
			}

			List<string> inputFileNames = [];
			foreach (FileItem inputFile in inputFiles)
			{
				if (inputFile.HasExtension(".exp"))
				{
					// Apple ld64 / ld-prime: plain-text symbol list, one per line, names with the leading underscore preserved.
					linkArguments.Add($"-exported_symbols_list \"{NormalizeCommandLinePath(inputFile, linkEnvironment.RootPaths)}\"");
				}
				else
				{
					inputFileNames.Add(String.Format("\"{0}\"", NormalizeCommandLinePath(inputFile, linkEnvironment.RootPaths)));
				}
				linkAction.PrerequisiteItems.Add(inputFile);
			}

			foreach (string filename in inputFileNames)
			{
				linkArguments.Add(filename);
			}

			GetLinkArguments_LTOObjectPath(linkEnvironment, outputFile, bBuildImportLibraryOnly, linkArguments);

			// Add the output file to the command-line.
			linkArguments.Add(String.Format("-o \"{0}\"", NormalizeCommandLinePath(outputFile, linkEnvironment.RootPaths)));

			// Add the additional arguments specified by the environment.
			linkArguments.Add(linkEnvironment.AdditionalArguments);

			FileReference responseFileName;
			if (bBuildImportLibraryOnly)
			{
				responseFileName = new(outputFile.FullName + ResponseExt);
			}
			else
			{
				responseFileName = GetResponseFileName(linkEnvironment, outputFile);
			}

			linkAction.ResponseFileContents = [.. linkArguments];
			FileItem responseFileItem = graph.CreateIntermediateTextFile(responseFileName, linkAction.ResponseFileContents);
			string responseFileArgument = GetResponseFileArgument(responseFileItem, linkEnvironment.RootPaths);

			linkAction.PrerequisiteItems.Add(responseFileItem);

			linkAction.CommandArguments = responseFileArgument;

			// Only execute linking on the local Mac.
			linkAction.bCanExecuteRemotely = false;

			linkAction.StatusDescription = Path.GetFileName(outputFile.AbsolutePath);

			linkAction.ProducedItems.Add(outputFile);

			// Delete all items we produce
			linkAction.DeleteItems.UnionWith(linkAction.ProducedItems);

			return outputFile;
		}

		/// <summary>
		/// Generates debug info for a given executable
		/// </summary>
		/// <param name="machOBinary">FileItem describing the executable or dylib to generate debug info for</param>
		/// <param name="linkEnvironment"></param>
		/// <param name="graph">List of actions to be executed. Additional actions will be added to this list.</param>
		public static FileItem GenerateDebugInfo(FileItem machOBinary, LinkEnvironment linkEnvironment, IActionGraphBuilder graph)
		{
			string binaryPath = machOBinary.AbsolutePath;
			if (binaryPath.Contains(".app", StringComparison.Ordinal))
			{
				while (binaryPath.Contains(".app", StringComparison.Ordinal))
				{
					binaryPath = Path.GetDirectoryName(binaryPath)!;
				}
				binaryPath = Path.Combine(binaryPath, Path.GetFileName(Path.ChangeExtension(machOBinary.AbsolutePath, ".dSYM")));
			}
			else
			{
				binaryPath = Path.ChangeExtension(binaryPath, ".dSYM");
			}

			FileItem outputFile = FileItem.GetItemByPath(binaryPath);

			// Delete on the local machine
			if (Directory.Exists(outputFile.AbsolutePath))
			{
				Directory.Delete(outputFile.AbsolutePath, true);
			}

			// Make the compile action
			Action genDebugAction = graph.CreateAction(ActionType.GenerateDebugInfo);
			genDebugAction.WorkingDirectory = GetMacDevSrcRoot();
			genDebugAction.CommandPath = BuildHostPlatform.Current.Shell;

			// Deletes ay existing file on the building machine. Also, waits 30 seconds, if needed, for the input file to be created in an attempt to work around
			// a problem where dsymutil would exit with an error saying the input file did not exist.
			// Note that the source and dest are switched from a copy command
			string dsymutilPath = "/usr/bin/dsymutil";
			string universalDsymutilScriptPath = FileReference.Combine(Unreal.EngineDirectory, "Build/BatchFiles/Mac/GenerateUniversalDSYM.sh").FullName;

			string argumentString = "-c \"";
			argumentString += String.Format("for i in {{1..30}}; ");
			argumentString += String.Format("do if [ -f \\\"{0}\\\" ] ; ", machOBinary.AbsolutePath);
			argumentString += String.Format("then ");
			argumentString += String.Format("break; ");
			argumentString += String.Format("else ");
			argumentString += String.Format("sleep 1; ");
			argumentString += String.Format("fi; ");
			argumentString += String.Format("done; ");

			argumentString += String.Format("if [ ! -f \\\"{1}\\\" ] || [ \\\"{0}\\\" -nt \\\"{1}\\\" ] ; ", machOBinary.AbsolutePath, outputFile.AbsolutePath);
			argumentString += String.Format("then ");
			argumentString += String.Format("rm -rf \\\"{0}\\\"; ", outputFile.AbsolutePath);
			// Single-architecture builds need flat dSYMs for BuildGraph storage and timestamp checks.
			if (linkEnvironment.LinkType == TargetLinkType.Monolithic && linkEnvironment.Architectures.bIsMultiArch)
			{
				argumentString += String.Format(" \\\"{0}\\\" \\\"{1}\\\" \\\"{2}\\\"; ",
					universalDsymutilScriptPath,
					machOBinary.AbsolutePath,
					outputFile.AbsolutePath);
			}
			else
			{
				argumentString += String.Format(" \\\"{0}\\\" -f \\\"{1}\\\" -o \\\"{2}\\\"; ",
					dsymutilPath,
					machOBinary.AbsolutePath,
					outputFile.AbsolutePath);
			}
			argumentString += String.Format("fi; ");
			argumentString += "\"";

			genDebugAction.CommandArguments = argumentString;

			genDebugAction.PrerequisiteItems.Add(machOBinary);
			genDebugAction.ProducedItems.Add(outputFile);
			genDebugAction.CommandDescription = "";
			genDebugAction.StatusDescription = "Generating " + Path.GetFileName(binaryPath);
			genDebugAction.bCanExecuteRemotely = false;

			return outputFile;
		}

		private static readonly Dictionary<ReadOnlyTargetRules, DirectoryReference> s_bundleContentsDirectories = [];

		public override void ModifyBuildProducts(ReadOnlyTargetRules Target, UEBuildBinary Binary, IEnumerable<string> Libraries, IEnumerable<UEBuildBundleResource> BundleResources, Dictionary<FileReference, BuildProductType> BuildProducts)
		{
			base.ModifyBuildProducts(Target, Binary, Libraries, BundleResources, BuildProducts);

			if (Target.bUsePDBFiles == true)
			{
				KeyValuePair<FileReference, BuildProductType>[] buildProductsArray = [.. BuildProducts];

				foreach (KeyValuePair<FileReference, BuildProductType> buildProductPair in buildProductsArray)
				{
					string[] debugExtensions = [];
					switch (buildProductPair.Value)
					{
						case BuildProductType.Executable:
							debugExtensions = UEBuildPlatform.GetBuildPlatform(Target.Platform).GetDebugInfoExtensions(Target, UEBuildBinaryType.Executable);
							break;
						case BuildProductType.DynamicLibrary:
							debugExtensions = UEBuildPlatform.GetBuildPlatform(Target.Platform).GetDebugInfoExtensions(Target, UEBuildBinaryType.DynamicLinkLibrary);
							break;
					}
					string? dsymExtension = Array.Find(debugExtensions, element => element == ".dSYM");
					if (!String.IsNullOrEmpty(dsymExtension))
					{
						string binaryPath = buildProductPair.Key.FullName;
						if (binaryPath.Contains(".app", StringComparison.Ordinal))
						{
							while (binaryPath.Contains(".app", StringComparison.Ordinal))
							{
								binaryPath = Path.GetDirectoryName(binaryPath)!;
							}
							binaryPath = Path.Combine(binaryPath, buildProductPair.Key.GetFileName());
							binaryPath = Path.ChangeExtension(binaryPath, dsymExtension);
							FileReference Ref = new(binaryPath);
							BuildProducts[Ref] = BuildProductType.SymbolFile;
						}
					}
					else if (buildProductPair.Value == BuildProductType.SymbolFile && buildProductPair.Key.FullName.Contains(".app", StringComparison.Ordinal))
					{
						BuildProducts.Remove(buildProductPair.Key);
					}
					if (buildProductPair.Value == BuildProductType.DynamicLibrary && Target.bCreateMapFile)
					{
						BuildProducts.Add(new FileReference(buildProductPair.Key.FullName + ".map"), BuildProductType.MapFile);
					}
				}
			}

			if (Target.bIsBuildingConsoleApplication)
			{
				return;
			}

			DirectoryReference? bundleContentsDirectory;
			lock (s_bundleContentsDirectories)
			{
				if (!s_bundleContentsDirectories.ContainsKey(Target) && Binary.Type == UEBuildBinaryType.Executable)
				{
					// For Mac binary executables, we may build it outside of app, but expect it to be inside of .app after modern Xcode does its thing
					// We still keep the executable outside of app as RequiredResource, so that Horde will copy in-between agents
					FileReference finalBinaryPath = Binary.OutputFilePath;
					if (!finalBinaryPath.Directory.FullName.EndsWith(".app/Contents/MacOS", StringComparison.OrdinalIgnoreCase))
					{
						finalBinaryPath = FileReference.Combine(finalBinaryPath.Directory, finalBinaryPath.GetFileName() + ".app", "Contents", "MacOS", finalBinaryPath.GetFileName());
						BuildProducts[Binary.OutputFilePath] = BuildProductType.RequiredResource;
						BuildProducts.Add(finalBinaryPath, BuildProductType.Executable);
					}
					s_bundleContentsDirectories.Add(Target, finalBinaryPath.Directory.ParentDirectory!);
				}
				bundleContentsDirectory = s_bundleContentsDirectories.GetValueOrDefault(Target);
			}

			if (bundleContentsDirectory == null)
			{
				return;
			}

			// We need to know what third party dylibs would be copied to the bundle
			if (Binary.Type != UEBuildBinaryType.StaticLibrary)
			{
				foreach (UEBuildBundleResource resource in BundleResources)
				{
					if (Directory.Exists(resource.ResourcePath))
					{
						foreach (string resourceFile in Directory.GetFiles(resource.ResourcePath, "*", SearchOption.AllDirectories))
						{
							BuildProducts.Add(
								FileReference.Combine(bundleContentsDirectory!, resource.BundleContentsSubdir!,
									resourceFile.Substring(Path.GetDirectoryName(resource.ResourcePath)!.Length + 1)),
								BuildProductType.RequiredResource);
						}
					}
					else
					{
						BuildProducts.Add(
							FileReference.Combine(bundleContentsDirectory, resource.BundleContentsSubdir!,
								Path.GetFileName(resource.ResourcePath)!), BuildProductType.RequiredResource);
					}
				}
			}

			if (Binary.Type == UEBuildBinaryType.Executable)
			{
				// And we also need all the resources
				BuildProducts.Add(FileReference.Combine(bundleContentsDirectory!, "Info.plist"), BuildProductType.RequiredResource);
				BuildProducts.Add(FileReference.Combine(bundleContentsDirectory!, "PkgInfo"), BuildProductType.RequiredResource);

				// when we codesign, we need to copy the signature around on build machines, etc. this will put the CodeResources (that were created by post-build signing)
				// is in the .target receipt file
				BuildProducts.Add(FileReference.Combine(bundleContentsDirectory!, "_CodeSignature", "CodeResources"),
					BuildProductType.RequiredResource);
			}
		}

		private readonly ConcurrentBag<FileItem> _debugInfoFiles = [];

		public override void FinalizeOutput(ReadOnlyTargetRules Target, TargetMakefileBuilder MakefileBuilder, DirectoryReference ExeDir)
		{
			base.FinalizeOutput(Target, MakefileBuilder, ExeDir);

			TargetMakefile makefile = MakefileBuilder.Makefile;

			// Re-add any .dSYM files that may have been stripped out.
			List<string> outputFiles = [.. makefile.OutputItems.Select(item => Path.ChangeExtension(item.FullName, ".dSYM")).Distinct()];
			foreach (FileItem debugItem in _debugInfoFiles)
			{
				if (outputFiles.Any(item => String.Equals(item, debugItem.FullName, StringComparison.OrdinalIgnoreCase)))
				{
					makefile.OutputItems.Add(debugItem);
				}
			}
		}

		public override ICollection<FileItem> PostBuild(ReadOnlyTargetRules Target, FileItem Executable, LinkEnvironment BinaryLinkEnvironment, IActionGraphBuilder Graph)
		{
			ICollection<FileItem> outputFiles = base.PostBuild(Target, Executable, BinaryLinkEnvironment, Graph);

			if (BinaryLinkEnvironment.bIsBuildingLibrary)
			{
				return outputFiles;
			}

			// For Mac, generate the dSYM file if the config file is set to do so
			if (BinaryLinkEnvironment.bUsePDBFiles == true)
			{
				_debugInfoFiles.Add(GenerateDebugInfo(Executable, BinaryLinkEnvironment, Graph));
			}

			if ((BinaryLinkEnvironment.bIsBuildingDLL && (Options & ClangToolChainOptions.OutputDylib) == 0) ||
				(BinaryLinkEnvironment.bIsBuildingConsoleApplication && Executable.Name.EndsWith("-Cmd", StringComparison.Ordinal)))
			{
				return outputFiles;
			}

			return outputFiles;
		}

		public void StripSymbols(FileReference sourceFile, FileReference targetFile)
		{
			StripSymbolsWithXcode(sourceFile, targetFile, AppleToolChainSettings.ToolchainDir);
		}

		public override string GetExtraLinkFileExtension()
		{
			return "exp";
		}
	};
}
