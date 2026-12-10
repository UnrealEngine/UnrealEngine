// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Encapsulates the environment that is used to link object files.
	/// </summary>
	class LinkEnvironment
	{
		/// <summary>
		/// The platform to be compiled/linked for.
		/// </summary>
		public readonly UnrealTargetPlatform Platform;

		/// <summary>
		/// The configuration to be compiled/linked for.
		/// </summary>
		public readonly CppConfiguration Configuration;

		/// <summary>
		/// The architecture that is being compiled/linked (empty string by default)
		/// </summary>
		public UnrealArchitectures Architectures;

		/// <summary>
		/// Gets the Architecture in the normal case where there is a single Architecture in Architectures
		/// </summary>
		public UnrealArch Architecture => Architectures.SingleArchitecture;

		/// <summary>
		/// Root paths for this environment. Used for Clang VFS and UBA
		/// </summary>
		public readonly CppRootPaths RootPaths;

		/// <summary>
		/// On Mac, indicates the path to the target's application bundle
		/// </summary>
		public DirectoryReference? BundleDirectory;

		/// <summary>
		/// The directory to put the non-executable files in (PDBs, import library, etc)
		/// </summary>
		public DirectoryReference? OutputDirectory;

		/// <summary>
		/// Intermediate file directory
		/// </summary>
		public DirectoryReference? IntermediateDirectory;

		/// <summary>
		/// The directory to shadow source files in for syncing to remote compile servers
		/// </summary>
		public DirectoryReference? LocalShadowDirectory = null;

		/// <summary>
		/// The file path for the executable file that is output by the linker.
		/// </summary>
		public List<FileReference> OutputFilePaths = [];

		/// <summary>
		/// Returns the OutputFilePath is there is only one entry in OutputFilePaths
		/// </summary>
		public FileReference OutputFilePath =>
			OutputFilePaths.Count != 1
				? throw new BuildException("Attempted to use LinkEnvironmentConfiguration.OutputFilePath property, but there are multiple (or no) OutputFilePaths. You need to handle multiple in the code that called this (size = {0})", OutputFilePaths.Count)
				: OutputFilePaths[0];

		/// <summary>
		/// List of libraries to link in
		/// </summary>
		public List<FileReference> Libraries = [];

		/// <summary>
		/// A list of additional libraries to link in (using the list of library search paths)
		/// </summary>
		public List<string> SystemLibraries = [];

		/// <summary>
		/// A list of the paths used to find libraries.
		/// </summary>
		public List<DirectoryReference> SystemLibraryPaths = [];

		/// <summary>
		/// A list of libraries to exclude from linking.
		/// </summary>
		public List<string> ExcludedLibraries = [];

		/// <summary>
		/// Paths to add as search paths for runtime libraries
		/// </summary>
		public List<string> RuntimeLibraryPaths = [];

		/// <summary>
		/// A list of additional frameworks to link in.
		/// </summary>
		public List<UEBuildFramework> AdditionalFrameworks = [];

		/// <summary>
		/// The iOS/Mac frameworks to link in
		/// </summary>
		public List<string> Frameworks = [];
		public List<string> WeakFrameworks = [];

		/// <summary>
		/// iOS/Mac resources that should be copied to the app bundle
		/// </summary>
		public List<UEBuildBundleResource> AdditionalBundleResources = [];

		/// <inheritdoc cref="ModuleRules.PublicDelayLoadDLLs"/>
		public List<string> DelayLoadDLLs = [];

		/// <summary>
		/// Per-architecture lists of dependencies for linking to ignore (useful when building for multiple architectures, and a lib only is needed for one architecture), it's up to the Toolchain to use this
		/// </summary>
		public Dictionary<string, HashSet<UnrealArch>> DependenciesToSkipPerArchitecture = [];

		/// <summary>
		/// Additional arguments to pass to the linker.
		/// </summary>
		public string AdditionalArguments = "";

		/// <summary>
		/// True if debug info should be created.
		/// </summary>
		public bool CreateDebugInfo = true;

		/// <summary>
		/// True if runtime symbols files should be generated as a post build step for some platforms.
		/// These files are used by the engine to resolve symbol names of callstack backtraces in logs.
		/// </summary>
		public bool GenerateRuntimeSymbolFiles = true;

		/// <summary>
		/// True if debug symbols that are cached for some platforms should not be created.
		/// </summary>
		public bool DisableSymbolCache = false;

		/// <summary>
		/// True if we're compiling .cpp files that will go into a library (.lib file)
		/// </summary>
		public bool IsBuildingLibrary = false;

		/// <summary>
		/// True if we're compiling a DLL
		/// </summary>
		public bool IsBuildingDLL = false;

		/// <summary>
		/// The method of linking the target uses
		/// </summary>
		public TargetLinkType LinkType;

		/// <summary>
		/// Whether we should compile using the statically-linked CRT. This is not widely supported for the whole engine, but is required for programs that need to run without dependencies.
		/// </summary>
		public bool UseStaticCRT = false;

		/// <summary>
		/// Whether to use the debug CRT in debug configurations
		/// </summary>
		public bool UseDebugCRT = false;

		/// <summary>
		/// True if this is a console application that's being build
		/// </summary>
		public bool IsBuildingConsoleApplication = false;

		/// <summary>
		/// If set, overrides the program entry function on Windows platform.  This is used by the base Unreal
		/// program so we can link in either command-line mode or windowed mode without having to recompile the Launch module.
		/// </summary>
		public string WindowsEntryPointOverride = String.Empty;

		/// <summary>
		/// True if we're building a EXE/DLL target with an import library, and that library is needed by a dependency that
		/// we're directly dependent on.
		/// </summary>
		public bool IsCrossReferenced = false;

		/// <summary>
		/// True if the application we're linking has any exports, and we should be expecting the linker to
		/// generate a .lib and/or .exp file along with the target output file
		/// </summary>
		public bool HasExports = true;

		/// <summary>
		/// True if we're building a .NET assembly (e.g. C# project)
		/// </summary>
		public bool IsBuildingDotNetAssembly = false;

		/// <summary>
		/// The default stack memory size allocation
		/// </summary>
		public int DefaultStackSize = 5000000;

		/// <summary>
		/// The amount of the default stack size to commit initially. Set to 0 to allow the OS to decide.
		/// </summary>
		public int DefaultStackSizeCommit = 0;

		/// <summary>
		/// Wether to link code coverage / tracing libs
		/// </summary>
		public bool CodeCoverage = false;

		/// <summary>
		/// Whether to omit frame pointers or not. Disabling is useful for e.g. memory profiling on the PC
		/// </summary>
		public bool OmitFramePointers = true;

		/// <summary>
		/// Whether to align the loadable segments to 2 MB, so that the code can be mapped with 2 MB pages
		/// </summary>
		public bool AlignSegmentsForHugePages = false;

		/// <summary>
		/// Whether to support edit and continue.  Only works on Microsoft compilers in 32-bit compiles.
		/// </summary>
		public bool SupportEditAndContinue;

		/// <summary>
		/// Whether to use incremental linking or not.
		/// </summary>
		public bool UseIncrementalLinking;

		/// <summary>
		/// Whether to allow the use of LTCG (link time code generation) 
		/// </summary>
		public bool AllowLTCG;

		/// <summary>
		/// Whether to enable Profile Guided Optimization (PGO) instrumentation in this build.
		/// </summary>
		[MemberNotNullWhen(true, nameof(PGOProfileData))]
		public bool PGOProfile { get; set; }

		/// <summary>
		/// Whether to optimize this build with Profile Guided Optimization (PGO).
		/// </summary>
		[MemberNotNullWhen(true, nameof(PGOProfileData))]
		public bool PGOOptimize { get; set; }

		/// <summary>
		/// Platform specific PGO profiling data files. The first entry is the primary (clang .profdata / MSVC .pgd); any remainingentries are the MSVC .pgc count files.
		/// </summary>
		public IReadOnlyList<FileReference>? PGOProfileData;

		/// <summary>
		/// The primary PGO profile-data file
		/// </summary>
		public FileReference PGOProfileFile => PGOProfileData?[0]
			?? throw new BuildException("PGOProfileFile not set when bPGOProfile or bPGOOptimize is enabled. This should never happen.");

		/// <summary>
		/// Whether to request the linker create a map file as part of the build
		/// </summary>
		public bool CreateMapFile;

		/// <summary>
		/// Whether PDB files should be used for Visual C++ builds.
		/// </summary>
		public bool UsePDBFiles;

		/// <summary>
		/// Use Position Independent Executable (PIE). Has an overhead cost
		/// </summary>
		public bool UsePIE = false;

		/// <summary>
		/// Whether to ignore dangling (i.e. unresolved external) symbols in modules
		/// </summary>
		public bool IgnoreUnresolvedSymbols;

		/// <summary>
		/// Set flags for determinstic compiles.
		/// </summary>
		public bool Deterministic;

		/// <summary>
		/// Whether to log detailed timing information
		/// </summary>
		public bool PrintTimingInfo;

		/// <summary>
		/// Package full path (directory + filename) where to store input files used at link time 
		/// Normally used to debug a linker crash for platforms that support it
		/// </summary>
		public string? PackagePath;

		/// <summary>
		/// Directory where to put crash report files for platforms that support it
		/// </summary>
		public string? CrashDiagnosticDirectory;

		/// <summary>
		/// Directory where to put the ThinLTO cache for platforms that support it
		/// </summary>
		public string? ThinLTOCacheDirectory;

		/// <summary>
		/// Arguments that will be applied to prune the ThinLTO cache for platforms that support it.
		/// The arguments will only be applied if ThinLTOCacheDirectory is set.
		/// </summary>
		public string? ThinLTOCachePruningArguments;

		/// <summary>
		/// Bundle version for Mac apps
		/// </summary>
		public string? BundleVersion;

		/// <summary>
		/// When building a dynamic library on Apple platforms, specifies the installed name for other binaries that link against it.
		/// </summary>
		public string? InstallName;

		/// <summary>
		/// A list of the object files to be linked.
		/// </summary>
		public List<FileItem> InputFiles = [];

		/// <summary>
		/// The default resource file to link in to every binary if a custom one is not provided
		/// </summary>
		public List<FileItem> DefaultResourceFiles = [];

		/// <summary>
		/// The default resource file to link in to every dynamic if a custom one is not provided (converted to obj)
		/// </summary>
		public List<FileItem> DefaultConvertedResourceFiles = [];

		/// <summary>
		/// List of functions that should be exported from this module
		/// </summary>
		public List<string> IncludeFunctions = [];

		/// <summary>
		/// Debugger visualizer files to build into debug info for this binary. 
		/// </summary>
		public List<FileItem> DebuggerVisualizerFiles = [];

		/// <summary>
		/// Provides a Module Definition File (.def) to the linker to describe various attributes of a DLL.
		/// Necessary when exporting functions by ordinal values instead of by name.
		/// </summary>
		public string? ModuleDefinitionFile;

		/// <summary>
		/// All the additional properties from the modules linked into this binary
		/// </summary>
		public List<ReceiptProperty> AdditionalProperties = [];

		/// <summary>
		/// List of all of the runtime dependencies.
		/// </summary>
		public List<ModuleRules.RuntimeDependency> RuntimeDependencies = [];

		/// <summary>
		/// Default constructor.
		/// </summary>
		public LinkEnvironment(UnrealTargetPlatform platform, CppConfiguration configuration, UnrealArchitectures architectures)
		{
			Platform = platform;
			Configuration = configuration;
			Architectures = new(architectures);
			RootPaths = new();
		}

		/// <summary>
		/// Copy constructor.
		/// </summary>
		public LinkEnvironment(LinkEnvironment other)
		{
			Platform = other.Platform;
			Configuration = other.Configuration;
			Architectures = other.Architectures;
			LinkType = other.LinkType;
			RootPaths = new(other.RootPaths);
			BundleDirectory = other.BundleDirectory;
			OutputDirectory = other.OutputDirectory;
			IntermediateDirectory = other.IntermediateDirectory;
			LocalShadowDirectory = other.LocalShadowDirectory;
			OutputFilePaths = [.. other.OutputFilePaths];
			RuntimeDependencies.AddRange(other.RuntimeDependencies);
			Libraries.AddRange(other.Libraries);
			SystemLibraries.AddRange(other.SystemLibraries);
			SystemLibraryPaths.AddRange(other.SystemLibraryPaths);
			ExcludedLibraries.AddRange(other.ExcludedLibraries);
			RuntimeLibraryPaths.AddRange(other.RuntimeLibraryPaths);
			RuntimeDependencies.AddRange(other.RuntimeDependencies);
			Frameworks.AddRange(other.Frameworks);
			AdditionalFrameworks.AddRange(other.AdditionalFrameworks);
			WeakFrameworks.AddRange(other.WeakFrameworks);
			AdditionalBundleResources.AddRange(other.AdditionalBundleResources);
			DelayLoadDLLs.AddRange(other.DelayLoadDLLs);
			AdditionalArguments = other.AdditionalArguments;
			CreateDebugInfo = other.CreateDebugInfo;
			GenerateRuntimeSymbolFiles = other.GenerateRuntimeSymbolFiles;
			IsBuildingLibrary = other.IsBuildingLibrary;
			DisableSymbolCache = other.DisableSymbolCache;
			IsBuildingDLL = other.IsBuildingDLL;
			LinkType = other.LinkType;
			UseStaticCRT = other.UseStaticCRT;
			UseDebugCRT = other.UseDebugCRT;
			IsBuildingConsoleApplication = other.IsBuildingConsoleApplication;
			WindowsEntryPointOverride = other.WindowsEntryPointOverride;
			IsCrossReferenced = other.IsCrossReferenced;
			HasExports = other.HasExports;
			IsBuildingDotNetAssembly = other.IsBuildingDotNetAssembly;
			DefaultStackSize = other.DefaultStackSize;
			DefaultStackSizeCommit = other.DefaultStackSizeCommit;
			CodeCoverage = other.CodeCoverage;
			OmitFramePointers = other.OmitFramePointers;
			AlignSegmentsForHugePages = other.AlignSegmentsForHugePages;
			SupportEditAndContinue = other.SupportEditAndContinue;
			UseIncrementalLinking = other.UseIncrementalLinking;
			AllowLTCG = other.AllowLTCG;
			PGOOptimize = other.PGOOptimize;
			PGOProfile = other.PGOProfile;
			PGOProfileData = other.PGOProfileData;
			CreateMapFile = other.CreateMapFile;
			UsePDBFiles = other.UsePDBFiles;
			UsePIE = other.UsePIE;
			IgnoreUnresolvedSymbols = other.IgnoreUnresolvedSymbols;
			Deterministic = other.Deterministic;
			PrintTimingInfo = other.PrintTimingInfo;
			PackagePath = other.PackagePath;
			CrashDiagnosticDirectory = other.CrashDiagnosticDirectory;
			ThinLTOCacheDirectory = other.ThinLTOCacheDirectory;
			ThinLTOCachePruningArguments = other.ThinLTOCachePruningArguments;
			BundleVersion = other.BundleVersion;
			InstallName = other.InstallName;
			InputFiles.AddRange(other.InputFiles);
			DefaultResourceFiles.AddRange(other.DefaultResourceFiles);
			DefaultConvertedResourceFiles.AddRange(other.DefaultConvertedResourceFiles);
			IncludeFunctions.AddRange(other.IncludeFunctions);
			DebuggerVisualizerFiles.AddRange(other.DebuggerVisualizerFiles);
			ModuleDefinitionFile = other.ModuleDefinitionFile;
			AdditionalProperties.AddRange(other.AdditionalProperties);

			foreach (KeyValuePair<string, HashSet<UnrealArch>> pair in other.DependenciesToSkipPerArchitecture)
			{
				DependenciesToSkipPerArchitecture[pair.Key] = [.. pair.Value];
			}
		}

		/// <summary>
		/// Construct a LinkEnvironment from another, and filter it down to only files/dependencies that apply to the given architecture
		/// </summary>
		/// <param name="other">Parent LinkEnvironment to start with that may have been created from multiple architectures (arch1+arch2)</param>
		/// <param name="overrideArchitecture">The single architecture to filter down to</param>
		public LinkEnvironment(LinkEnvironment other, UnrealArch overrideArchitecture)
			: this(other)
		{
			Architectures = new UnrealArchitectures(overrideArchitecture);

			// filter the input files 
			UnrealArchitectureConfig archConfig = UnrealArchitectureConfig.ForPlatform(Platform);
			string intermediateDirPart = archConfig.GetFolderNameForArchitectures(Architectures);
			InputFiles = [.. other.InputFiles.Where(x => x.Location.ContainsName(intermediateDirPart, 0))];

			IntermediateDirectory = new DirectoryReference(other.IntermediateDirectory!.FullName.Replace(
				archConfig.GetFolderNameForArchitectures(other.Architectures),
				archConfig.GetFolderNameForArchitecture(overrideArchitecture),
				StringComparison.Ordinal));

			if (DependenciesToSkipPerArchitecture.Count > 0)
			{
				// add more arrays here?
				Libraries = [.. Libraries.Where(x => !DependenciesToSkipPerArchitecture.ContainsKey(x.FullName) || !DependenciesToSkipPerArchitecture[x.FullName].Contains(Architecture))];
				SystemLibraries = [.. SystemLibraries.Where(x => !DependenciesToSkipPerArchitecture.ContainsKey(x) || !DependenciesToSkipPerArchitecture[x].Contains(Architecture))];
				Frameworks = [.. Frameworks.Where(x => !DependenciesToSkipPerArchitecture.ContainsKey(x) || !DependenciesToSkipPerArchitecture[x].Contains(Architecture))];
				AdditionalFrameworks = [.. AdditionalFrameworks.Where(x => !DependenciesToSkipPerArchitecture.ContainsKey(x.Name) || !DependenciesToSkipPerArchitecture[x.Name].Contains(Architecture))];
				WeakFrameworks = [.. WeakFrameworks.Where(x => !DependenciesToSkipPerArchitecture.ContainsKey(x) || !DependenciesToSkipPerArchitecture[x].Contains(Architecture))];
				AdditionalBundleResources = [.. AdditionalBundleResources.Where(x => x.ResourcePath == null || !DependenciesToSkipPerArchitecture.ContainsKey(x.ResourcePath) || !DependenciesToSkipPerArchitecture[x.ResourcePath].Contains(Architecture))];
				DelayLoadDLLs = [.. DelayLoadDLLs.Where(x => !DependenciesToSkipPerArchitecture.ContainsKey(x) || !DependenciesToSkipPerArchitecture[x].Contains(Architecture))];
			}
		}
	}
}
