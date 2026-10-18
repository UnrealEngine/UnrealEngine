// Copyright Epic Games, Inc. All Rights Reserved.

using System.Runtime.InteropServices;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	abstract class UEToolChain
	{
		protected readonly ILogger Logger;

		// Return the extension for response files
		public static string ResponseExt => ".rsp";

		public UEToolChain(ILogger inLogger)
		{
			Logger = inLogger;
		}

		/// <summary>
		/// Prepares the environment for building
		/// </summary>
		public virtual void SetEnvironmentVariables()
		{
		}

		/// <summary>
		/// Returns the version info for the toolchain. This will be output before building.
		/// </summary>
		/// <returns>String describing the current toolchain</returns>>
		public virtual void GetVersionInfo(List<string> Lines)
		{
		}

		public virtual void GetExternalDependencies(HashSet<FileItem> ExternalDependencies)
		{
		}

		/// <summary>
		/// Normalize a path for use in a command line, making it relative to Engine/Source if under the root directory
		/// </summary>
		/// <param name="reference">The FileSystemReference to normalize</param>
		/// <returns>Normalized path as a string</returns>
		protected static string NormalizeCommandLinePath(FileSystemReference reference)
		{
			string path = reference.FullName;
			// Try to use a relative path to shorten command line length.
			if (reference.IsUnderDirectory(Unreal.RootDirectory))
			{
				path = reference.MakeRelativeTo(Unreal.EngineSourceDirectory);
			}
			if (Path.DirectorySeparatorChar == '\\')
			{
				path = path.Replace("\\", "/", StringComparison.Ordinal);
			}
			return path;
		}

		/// <summary>
		/// Normalize a path for use in a command line, making it relative if under the Root Directory
		/// </summary>
		/// <param name="item">The FileItem to normalize</param>
		/// <returns>Normalized path as a string</returns>
		protected static string NormalizeCommandLinePath(FileItem item) => NormalizeCommandLinePath(item.Location);

		/// <summary>
		/// Normalize a path for use in a command line, making it relative to Engine/Source if under the root directory
		/// </summary>
		/// <param name="Reference">The FileSystemReference to normalize</param>
		/// <param name="RootPaths">The root paths to use for normalization</param>
		/// <returns>Normalized path as a string</returns>
		public virtual string NormalizeCommandLinePath(FileSystemReference Reference, CppRootPaths RootPaths) => 
			RootPaths.GetVfsOverlayPath(Reference, out string? vfsPath) ? vfsPath : NormalizeCommandLinePath(Reference);

		/// <summary>
		/// Normalize a path for use in a command line, making it relative if under the Root Directory
		/// </summary>
		/// <param name="Item">The FileItem to normalize</param>
		/// <param name="RootPaths">The root paths to use for normalization</param>
		/// <returns>Normalized path as a string</returns>
		public virtual string NormalizeCommandLinePath(FileItem Item, CppRootPaths RootPaths) => NormalizeCommandLinePath(Item.Location, RootPaths);

		/// <summary>
		/// Adds the arguments enabling the upstream distributed ThinLTO (DTLTO) interface, which hands the
		/// ThinLTO backend compilations to a distributor process as jobs. lld-link takes COFF-style options
		/// while ELF-style linkers take gnu-style options through the compiler driver.
		/// </summary>
		/// <param name="arguments">List to receive the linker arguments</param>
		/// <param name="remoteCompiler">Compiler for the distributor to run for backend compilations</param>
		/// <param name="rootPaths">Root paths for path normalization; the paths must be virtualizable because build machines run with vfs roots and reject raw paths</param>
		/// <param name="bLldLink">True to emit COFF-style (lld-link) options, false for gnu-style</param>
		/// <param name="remoteCompilerArguments">Optional extra arguments for the remote compiler; appended after the distributor-generated arguments</param>
		protected void AddThinLTODistributorArguments(List<string> arguments, FileReference remoteCompiler, CppRootPaths rootPaths, bool bLldLink, IEnumerable<string>? remoteCompilerArguments = null)
		{
			Logger.LogInformation("Using Distributed ThinLTO (DTLTO)");

#pragma warning disable CA1308 // Normalize strings to uppercase
			FileReference distributor = OperatingSystem.IsWindows()
				? FileReference.Combine(Unreal.EngineDirectory, "Binaries", BuildHostPlatform.Current.Platform.ToString(), "UnrealBuildAccelerator", RuntimeInformation.ProcessArchitecture.ToString().ToLowerInvariant(), "UbaCli.exe")
				: FileReference.Combine(Unreal.EngineDirectory, "Binaries", BuildHostPlatform.Current.Platform.ToString(), "UnrealBuildAccelerator", "UbaCli");
#pragma warning restore CA1308 // Normalize strings to uppercase
			if (bLldLink)
			{
				arguments.Add($"/thinlto-distributor:\"{NormalizeCommandLinePath(distributor, rootPaths)}\"");
				arguments.Add($"/thinlto-remote-compiler:\"{NormalizeCommandLinePath(remoteCompiler, rootPaths)}\"");
			}
			else
			{
				arguments.Add($"-Wl,--thinlto-distributor=\"{NormalizeCommandLinePath(distributor, rootPaths)}\"");
				arguments.Add($"-Wl,--thinlto-remote-compiler=\"{NormalizeCommandLinePath(remoteCompiler, rootPaths)}\"");
			}

			if (remoteCompilerArguments != null)
			{
				foreach (string remoteArg in remoteCompilerArguments)
				{
					arguments.Add(bLldLink ? $"/thinlto-remote-compiler-arg:{remoteArg}" : $"-Wl,--thinlto-remote-compiler-arg={remoteArg}");
				}
			}
		}

		public static DirectoryReference GetModuleInterfaceDir(DirectoryReference outputDir)
		{
			return DirectoryReference.Combine(outputDir, "Ifc");
		}

		// Return the path to the cpp compiler that will be used by this toolchain.
		public virtual FileReference? GetCppCompilerPath()
		{
			return null;
		}

		public virtual FileItem? CopyDebuggerVisualizer(FileItem SourceFile, DirectoryReference IntermediateDirectory, IActionGraphBuilder Graph)
		{
			return null;
		}

		public virtual FileItem? LinkDebuggerVisualizer(FileItem SourceFile, DirectoryReference IntermediateDirectory)
		{
			return null;
		}

		protected abstract CPPOutput CompileCPPFiles(CppCompileEnvironment CompileEnvironment, IEnumerable<FileItem> InputFiles, DirectoryReference OutputDir, string ModuleName, IActionGraphBuilder Graph);

		public CPPOutput CompileAllCPPFiles(CppCompileEnvironment compileEnvironment, IEnumerable<FileItem> inputFiles, DirectoryReference outputDir, string moduleName, IActionGraphBuilder graph)
		{
			UnrealArchitectureConfig archConfig = UnrealArchitectureConfig.ForPlatform(compileEnvironment.Platform);
			// compile architectures separately if needed
			if (archConfig.Mode == UnrealArchitectureMode.SingleTargetCompileSeparately || archConfig.Mode == UnrealArchitectureMode.SingleTargetLinkSeparately)
			{
				CPPOutput result = new();
				foreach (UnrealArch arch in compileEnvironment.Architectures.Architectures)
				{
					// determine the output location of intermediates (so, if OutputDir had the arch name in it, like Intermediate/x86+arm64, we would replace it with either emptry string
					// or a single arch name depending on if the platform uses architecture directories for the architecture)
					// @todo Add ArchitectureConfig.RequiresArchitectureFilenames but for directory -- or can we just use GetFolderNameForArch?!?!?
					//					string ArchReplacement = (Arch == ArchitectureWithoutMarkup()) ? "" : ArchConfig.GetFolderNameForArchitecture(Arch);

					string platformArchitecturesString = archConfig.GetFolderNameForArchitectures(compileEnvironment.Architectures);
					DirectoryReference archOutputDir = new(outputDir.FullName.Replace(platformArchitecturesString, archConfig.GetFolderNameForArchitecture(arch), StringComparison.Ordinal));

					CppCompileEnvironment archEnvironment = new(compileEnvironment, arch);
					if (archEnvironment.UserIncludePaths.Remove(outputDir))
					{
						archEnvironment.UserIncludePaths.Add(archOutputDir);
					}
					CPPOutput archResult = CompileCPPFiles(archEnvironment, inputFiles, archOutputDir, moduleName, graph);
					result.Merge(archResult, arch);
				}
				return result;
			}

			return CompileCPPFiles(compileEnvironment, inputFiles, outputDir, moduleName, graph);
		}

		public virtual CPPOutput CompileRCFiles(CppCompileEnvironment CompileEnvironment, IEnumerable<FileItem> InputFiles, DirectoryReference OutputDir, IActionGraphBuilder Graph)
		{
			return new();
		}

		public virtual CPPOutput ConvertRCFiles(LinkEnvironment LinkEnvironment, IEnumerable<FileItem> InputFiles, DirectoryReference OutputDir, IActionGraphBuilder Graph)
		{
			CPPOutput result = new();
			result.ObjectFiles.AddRange(InputFiles);
			return result;
		}

		protected abstract CPPOutput CompileISPCFiles(CppCompileEnvironment CompileEnvironment, IEnumerable<FileItem> InputFiles, DirectoryReference OutputDir, IActionGraphBuilder Graph);

		public CPPOutput CompileAllISPCFiles(CppCompileEnvironment compileEnvironment, IEnumerable<FileItem> inputFiles, DirectoryReference outputDir, IActionGraphBuilder graph)
		{
			UnrealArchitectureConfig archConfig = UnrealArchitectureConfig.ForPlatform(compileEnvironment.Platform);
			// compile architectures separately if needed
			if (archConfig.Mode == UnrealArchitectureMode.SingleTargetCompileSeparately || archConfig.Mode == UnrealArchitectureMode.SingleTargetLinkSeparately)
			{
				CPPOutput result = new();
				foreach (UnrealArch arch in compileEnvironment.Architectures.Architectures)
				{
					string platformArchitecturesString = archConfig.GetFolderNameForArchitectures(compileEnvironment.Architectures);
					DirectoryReference archOutputDir = new(outputDir.FullName.Replace(platformArchitecturesString, archConfig.GetFolderNameForArchitecture(arch), StringComparison.Ordinal));

					CppCompileEnvironment archEnvironment = new(compileEnvironment, arch);
					CPPOutput archResult = CompileISPCFiles(archEnvironment, inputFiles, archOutputDir, graph);
					result.Merge(archResult, arch);
				}
				return result;
			}

			return CompileISPCFiles(compileEnvironment, inputFiles, outputDir, graph);
		}

		protected abstract CPPOutput GenerateISPCHeaders(CppCompileEnvironment CompileEnvironment, IEnumerable<FileItem> InputFiles, DirectoryReference OutputDir, IActionGraphBuilder Graph);

		public CPPOutput GenerateAllISPCHeaders(CppCompileEnvironment compileEnvironment, IEnumerable<FileItem> inputFiles, DirectoryReference outputDir, IActionGraphBuilder graph)
		{
			UnrealArchitectureConfig archConfig = UnrealArchitectureConfig.ForPlatform(compileEnvironment.Platform);
			// compile architectures separately if needed
			if (archConfig.Mode == UnrealArchitectureMode.SingleTargetCompileSeparately || archConfig.Mode == UnrealArchitectureMode.SingleTargetLinkSeparately)
			{
				CPPOutput result = new();
				foreach (UnrealArch arch in compileEnvironment.Architectures.Architectures)
				{
					string platformArchitecturesString = archConfig.GetFolderNameForArchitectures(compileEnvironment.Architectures);
					DirectoryReference archOutputDir = new(outputDir.FullName.Replace(platformArchitecturesString, archConfig.GetFolderNameForArchitecture(arch), StringComparison.Ordinal));

					CppCompileEnvironment archEnvironment = new(compileEnvironment, arch);
					CPPOutput archResult = GenerateISPCHeaders(archEnvironment, inputFiles, archOutputDir, graph);
					result.Merge(archResult, arch);
				}
				return result;
			}
			
			return GenerateISPCHeaders(compileEnvironment, inputFiles, outputDir, graph);
		}

		public virtual void GenerateTypeLibraryHeader(CppCompileEnvironment CompileEnvironment, ModuleRules.TypeLibrary TypeLibrary, FileReference OutputFile, FileReference? OutputHeader, IActionGraphBuilder Graph)
		{
			throw new NotSupportedException("This platform does not support type libraries.");
		}

		/// <summary>
		/// Allows a toolchain to decide to create an import library if needed for this Environment
		/// </summary>
		/// <param name="LinkEnvironment"></param>
		/// <param name="Graph"></param>
		/// <returns></returns>
		public virtual FileItem[] LinkImportLibrary(LinkEnvironment LinkEnvironment, IActionGraphBuilder Graph)
		{
			return [];
		}

		public abstract FileItem? LinkFiles(LinkEnvironment LinkEnvironment, bool bBuildImportLibraryOnly, IActionGraphBuilder Graph);
		public virtual FileItem[] LinkAllFiles(LinkEnvironment LinkEnvironment, bool bBuildImportLibraryOnly, IActionGraphBuilder Graph)
		{
			List<FileItem> result = [];

			// compile architectures separately if needed
			UnrealArchitectureConfig archConfig = UnrealArchitectureConfig.ForPlatform(LinkEnvironment.Platform);
			if (archConfig.Mode == UnrealArchitectureMode.SingleTargetLinkSeparately)
			{
				foreach (UnrealArch arch in LinkEnvironment.Architectures.Architectures)
				{
					LinkEnvironment archEnvironment = new(LinkEnvironment, arch);

					// determine the output location of intermediates (so, if OutputDir had the arch name in it, like Intermediate/x86+arm64, we would replace it with either emptry string
					// or a single arch name
					//string ArchReplacement = Arch == ArchitectureWithoutMarkup() ? "" : ArchConfig.GetFolderNameForArchitecture(Arch);
					string platformArchitecturesString = archConfig.GetFolderNameForArchitectures(LinkEnvironment.Architectures);

					archEnvironment.OutputFilePaths = [.. LinkEnvironment.OutputFilePaths.Select(x => new FileReference(x.FullName.Replace(platformArchitecturesString, archConfig.GetFolderNameForArchitecture(arch), StringComparison.Ordinal)))];

					FileItem? linkFile = LinkFiles(archEnvironment, bBuildImportLibraryOnly, Graph);
					if (linkFile != null)
					{
						result.Add(linkFile);
					}
				}
			}
			else
			{
				FileItem? linkFile = LinkFiles(LinkEnvironment, bBuildImportLibraryOnly, Graph);
				if (linkFile != null)
				{
					result.Add(linkFile);
				}
			}
			return [.. result];
		}

		public virtual IEnumerable<string> GetGlobalCommandLineArgs(CppCompileEnvironment CompileEnvironment)
		{
			return [];
		}

		public virtual IEnumerable<string> GetCPPCommandLineArgs(CppCompileEnvironment CompileEnvironment)
		{
			return [];
		}

		public virtual IEnumerable<string> GetCCommandLineArgs(CppCompileEnvironment CompileEnvironment)
		{
			return [];
		}

		public virtual CppCompileEnvironment CreateSharedResponseFile(CppCompileEnvironment CompileEnvironment, FileReference OutResponseFile, IActionGraphBuilder Graph)
		{
			return CompileEnvironment;
		}

		public virtual void CreateSpecificFileAction(CppCompileEnvironment CompileEnvironment, DirectoryReference SourceDir, DirectoryReference OutputDir, IActionGraphBuilder Graph)
		{
		}

		// Construct a relative path for the intermediate response file
		private static FileReference GetResponseFileName(FileReference location) => location.ChangeExtension($"{location.GetExtension()}{ResponseExt}");

		/// <summary>
		/// Get the name of the response file for the output file
		/// </summary>
		/// <param name="outputFile"></param>
		/// <returns></returns>
		public static FileReference GetResponseFileName(FileItem outputFile) => GetResponseFileName(outputFile.Location);

		/// <summary>
		/// Get the name of the response file for the current linker environment and output file
		/// </summary>
		/// <param name="linkEnvironment"></param>
		/// <param name="outputFile"></param>
		/// <returns></returns>
		public static FileReference GetResponseFileName(LinkEnvironment linkEnvironment, FileItem outputFile)
		{
			// Construct a relative path for the intermediate response file
			return GetResponseFileName(FileReference.Combine(linkEnvironment.IntermediateDirectory ?? outputFile.Directory.Location, outputFile.Location.GetFileName()));
		}

		public virtual ICollection<FileItem> PostBuild(ReadOnlyTargetRules Target, FileItem Executable, LinkEnvironment ExecutableLinkEnvironment, IActionGraphBuilder Graph)
		{
			return [];
		}

		public virtual ICollection<FileItem> PostBuild(ReadOnlyTargetRules Target, IEnumerable<FileItem> Executables, LinkEnvironment ExecutableLinkEnvironment, IActionGraphBuilder Graph)
		{
			// by default, run PostBuild for exe Exe and merge results
			return [.. Executables.SelectMany(x => PostBuild(Target, x, ExecutableLinkEnvironment, Graph))];
		}

		public virtual bool ShouldEnableAutoRTFM(ReadOnlyTargetRules Target) => Target.bUseAutoRTFMCompiler;

		public virtual void SetUpGlobalEnvironment(ReadOnlyTargetRules Target, CppCompileEnvironment GlobalCompileEnvironment, LinkEnvironment GlobalLinkEnvironment)
		{
			GlobalCompileEnvironment.RootPaths.bUseVfs = Target.bUseVFS;
			GlobalLinkEnvironment.RootPaths.bUseVfs = Target.bUseVFS;

			GlobalCompileEnvironment.RootPaths[CppRootPathFolder.Root] = Unreal.RootDirectory;
			GlobalLinkEnvironment.RootPaths[CppRootPathFolder.Root] = Unreal.RootDirectory;

			DirectoryReference? thinLtoCache = DirectoryReference.FromString(Target.ThinLTOCacheDirectory);
			if (thinLtoCache != null)
			{
				GlobalLinkEnvironment.RootPaths.AddExtraPath(("ThinLTOCache", thinLtoCache.FullName));
				EpicGames.UBA.Utils.RegisterPathHash(thinLtoCache, $"{Target.Platform}-ThinLTOCache");
			}
		}

		public virtual void ModifyBuildProducts(ReadOnlyTargetRules Target, UEBuildBinary Binary, IEnumerable<string> Libraries, IEnumerable<UEBuildBundleResource> BundleResources, Dictionary<FileReference, BuildProductType> BuildProducts)
		{
		}

		public virtual void ModifyTargetReceipt(ReadOnlyTargetRules Target, TargetReceipt Receipt)
		{
		}

		public virtual void FinalizeOutput(ReadOnlyTargetRules Target, TargetMakefileBuilder MakefileBuilder, DirectoryReference ExeDir)
		{
		}

		public virtual void PrepareRuntimeDependencies(List<RuntimeDependency> RuntimeDependencies, Dictionary<FileReference, FileReference> TargetFileToSourceFile, DirectoryReference ExeDir)
		{
		}

		/// <summary>
		/// Adds a build product and its associated debug file to a receipt.
		/// </summary>
		/// <param name="OutputFile">Build product to add</param>
		/// <param name="OutputType">The type of build product</param>
		public virtual bool ShouldAddDebugFileToReceipt(FileReference OutputFile, BuildProductType OutputType)
		{
			return true;
		}

		/// <summary>
		/// Get the file path to a debug file
		/// </summary>
		/// <param name="OutputFile">Binary output file</param>
		/// <param name="DebugExtension">debug file extension</param>
		/// <returns>Path to the debug file</returns>
		public virtual FileReference GetDebugFile(FileReference OutputFile, string DebugExtension)
		{
			//  by default, just change the extension to the debug extension
			return OutputFile.ChangeExtension(DebugExtension);
		}

		public virtual void SetupBundleDependencies(ReadOnlyTargetRules Target, IEnumerable<UEBuildBinary> Binaries, string GameName)
		{
		}

		public virtual string GetSDKVersion()
		{
			return "Not Applicable";
		}

		/// <summary>
		/// This is the extension of the file that is added as extra link object. It can be an obj file but also a dynamic list.. depends on the platform
		/// </summary>
		/// <returns>The extension (without dot)</returns>
		public virtual string GetExtraLinkFileExtension()
		{
			throw new NotSupportedException("This platform does not support merged modules.");
		}

		public virtual IEnumerable<string> GetExtraLinkFileAdditionalSymbols(UEBuildBinaryType binaryType)
		{
			return [];
		}

		/// <summary>
		/// The import library a merged-modules exports pass should write (via UbaObjTool /L) for the given binary
		/// output, or null if the platform doesn't use a separate import library. Windows: a COFF .lib; Linux: the
		/// import-stub .so (same location as the single-pass stubs).
		/// </summary>
		public virtual FileReference? GetMergedModulesImportLibPath(DirectoryReference intermediateDirectory, FileReference output)
		{
			return null;
		}

		/// <summary>
		/// Additional options to provide to UbaObjTool when building for merged modules
		/// </summary>
		public virtual IEnumerable<string> GetMergedModulesAdditionalOptions() => [];

		/// <summary>
		/// Runs the provided tool and argument. Returns the output, using a rexex capture if one is provided
		/// </summary>
		/// <param name="command">Full path to the tool to run</param>
		/// <param name="toolArg">Argument that will be passed to the tool</param>
		/// <param name="expression">null, or a Regular expression to capture in the output</param>
		/// <returns></returns>
		protected static string? RunToolAndCaptureOutput(FileReference command, string toolArg, string? expression = null)
		{
			string processOutput = Utils.RunLocalProcessAndReturnStdOut(command.FullName, toolArg, null);

			if (String.IsNullOrEmpty(expression))
			{
				return processOutput;
			}

			Match m = Regex.Match(processOutput, expression);
			return m.Success ? m.Groups[1].ToString() : null;
		}

		/// <summary>
		/// Runs the provided tool and argument and parses the output to retrieve the version
		/// </summary>
		/// <param name="command">Full path to the tool to run</param>
		/// <param name="versionArg">Argument that will result in the version string being shown (it's ok this is a byproduct of a command that returns an error)</param>
		/// <param name="versionExpression">Regular expression to capture the version. By default we look for four integers separated by periods, with the last two optional</param>
		/// <returns></returns>
		public Version RunToolAndCaptureVersion(FileReference command, string versionArg, string versionExpression = @"(\d+\.\d+(\.\d+)?(\.\d+)?)")
		{
			string? processOutput = RunToolAndCaptureOutput(command, versionArg, versionExpression);

			if (Version.TryParse(processOutput, out Version? toolVersion))
			{
				return toolVersion;
			}

			Logger.LogWarning("Unable to retrieve version from {Command} {Arg}", command, versionArg);

			return new Version(0, 0);
		}
	};
}
