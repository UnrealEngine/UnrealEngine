// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Concurrent;
using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Text;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;
using UnrealBuildBase;

// IWYUMode is a mode that can be used to clean up includes in source code. It uses the clang based tool include-what-you-use (IWYU) to figure out what is needed in each .h/.cpp file
// and then cleans up accordingly. This mode can be used to clean up unreal as well as plugins and projects on top of unreal.
// Note, IWYU is not perfect. There are still c++ features not supported so even though it will do a good job cleaning up it might require a little bit of hands on but not much.
// When iwyu for some reason removes includes you want to keep, there are ways to anotate the code. Look at the pragma link below.
// 
// IWYU Github:  https://github.com/include-what-you-use/include-what-you-use 
// IWYU Pragmas: https://github.com/include-what-you-use/include-what-you-use/blob/master/docs/IWYUPragmas.md
// 
// Here are examples of how a commandline could look (using ushell)
// 
//  1. Will build lyra editor target using include-what-you-use.exe instead of clang.exe, and preview how iwyu would update module LyraGame and all the modules depending on it
//  
//   .build target LyraEditor win64 development -- -Mode=IWYU -ModuleToUpdate=LyraGame -UpdateDependents
//   
//  2. Same as 1 but will check out files from p4 and modify them
//  
//   .build target LyraEditor win64 development -- -Mode=IWYU -ModuleToUpdate=LyraGame -UpdateDependents -Write
//   
//  3. Will build and then update all modules that has Lyra/Plugins in its path. Note it will only include modules that are part of LyraEditor target.
// 
//   .build target LyraEditor win64 development -- -Mode=IWYU -PathToUpdate=Lyra/Plugins -Write
//   
//  4. Update Niagara plugins private code (not public api) with preview
// 
//   .build target UnrealEditor win64 development -- -Mode=IWYU -PathToUpdate=Engine/Plugins/FX/Niagara -UpdateOnlyPrivate
//
//  5. Same as 1 but analyzing with include-what-you-use.exe instead of the default Engine/Binaries/<HostPlatform>/WhyInclude/WhyInclude
//
//   set UE_IWYU_USE_INCLUDE_WHAT_YOU_USE=1
//   .build target LyraEditor win64 development -- -Mode=IWYU -ModuleToUpdate=LyraGame -UpdateDependents
//
//  6. Only generates the ISPC headers and writes all the other actions of the target to a yaml file (outdated or not) for UbaCli to run.
//     -ModuleToUpdate/-PathToUpdate are not needed here. Afterwards, run 1 again with -NoCompile to update the files.
//
//   .build target LyraEditor win64 development -- -Mode=IWYU -WriteActionsYaml=d:/LyraEditor.yaml

namespace UnrealBuildTool
{
	/// <summary>
	/// Representing an #include inside a code file.
	/// </summary>
	class IWYUIncludeEntry
	{
		/// <summary>
		/// Full path using forward paths, eg: d:/dev/folder/file.h
		/// </summary>
		public string Full { get; set; } = "";

		/// <summary>
		/// Printable path for actual include. Does not include quotes or angle brackets. eg: folder/file.h
		/// </summary>
		public string Printable { get; set; } = "";

		/// <summary>
		/// All symbols that caused this header to be included.
		/// </summary>
		public List<string> Reasons { get; set; } = [];

		/// <summary>
		/// Reference to file info. Not populated with .iwyu file
		/// </summary>
		public IWYUInfo? Resolved;

		/// <summary>
		/// Decides if printable should be #include quote or angle bracket
		/// </summary>
		public bool System { get; set; }

		/// <summary>
		/// If true #include was found inside a declaration such as a namespace or class/struct/function
		/// </summary>
		public bool InsideDecl { get; set; }

		public bool InPath(string path)
		{
			return Full.StartsWith(path, StringComparison.OrdinalIgnoreCase);
		}
	}

	/// <summary>
	/// Comparer for include entries using full path to compare
	/// </summary>
	class IWYUIncludeEntryFullPathComparer : IEqualityComparer<IWYUIncludeEntry>
	{
		public bool Equals(IWYUIncludeEntry? x, IWYUIncludeEntry? y)
		{
			return x!.Full == y!.Full;
		}

		public int GetHashCode(IWYUIncludeEntry x)
		{
			return x.Full.GetHashCode(StringComparison.Ordinal);
		}
	}

	/// <summary>
	/// Representing a forward declaration inside a code file. eg: class MyClass;
	/// </summary>
	struct IWYUForwardEntry
	{
		/// <summary>
		/// The string to add to the file
		/// </summary>
		public string Printable { get; set; }

		/// <summary>
		/// True if forward declaration has already been seen in the file
		/// </summary>
		public bool Present { get; set; }
	}

	/// <summary>
	/// Representing an include that the code file needs that is missing in the include list
	/// Note, in cpp files it is listing the includes that are in the matching h file
	/// </summary>
	struct IWYUMissingInclude
	{
		/// <summary>
		/// Full path using forward paths, eg: d:/dev/folder/file.h
		/// </summary>
		public string Full { get; set; }

		/// <summary>
		/// The include IWYU recommends adding, with its surrounding quotes or angle brackets
		/// removed. Combine with <see cref="System"/> to rebuild the include directive.
		/// </summary>
		public string Printable { get; set; }

		/// <summary>True if <see cref="Printable"/> should be written as an angle-bracket include.</summary>
		public bool System { get; set; }
	}

	/// <summary>
	/// Representing a file (header or source). Each .iwyu file has a list of these (most of the time only one)
	/// </summary>
	class IWYUInfo
	{
		/// <summary>
		/// Full path of file using forward paths, eg: d:/dev/folder/file.h
		/// </summary>
		public string File { get; set; } = "";

		/// <summary>
		/// Includes that this file needs. This is what iwyu have decided is used.
		/// </summary>
		public List<IWYUIncludeEntry> Includes { get; set; } = [];

		/// <summary>
		/// Forward declarations that this file needs. This is what iwyu have decided is used.
		/// </summary>
		public List<IWYUForwardEntry> ForwardDeclarations { get; set; } = [];

		/// <summary>
		/// Includes seen in the file. This is how it looked like on disk.
		/// </summary>
		public List<IWYUIncludeEntry> IncludesSeenInFile { get; set; } = [];

		/// <summary>
		/// Includes that didnt end up in the Includes list but is needed by the code file
		/// </summary>
		public List<IWYUMissingInclude> MissingIncludes { get; set; } = [];

		/// <summary>
		/// Transitive includes. This is all the includes that someone gets for free when including this file
		/// Note, this is based on what iwyu believes should be in all includes. So it will not look at "seen includes"
		/// and only use its generated list.
		/// </summary>
		public HashSet<string> TransitiveIncludes = [];

		/// <summary>
		/// Transitive includes through the includes the file will actually have after this pass, unlike <see cref="TransitiveIncludes"/> which follows recommendations.
		/// Used to skip an include that another one provides, which only holds if the provider really has it.
		/// </summary>
		public HashSet<string> SeenTransitiveIncludes = [];

		/// <summary>
		/// Forward declarations written along the <see cref="SeenTransitiveIncludes"/> walk.
		/// </summary>
		public HashSet<string> SeenTransitiveForwardDeclarations = [];

		/// <summary>
		/// Full paths of <see cref="Includes"/>; when <see cref="bRewrittenThisPass"/>, a seen include missing from here is about to be deleted.
		/// </summary>
		public HashSet<string> RecommendedIncludePaths = [];

		/// <summary>
		/// True if UpdateFiles will rewrite this file, so its seen includes that are no longer recommended will be removed.
		/// </summary>
		public bool bRewrittenThisPass;

		/// <summary>
		/// True if a rewritten file recommends this one, the only case where <see cref="SeenTransitiveIncludes"/> is read.
		/// </summary>
		public bool bNeedsSeenClosure;

		/// <summary>
		/// Which .iwyu file that produced this info. Note, it might be null for some special cases (like .generated.h files)
		/// </summary>
		public IWYUFile? Source;

		/// <summary>
		/// Module that this file belongs to
		/// </summary>
		public UEBuildModule? Module;

		/// <summary>
		/// Is true if this file was included inside a declaration such as a namespace or class/struct/function
		/// </summary>
		public bool IncludedInsideDecl;

		/// <summary>
		/// Is true if this file ends with .cpp
		/// </summary>
		public bool IsCpp;

		/// <summary>
		/// Is true for a .cpp or a file under a Private folder
		/// </summary>
		public bool IsPrivate => IsCpp || File.Contains("/Private/", StringComparison.Ordinal);
	}

	/// <summary>
	/// This is what include-what-you-use.exe produces for each build. a .iwyu file that is parsed into these instances
	/// </summary>
	class IWYUFile
	{
		/// <summary>
		/// The different headers and source files that was covered by this execution of iwyu.
		/// </summary>
		public List<IWYUInfo> Files { get; set; } = [];

		/// <summary>
		/// Name of .iwyu file
		/// </summary>
		public string? Name;
	}

	/// <summary>
	/// Exception when formatting of file not supported
	/// </summary>
	public class IWYUUnsupportedFormattingException : Exception
	{
		internal IWYUUnsupportedFormattingException(string? message, Exception? exception = null) : base(message, exception)
		{
		}
	}

	/// <summary>
	/// Profiles different unity sizes and prints out the different size and its timings
	/// </summary>
	internal sealed class IWYUMode : IToolMode<IWYUMode>
	{
		public static string Name => "IWYU";
		public static ToolModeOptions Options => ToolModeOptions.XmlConfig | ToolModeOptions.BuildPlatforms | ToolModeOptions.SingleInstance | ToolModeOptions.StartPrefetchingEngine | ToolModeOptions.ShowExecutionTime;
		public static string? BaseLogName => "IWYULog";

		/// <summary>
		/// Will check out files from p4 and write to disk
		/// </summary>
		[CommandLine("-Write")]
		public bool bWrite = false;

		/// <summary>
		/// Update only includes in cpp files and don't touch headers
		/// </summary>
		[CommandLine("-UpdateOnlyPrivate")]
		public bool bUpdateOnlyPrivate = false;

		/// <summary>
		/// Which module to run IWYU on. Will also include all modules depending on this module
		/// </summary>
		[CommandLine("-ModuleToUpdate")]
		public string ModuleToUpdate = "";

		/// <summary>
		/// Which directory to run IWYU on. Will search for modules that has module directory matching this string
		/// If no module is found in -PathToUpdate it handles this for individual files instead.
		/// Note this can be combined with -ModuleToUpdate to double filter
		/// PathToUpdate supports multiple paths using semi colon separation
		/// </summary>
		[CommandLine("-PathToUpdate")]
		public string PathToUpdate = "";

		/// <summary>
		/// Same as PathToUpdate but provide the list of paths in a text file instead.
		/// Add all the desired paths on a separate line
		/// </summary>
		[CommandLine("-PathToUpdateFile")]
		public string PathToUpdateFile = "";

		/// <summary>
		/// Also update modules that are depending on the module we are updating
		/// </summary>
		[CommandLine("-UpdateDependents")]
		public bool bUpdateDependents = false;

		/// <summary>
		/// Will check out files from p4 and write to disk
		/// </summary>
		[CommandLine("-NoP4")]
		public bool bNoP4 = false;

		/// <summary>
		/// Allow files to not add includes if they are transitively included by other includes
		/// </summary>
		[CommandLine("-NoTransitive")]
		public bool bNoTransitiveIncludes = false;

		/// <summary>
		/// Will remove headers that are needed but redundant because they are included through other needed includes
		/// </summary>
		[CommandLine("-RemoveRedundant")]
		public bool bRemoveRedundantIncludes = false;

		/// <summary>
		/// Will skip compiling before updating. Handle with care, this is dangerous since files might not match .iwyu files
		/// </summary>
		[CommandLine("-NoCompile")]
		public bool bNoCompile = false;

		/// <summary>
		/// Builds only the header generating actions (ISPC) and writes every other action to this UbaCli yaml file, outdated or not, then exits.
		/// Run the yaml with UbaCli and then run this mode again with -NoCompile.
		/// </summary>
		[CommandLine("-WriteActionsYaml=")]
		public FileReference? WriteActionsYaml = null;

		/// <summary>
		/// Cuts the makefile down to the actions generating headers (eg. ISPC) and the actions they depend on, so building it only produces the headers.
		/// </summary>
		/// <returns>All the other actions of the target, whether outdated or not</returns>
		static List<LinkedAction> SplitOutHeaderGeneratingActions(TargetDescriptor descriptor, TargetMakefile makefile, ILogger logger)
		{
			List<LinkedAction> actions = makefile.Actions.ConvertAll(x => new LinkedAction(x, descriptor));
			ActionGraph.Link(actions, logger, sort: false);
			List<LinkedAction> prerequisiteActions = ActionGraph.GatherPrerequisiteActions(actions, [.. makefile.OutputItems]);

			HashSet<LinkedAction> headerActions = [];
			Stack<LinkedAction> pending = new(prerequisiteActions.Where(x => x.ProducedItems.Any(y => y.HasExtension(".h"))));
			while (pending.TryPop(out LinkedAction? action))
			{
				if (headerActions.Add(action))
				{
					foreach (LinkedAction prerequisiteAction in action.PrerequisiteActions)
					{
						pending.Push(prerequisiteAction);
					}
				}
			}

			makefile.Actions = [.. headerActions.Select(x => x.Inner)];
			makefile.OutputItems = [.. headerActions.SelectMany(x => x.ProducedItems).Where(x => x.HasExtension(".h"))];
			return [.. prerequisiteActions.Where(x => !headerActions.Contains(x))];
		}

		/// <summary>
		/// Will ignore update check that .iwyu is newer than source files.
		/// </summary>
		[CommandLine("-IgnoreUpToDateCheck")]
		public bool bIgnoreUpToDateCheck = false;

		/// <summary>
		/// If set, this will keep removed includes in #if/#endif scope at the end of updated file.
		/// Applied to non-private headers that are part of the Engine folder.
		/// </summary>
		[CommandLine("-DeprecateTag")]
		private string? HeaderDeprecationTagOverride;

		public string HeaderDeprecationTag
		{
			get
			{
				if (!String.IsNullOrEmpty(HeaderDeprecationTagOverride))
				{
					return HeaderDeprecationTagOverride;
				}
				return EngineIncludeOrderHelper.GetLatestDeprecationDefine();
			}
			set => HeaderDeprecationTagOverride = value;
		}

		/// <summary>
		/// Compare current include structure with how it would look like if iwyu was applied on all files
		/// </summary>
		[CommandLine("-Compare")]
		public bool bCompare = false;

		/// <summary>
		/// For Development only - Will write a toc referencing all .iwyu files. Toc can be used by -ReadToc
		/// </summary>
		[CommandLine("-WriteToc")]
		public bool bWriteToc = false;

		/// <summary>
		/// For Development only - Will read a toc to find all .iwyu files instead of building the code.
		/// </summary>
		[CommandLine("-ReadToc")]
		public bool bReadToc = false;

		/// <summary>
		/// Will print out info about the file in question. Transitive includes etc
		/// </summary>
		[CommandLine("-PrintInfo")]
		public string PrintInfo = "";

		/// <summary>
		/// Export resolved IWYU metadata to a JSON file for external tools.
		/// </summary>
		[CommandLine("-ExportMetadata=")]
		public string? ExportMetadataPath;

		private string? GetModuleToUpdateName(TargetDescriptor descriptor)
		{
			if (!String.IsNullOrEmpty(ModuleToUpdate))
			{
				return ModuleToUpdate;
			}

			if (descriptor.OnlyModuleNames.Count > 0)
			{
				return descriptor.OnlyModuleNames.First();
			}

			return null;
		}

		private static string AdjustModulePathForMatching(string modulePath)
		{
			string newModulePath = modulePath.Replace('\\', '/');
			if (!newModulePath.EndsWith('/'))
			{
				newModulePath += '/';
			}
			return newModulePath;
		}

		/// <summary>
		/// Execute the command
		/// </summary>
		/// <param name="Arguments">Command line arguments</param>
		/// <returns>Exit code</returns>
		/// <param name="Logger"></param>
		[SuppressMessage("Maintainability", "CA1505:Avoid unmaintainable code", Justification = "@TODO Refactor into smaller methods")]
		public async Task<int> ExecuteAsync(CommandLineArguments Arguments, ILogger Logger)
		{
			Arguments.ApplyTo(this);

			Logger.LogInformation($"====================================================");
			Logger.LogInformation("Running IWYU. {PreviewMode}", bWrite ? "" : "(Preview mode. Add -Write to write modifications to files)");
			Logger.LogInformation($"====================================================");

			// Create the build configuration object, and read the settings
			CommandLineArguments buildArguments = Arguments.Append(["-IWYU"]); // Add in case it is not added (it is needed for iwyu toolchain)
			BuildConfiguration buildConfiguration = new();
			XmlConfig.ApplyTo(buildConfiguration);
			buildArguments.ApplyTo(buildConfiguration);
			buildConfiguration.MaxNestedPathLength = 220; // For now since the path is slightly longer

			// Parse all the target descriptors
			List<TargetDescriptor> targetDescriptors = TargetDescriptor.ParseCommandLine(buildArguments, buildConfiguration, Logger);

			if (targetDescriptors.Count != 1)
			{
				Logger.LogError("IWYUMode can only handle command lines that produce one target (Cmdline: {CommandLine})", Arguments);
				return -1;
			}

			targetDescriptors[0].IntermediateEnvironment = UnrealIntermediateEnvironment.IWYU;

			string? moduleToUpdateName = GetModuleToUpdateName(targetDescriptors[0]);

			if (!String.IsNullOrEmpty(moduleToUpdateName))
			{
				foreach (string onlyModuleName in targetDescriptors[0].OnlyModuleNames)
				{
					if (!String.Equals(onlyModuleName, moduleToUpdateName, StringComparison.OrdinalIgnoreCase))
					{
						Logger.LogError("ModuleToUpdate '{ModuleToUpdate}' was not in list of specified modules: {Modules}", moduleToUpdateName, String.Join(", ", targetDescriptors[0].OnlyModuleNames));
						return -1;
					}
				}
			}

			string[] pathToUpdateList = [];
			if (!String.IsNullOrEmpty(PathToUpdate))
			{
				pathToUpdateList = PathToUpdate.Split(";");
			}
			else if (!String.IsNullOrEmpty(PathToUpdateFile))
			{
				pathToUpdateList = await File.ReadAllLinesAsync(PathToUpdateFile);
			}

			if (pathToUpdateList.Length > 0)
			{
				for (int i = 0; i != pathToUpdateList.Length; ++i)
				{
					pathToUpdateList[i] = pathToUpdateList[i].Replace('\\', '/');
				}
			}

			string targetName = $"{targetDescriptors[0].Name}_{targetDescriptors[0].Configuration}_{targetDescriptors[0].Platform}";

			// The value the compile environment gives PLATFORM_HEADER_NAME, needed to resolve includes written with the
			// COMPILED_PLATFORM_HEADER macro family.
			string platformHeaderName = UEBuildPlatform.GetBuildPlatform(targetDescriptors[0].Platform).GetPlatformName();

			// Calculate file paths filter to figure out which files that IWYU will run on
			HashSet<string> validPaths = [];
			Dictionary<string, UEBuildModule> pathToModule = [];
			Dictionary<string, UEBuildModule> nameToModule = [];
			List<string> systemPaths = [];
			{
				using TelemetrySpan _ = UbtTracer.StartActiveSpan("CreatingTargets");
				// Create target to be able to traverse all existing modules
				Logger.LogInformation("Creating BuildTarget for {Target}...", targetName);
				UEBuildTarget target = UEBuildTarget.Create(targetDescriptors[0], buildConfiguration, Logger);
				Logger.LogInformation("Analyzing with {Tool}", IWYUToolChain.s_bUseWhyInclude ? "WhyInclude" : "include-what-you-use");

				if (targetDescriptors[0].Platform.IsInGroup(UnrealPlatformGroup.Microsoft))
				{
					VCEnvironment env = target.Rules.WindowsPlatform.Environment!;
					systemPaths.Add(env.ToolChainDir.FullName.Replace('\\', '/'));
					systemPaths.Add(env.WindowsSdkDir.FullName.Replace('\\', '/'));

					// IWYU always compiles with clang, whose intrinsic headers live in its own resource
					// directory rather than under either of the paths above. Without this they look like
					// engine headers and get suggested directly. ClangResourceDir is only meaningful for
					// a clang compiler, hence the check.
					if (env.Compiler.IsClang())
					{
						systemPaths.Add(env.ClangResourceDir.FullName.Replace('\\', '/'));
					}
				}
				else if (targetDescriptors[0].Platform == UnrealTargetPlatform.Linux)
				{
					// The sysroot holds libc, libc++ and clang's resource directory
					DirectoryReference? baseLinuxPath = new LinuxPlatformSDK(Logger).GetBaseLinuxPathForArchitecture(target.Architectures.SingleArchitecture);
					if (baseLinuxPath != null)
					{
						systemPaths.Add(baseLinuxPath.FullName.Replace('\\', '/'));
					}
				}

				Logger.LogInformation($"Calculating file filter for IWYU...");

				UEBuildModule? ueModuleToUpdate = null;

				// Turn provided module string into UEBuildModule reference
				if (!String.IsNullOrEmpty(moduleToUpdateName))
				{
					ueModuleToUpdate = target.GetModuleByName(moduleToUpdateName);
					if (ueModuleToUpdate == null)
					{
						Logger.LogError("Can't find module with name {ModuleToUpdate}", moduleToUpdateName);
						return -1;
					}
				}

				if (pathToUpdateList.Length == 0 && ueModuleToUpdate == null)
				{
					if (WriteActionsYaml != null)
					{
						// The yaml holds every action of the target whatever the filter, it only matters for the -NoCompile run
						Logger.LogInformation("No -ModuleToUpdate or -PathToUpdate specified. Will only write the actions yaml.");
					}
					else if (String.IsNullOrEmpty(ExportMetadataPath))
					{
						Logger.LogError($"Need to provide -ModuleToUpdate=<modulename> or -PathToUpdate=<partofpath> to run IWYU.");
						return -1;
					}
					else
					{
						// When exporting metadata without a module/path filter, include all modules
						Logger.LogInformation("No -ModuleToUpdate or -PathToUpdate specified. Will analyze all modules for metadata export.");
					}
				}

				int modulesToUpdateCount = 0;
				int modulesSkippedCount = 0;

				// Traverse all modules to figure out which ones should be updated. This is based on -ModuleToUpdate and -PathToUpdate
				List<UEBuildModule> referencedModules = [];
				HashSet<UEBuildModule> ignoreReferencedModules = [];
				foreach (UEBuildBinary binary in target.Binaries)
				{
					foreach (UEBuildModule module in binary.Modules)
					{
						if (ignoreReferencedModules.Add(module))
						{
							referencedModules.Add(module);
							module.GetAllDependencyModules(referencedModules, ignoreReferencedModules, true, false, false);
						}
					}
				}
				foreach (UEBuildModule module in referencedModules)
				{
					nameToModule.TryAdd(module.Name, module);
					foreach (UEBuildModule module2 in module.GetDependencies(true, true))
					{
						nameToModule.TryAdd(module2.Name, module2);
					}
				}

				Queue<UEBuildModule> toUpdateQueue = [];
				HashSet<UEBuildModule> toUpdateHandled = [];
				if (ueModuleToUpdate != null)
				{
					toUpdateQueue.Enqueue(ueModuleToUpdate);
					toUpdateHandled.Add(ueModuleToUpdate);
				}

				foreach (UEBuildModule module in nameToModule.Values)
				{
					string moduleDir = module.ModuleDirectory.FullName.Replace('\\', '/');
					if (!pathToModule.TryAdd(moduleDir, module))
					{
						continue;
					}
					foreach (DirectoryItem additionalDir in module.ModuleDirectories)
					{
						if (additionalDir.Location != module.ModuleDirectory)
						{
							pathToModule.TryAdd(additionalDir.FullName.Replace('\\', '/'), module);
						}
					}

					if (module.Rules.Type != ModuleRules.ModuleType.CPlusPlus)
					{
						continue;
					}

					if (pathToUpdateList.Length > 0)
					{
						bool match = false;
						for (int i = 0; i != pathToUpdateList.Length; ++i)
						{
							match = match || moduleDir.Contains(pathToUpdateList[i], StringComparison.OrdinalIgnoreCase);
						}

						if (match)
						{
							if (toUpdateHandled.Add(module))
							{
								toUpdateQueue.Enqueue(module);
							}
						}
					}
				}

				void AddModuleDirs(UEBuildModule module)
				{
					if (module.Rules.IWYUSupport == IWYUSupport.None)
					{
						++modulesSkippedCount;
						return;
					}

					++modulesToUpdateCount;

					string moduleDir = module.ModuleDirectory.FullName.Replace('\\', '/');

					// When adding to ValidPaths, make sure the Module directory ends in a / so we match the exact folder later
					validPaths.Add(AdjustModulePathForMatching(moduleDir));

					foreach (DirectoryItem additionalDir in module.ModuleDirectories)
					{
						if (additionalDir.Location != module.ModuleDirectory)
						{
							validPaths.Add(AdjustModulePathForMatching(additionalDir.FullName));
						}
					}
				}

				while (toUpdateQueue.Count != 0)
				{
					UEBuildModule module = toUpdateQueue.Dequeue();
					AddModuleDirs(module);

					if (bUpdateDependents)
					{
						foreach (UEBuildModule refModule in module.ReferenceStackParentModules!)
						{
							if (toUpdateHandled.Add(refModule))
							{
								toUpdateQueue.Enqueue(refModule);
							}
						}
					}
				}

				if (validPaths.Count == 0 && pathToUpdateList.Length > 0)
				{
					foreach (string path in pathToUpdateList)
					{
						validPaths.Add(path);
					}
					Logger.LogInformation("Will update files matching {PathToUpdate}. Note, path is case sensitive", PathToUpdate);
				}
				else
				{
					Logger.LogInformation(
						"Will update {ModulesToUpdateCount} module(s) using IWYU. ({ModulesSkippedCount} skipped because of bEnforceIWYU=false)...",
						modulesToUpdateCount,
						modulesSkippedCount);
				}
			}

			Dictionary<string, IWYUInfo> infos = [];
			// Only appended to by the single threaded registration pass below, so a plain list is enough and
			// keeps the order the entries are processed in stable from run to run.
			List<(IWYUInfo, List<IWYUIncludeEntry>)> generatedCppInfos = [];

			using (ISourceFileWorkingSet workingSet = new EmptySourceFileWorkingSet())
			{
				List<string>? tocContent = null;
				int readSuccess = 1;

				if (bReadToc)
				{
					string tocName = targetName + ".txt";
					FileReference tocReference = FileReference.Combine(Unreal.EngineDirectory, "Intermediate", "IWYU", tocName);
					Logger.LogInformation("Reading TOC from {TOCPath}...", tocReference.FullName);
					if (FileReference.Exists(tocReference))
					{
						tocContent = [.. await FileReference.ReadAllLinesAsync(tocReference)];
					}
				}

				if (tocContent == null)
				{
					TargetDescriptor descriptor = targetDescriptors.First();

					// Create the make file that contains all the actions we will use to find .iwyu files.
					Logger.LogInformation($"Creating MakeFile for target...");
					// Use the make file to build unless -NoCompile is set. -WriteActionsYaml builds only the generated headers and writes the rest to the yaml.
					// The dependency cache is mounted while creating the makefile, which knows the target's own intermediate folder (eg. FortniteClientIWYU
					// rather than UnrealClientIWYU for targets with a unique build environment).
					CppDependencyCache? dependencyCache = (!bNoCompile || WriteActionsYaml != null) ? new() : null;

					TargetMakefile makefile;
					try
					{
						makefile = await BuildMode.CreateMakefileAsync(buildConfiguration, descriptor, workingSet, Logger, dependencyCache);
					}
					finally
					{
						SourceFileMetadataCache.SaveAll();
					}

					if (dependencyCache != null)
					{
						// With -WriteActionsYaml the makefile is cut down to the header generating actions, which are the only ones built here
						List<LinkedAction>? actionsForYaml = WriteActionsYaml != null ? SplitOutHeaderGeneratingActions(descriptor, makefile, Logger) : null;
						try
						{
							await BuildMode.BuildAsync([(descriptor, makefile)], buildConfiguration, BuildOptions.None, null, dependencyCache, Logger);
						}
						finally
						{
							dependencyCache.SaveAll();
						}

						if (WriteActionsYaml != null && actionsForYaml != null)
						{
							// Linking the remaining actions on their own drops the dependencies on the headers that were just generated
							ActionGraph.Link(actionsForYaml, Logger);
							ActionGraph.CreateDirectoriesForProducedItems(actionsForYaml);
							await UBAExecutor.WriteActionsYamlAsync(WriteActionsYaml.FullName, actionsForYaml, UBAExecutor.GetAppliedConfig([descriptor]), Logger);
							Logger.LogInformation("Wrote {ActionCount} action(s) to {WriteActionsYaml}", actionsForYaml.Count, WriteActionsYaml);
							Logger.LogInformation("Run {WriteActionsYaml} with UbaCli, then run IWYU mode again with -NoCompile", WriteActionsYaml);
							return 0;
						}
					}

					HashSet<FileItem> outputItems = [];
					if (descriptor.OnlyModuleNames.Count > 0)
					{
						foreach (string onlyModuleName in descriptor.OnlyModuleNames)
						{
							FileItem[]? outputItemsForModule;
							if (!makefile.ModuleNameToOutputItems.TryGetValue(onlyModuleName, out outputItemsForModule))
							{
								throw new BuildException("Unable to find output items for module '{0}'", onlyModuleName);
							}
							outputItems.UnionWith(outputItemsForModule);
						}
					}
					else
					{
						// Use all the output items from the target
						outputItems.UnionWith(makefile.OutputItems);
					}

					tocContent = [];

					foreach (FileItem outputItem in outputItems)
					{
						if (outputItem.Name.EndsWith(".iwyu", StringComparison.Ordinal))
						{
							tocContent.Add(outputItem.AbsolutePath);
						}
					}
				}

				// First parse all iwyu files and add main entry to lookup (that is the last entry in each file)
				Logger.LogInformation("Parsing {IWYUFileCount} .iwyu files...", tocContent.Count);
				using TelemetrySpan parsingIwyu = UbtTracer.StartActiveSpan("ParsingIwyu");

				// Sort the toc to maintain determinism across runs.
				tocContent.Sort(StringComparer.Ordinal);

				IWYUFile?[] parsedFiles = new IWYUFile?[tocContent.Count];
				Parallel2.For(0, tocContent.Count, (index) =>
				{
					string iwyuFilePath = tocContent[index];
					string? jsonContent = File.ReadAllText(iwyuFilePath);
					if (jsonContent == null)
					{
						Logger.LogError("Failed to read file {IWYUFilePath}", iwyuFilePath);
						Interlocked.Exchange(ref readSuccess, 0);
						return;
					}

					try
					{
						IWYUFile? iwyuFile = JsonSerializer.Deserialize<IWYUFile>(jsonContent);
						if (iwyuFile == null)
						{
							Logger.LogError("Failed to deserialize file {IWYUFilePath}", iwyuFilePath);
							Interlocked.Exchange(ref readSuccess, 0);
							return;
						}

						if (iwyuFile.Files.Count == 0)
						{
							Logger.LogError("No files found in {IWYUFilePath}", iwyuFilePath);
							Interlocked.Exchange(ref readSuccess, 0);
							return;
						}

						iwyuFile.Name = iwyuFilePath;
						parsedFiles[index] = iwyuFile;
					}
					catch (Exception e)
					{
						Logger.LogError(e, "Failed to parse json {IWYUFilePath}: {Message} - File will be deleted", iwyuFilePath, e.Message);
						//File.Delete(IWYUFilePath);
						Interlocked.Exchange(ref readSuccess, 0);
						return;
					}
				});

				// Single-threaded for determinism.
				List<IWYUInfo> mainInfos = new(parsedFiles.Length);
				foreach (IWYUFile? parsedFile in parsedFiles)
				{
					if (parsedFile == null)
					{
						continue;
					}

					IWYUInfo mainInfo = parsedFile.Files.Last();
					mainInfo.Source = parsedFile;

					if (infos.TryAdd(mainInfo.File, mainInfo))
					{
						mainInfos.Add(mainInfo);
					}
					else
					{
						Logger.LogWarning("Found {IWYUFilePath} multiple times, keeping first entry", mainInfo.File);
					}
				}
				parsingIwyu.End();

				List<(IWYUInfo mainInfo, List<IWYUInfo> generatedHeaders)> generatedHeadersToFixup = [];

				// Now traverse main infos and find additional infos and fix them up
				Logger.LogInformation($"Adding additional iwyu infos...");

				// Normalizing an info only writes to infos owned by the same .iwyu file, and no two .iwyu files
				// share an info, so this pass is safe to run in parallel. The pass after it is not: it registers
				// infos in Infos and merges include lists between infos owned by different .iwyu files.
				Parallel2.ForEach(mainInfos, (mainInfo) =>
				{
					foreach (IWYUInfo info in mainInfo.Source!.Files)
					{
						info.IsCpp = info.File.EndsWith(".cpp", StringComparison.Ordinal);
						info.Module = GetModule(info.File, pathToModule);

						foreach (IWYUIncludeEntry entry in info.IncludesSeenInFile)
						{
							if (entry.Printable[0] == '<')
							{
								entry.Printable = entry.Printable.Substring(1, entry.Printable.Length - 2);
								entry.System = true;
							}
						}

						if (info == mainInfo)
						{
							break;
						}
					}
				});

				foreach (IWYUInfo mainInfo in mainInfos)
				{
					IWYUFile iwyuFile = mainInfo.Source!;

					IWYUInfo? headerAsMain = null;
					IWYUInfo? headerInCpp = null;
					List<IWYUInfo>? generatedHeaders = null;
					List<IWYUInfo>? generatedSourceFiles = null;

					// Go through all infos in iwyu
					foreach (IWYUInfo info in iwyuFile.Files)
					{
						if (info == mainInfo)
						{
							break;
						}

						bool isCpp = info.IsCpp;
						bool isGeneratedCpp = isCpp && info.File.EndsWith(".gen.cpp", StringComparison.Ordinal);

						if (!isGeneratedCpp && info.File.EndsWith(".ipp", StringComparison.Ordinal))
						{
							isGeneratedCpp = true;
						}

						if (isGeneratedCpp)
						{
							info.Source = iwyuFile;
							generatedSourceFiles ??= [];
							generatedSourceFiles.Add(info);
							continue;
						}

						bool isHeader = !isCpp && info.File.EndsWith(".h", StringComparison.Ordinal);
						bool isGeneratedHeader = isHeader && (info.File.EndsWith(".generated.h", StringComparison.Ordinal) || info.File.EndsWith(".gen.h", StringComparison.Ordinal));

						// Set Source on regular headers so they pass the Source != null check in IsValidForUpdate
						// and get processed by UpdateFile. Generated headers intentionally keep Source null.
						if (isHeader && !isGeneratedHeader)
						{
							info.Source = iwyuFile;
						}

						if (!infos.TryAdd(info.File, info))
						{
							if (isHeader && !isGeneratedHeader)
							{
								headerInCpp = info;
								headerAsMain = infos[info.File];
								continue;
							}
							// TODO: Lots of .inl files here
							//Logger.LogError($"Tried to add file {info.File}");
							//Interlocked.Exchange(ref ReadSuccess, 0);
						}

						if (isGeneratedHeader)
						{
							generatedHeaders ??= [];

							generatedHeaders.Add(info);
						}
					}

					// Fix up main file

					if (!mainInfo.IsCpp && generatedHeaders != null)
					{
						generatedHeadersToFixup.Add((mainInfo!, generatedHeaders!));
					}

					// We want to resolve reference to generated source already here to make sure transitive includes end up correctly
					// .. so we will swap Includes and IncludesSeenInFile
					if (generatedSourceFiles != null)
					{
						foreach (IWYUInfo generatedFile in generatedSourceFiles)
						{
							generatedCppInfos.Add((generatedFile, generatedFile.Includes));

							// Copy instead of aliasing IncludesSeenInFile as later phases mutate it, which would be unsafe.
							generatedFile.Includes = [.. generatedFile.IncludesSeenInFile];
						}
						if (mainInfo.IsCpp)
						{
							List<IWYUIncludeEntry> generatedIncludes = [];
							foreach (IWYUIncludeEntry include in mainInfo.IncludesSeenInFile)
							{
								foreach (IWYUInfo generatedFile in generatedSourceFiles)
								{
									if (include.Full == generatedFile.File)
									{
										include.Resolved = generatedFile;
										generatedIncludes.Add(include);
										break;
									}
								}
							}

							foreach (IWYUIncludeEntry generatedInclude in generatedIncludes)
							{
								bool included = false;
								foreach (IWYUIncludeEntry include in mainInfo.Includes)
								{
									if (include.Full == generatedInclude.Full)
									{
										include.Resolved = generatedInclude.Resolved;
										included = true;
										break;
									}
								}
								if (!included)
								{
									mainInfo.Includes.Add(generatedInclude);
								}
							}
						}
					}

					// This is annoying. But for some reason list of files needed in header can be different
					// based on if it builds standalone or with the cpp file.
					// This should not happen if header is first in include list.
					// What we need to do is to take all includes that are in
					if (mainInfo.IsCpp && headerInCpp != null)
					{
						if (headerInCpp.Includes.Count != headerAsMain!.Includes.Count)
						{
							HashSet<IWYUIncludeEntry> exists = new(mainInfo.Includes, new IWYUIncludeEntryFullPathComparer());
							exists.UnionWith(headerAsMain!.Includes);
							foreach (IWYUIncludeEntry i in headerInCpp.Includes)
							{
								if (!exists.Contains(i))
								{
									// TODO: Note that h and cpp might have different printable include paths since h and cpp are often not in same folder
									mainInfo.Includes.Add(i);
								}
							}
						}
					}
				}

				// Generated headers will never be modified and will keep the includes seen in file.
				// We also add all the includes the generated files have into the owning file
				Parallel2.ForEach(generatedHeadersToFixup, (entry) =>
				{
					IWYUInfo mainInfo = entry.mainInfo;
					List<IWYUInfo> generatedHeaders = entry.generatedHeaders;
					HashSet<IWYUIncludeEntry> exists = new(mainInfo.Includes, new IWYUIncludeEntryFullPathComparer());
					foreach (IWYUInfo generatedHeader in generatedHeaders)
					{
						exists.UnionWith(generatedHeader.IncludesSeenInFile);
					}

					foreach (IWYUInfo generatedHeader in generatedHeaders)
					{
						foreach (IWYUIncludeEntry i in generatedHeader.Includes)
						{
							// Add to exists as we go, otherwise two generated headers wanting the same include both add it.
							if (exists.Add(i))
							{
								mainInfo.Includes.Add(i);
							}
						}

						// Copy rather than alias, for the same reason as the generated source files above.
						generatedHeader.Includes = [.. generatedHeader.IncludesSeenInFile];
					}
				});

				// Something went wrong parsing iwyu files.
				if (readSuccess == 0)
				{
					return -1;
				}

				if (bWriteToc)
				{
					Logger.LogInformation($"Writing TOC that references all .iwyu files ");
					DirectoryReference tocDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Intermediate", "IWYU");
					DirectoryReference.CreateDirectory(tocDir);
					string tocName = targetName + ".txt";
					FileReference tocReference = FileReference.Combine(tocDir, tocName);
					await FileReference.WriteAllLinesAsync(tocReference, tocContent);
				}
			}

			KeyValuePair<string, IWYUIncludeEntry?> GetInfo(string include, string path)
			{
				string fullPath = DirectoryReference.Combine(Unreal.EngineDirectory, path).FullName.Replace('\\', '/');
				IWYUInfo? Out = null;
				if (!infos.TryGetValue(fullPath, out Out))
				{
					return new(include, null);
				}

				IWYUIncludeEntry entry = new();
				entry.Printable = include;
				entry.Full = fullPath;
				entry.Resolved = Out;
				return new(include, entry);
			}

			// Always keep
			// Windows/WindowsHWrapper.h
			// Windows/AllowWindowsPlatformTypes.h
			// Windows/HideWindowsPlatformTypes.h

			Dictionary<string, IWYUIncludeEntry?> specialIncludes = new(
				[
					GetInfo("UObject/ObjectMacros.h", "Source/Runtime/CoreUObject/Public/UObject/ObjectMacros.h"),
					GetInfo("UObject/ScriptMacros.h", "Source/Runtime/CoreUObject/Public/UObject/ScriptMacros.h"),
					GetInfo("VerseInteropUtils.h", "Plugins/Solaris/Source/VerseNative/Public/VerseInteropTypes.h"),
					GetInfo("Containers/ContainersFwd.h", "Source/Runtime/Core/Public/Containers/ContainersFwd.h"),
					GetInfo("Containers/EnumAsByteFwd.h", "Source/Runtime/Core/Public/Containers/EnumAsByteFwd.h"),
					GetInfo("Misc/OptionalFwd.h", "Source/Runtime/Core/Public/Misc/OptionalFwd.h"),
					GetInfo("Templates/SharedPointerFwd.h", "Source/Runtime/Core/Public/Templates/SharedPointerFwd.h"),
					GetInfo("Misc/ExpressionParserTypesFwd.h", "Source/Runtime/Core/Public/Misc/ExpressionParserTypesFwd.h"),
					GetInfo("Misc/NotNull.h", "Source/Runtime/Core/Public/Misc/NotNull.h"),
					GetInfo("UObject/StrongObjectPtrTemplatesFwd.h", "Source/Runtime/Core/Public/UObject/StrongObjectPtrTemplatesFwd.h"),
					GetInfo("Delegates/Delegate.h", "Source/Runtime/Core/Public/Delegates/Delegate.h"),
					GetInfo("Templates/PimplPtr.h", "Source/Runtime/Core/Public/Templates/PimplPtr.h"),
				]
			);

			Dictionary<string, IWYUIncludeEntry?> forwardingHeaders = new()
			{
				{ "TMap", specialIncludes["Containers/ContainersFwd.h"] },
				{ "TSet", specialIncludes["Containers/ContainersFwd.h"] },
				{ "TArray", specialIncludes["Containers/ContainersFwd.h"] },
				{ "TArrayView", specialIncludes["Containers/ContainersFwd.h"] },
				{ "TEnumAsByte", specialIncludes["Containers/EnumAsByteFwd.h"] },
				{ "TOptional", specialIncludes["Misc/OptionalFwd.h"] },
				{ "TSharedPtr", specialIncludes["Templates/SharedPointerFwd.h"] },
				{ "TSharedRef", specialIncludes["Templates/SharedPointerFwd.h"] },
				{ "TWeakPtr", specialIncludes["Templates/SharedPointerFwd.h"] },
				{ "TSharedFromThis", specialIncludes["Templates/SharedPointerFwd.h"] },
				{ "TCompiledToken", specialIncludes["Misc/ExpressionParserTypesFwd.h"] },
				{ "TExpressionToken", specialIncludes["Misc/ExpressionParserTypesFwd.h"] },
				{ "TStrongObjectPtr", specialIncludes["UObject/StrongObjectPtrTemplatesFwd.h"] },
				{ "TNotNull", specialIncludes["Misc/NotNull.h"] },
				{ "TMulticastDelegateRegistration", specialIncludes["Delegates/Delegate.h"] },
				// Has a defaulted template parameter, so a hand-written declaration collides with the real one.
				{ "TPimplPtr", specialIncludes["Templates/PimplPtr.h"] },
			};
			/*
			// Add all .generated.h files as entries in the lookup and explicitly add the includes they have which will never be removed
			Logger.LogInformation($"Generating infos for .generated.h files...");
			if (GeneratedHeaderInfos.Count > 0)
			{
				IWYUIncludeEntry? ObjectMacrosInclude = SpecialIncludes["UObject/ObjectMacros.h"];
				IWYUIncludeEntry? ScriptMacrosInclude = SpecialIncludes["UObject/ScriptMacros.h"];
				IWYUIncludeEntry? VerseInteropUtilsInclude = SpecialIncludes["VerseInteropUtils.h"];

				foreach (string Gen in GeneratedHeaderInfos)
				{
					IWYUInfo GenInfo = new();
					GenInfo.File = Gen;
					if (Gen.EndsWith(".generated.h"))
					{
						if (ObjectMacrosInclude != null)
						{
							GenInfo.IncludesSeenInFile.Add(ObjectMacrosInclude);
							GenInfo.Includes.Add(ObjectMacrosInclude);
						}
						if (ScriptMacrosInclude != null)
						{
							GenInfo.IncludesSeenInFile.Add(ScriptMacrosInclude);
							GenInfo.Includes.Add(ScriptMacrosInclude);
						}
					}
					else
					{
						if (VerseInteropUtilsInclude != null)
						{
							GenInfo.IncludesSeenInFile.Add(VerseInteropUtilsInclude);
							GenInfo.Includes.Add(VerseInteropUtilsInclude);
						}
					}
					Infos.Add(Gen, GenInfo);
				}
			}
			*/
			Logger.LogInformation("Found {IWYUEntryCount} IWYU entries...", infos.Count);

			Logger.LogInformation($"Resolving Includes...");
			using TelemetrySpan resolvingIncludes = UbtTracer.StartActiveSpan("ResolvingIncludes");

			ConcurrentDictionary<IWYUInfo, IWYUInfo> includedInsideDecl = new();
			Dictionary<string, IWYUInfo> skippedHeaders = [];

			Parallel2.ForEach(infos.Values, info =>
			{
				// If KeepAsIs we transfer all "seen includes" into the include list.
				if (info.Module != null && info.Module.Rules.IWYUSupport == IWYUSupport.KeepAsIs)
				{
					foreach (IWYUIncludeEntry entry in info.IncludesSeenInFile)
					{
						// Special hack, we don't want CoreMinimal to be the reason we remove includes transitively
						if (!entry.Printable.Contains("CoreMinimal.h", StringComparison.Ordinal))
						{
							info.Includes.Add(entry);
						}
					}
				}

				if (!info.IsCpp)
				{
					// See if we need to replace forward declarations with includes
					info.ForwardDeclarations.RemoveAll(entry =>
					{
						int lastSpace = entry.Printable.LastIndexOf(' ');
						if (lastSpace == -1)
						{
							throw new BuildException($"{info.Source?.Name} contains ForwardDeclaration that is empty");
						}
						string typeName = entry.Printable.Substring(lastSpace + 1, entry.Printable.Length - lastSpace - 2);
						IWYUIncludeEntry? includeEntry;
						forwardingHeaders.TryGetValue(typeName, out includeEntry);
						if (includeEntry == null)
						{
							return false;
						}
						info.Includes.Add(includeEntry);
						return true;
					});
				}

				// We don't want to mess around with third party includes.. since we can't see the hierarchy we just assumes that they are optimally included
				info.Includes.RemoveAll(entry =>
				{
					return entry.Full.Contains("/ThirdParty/", StringComparison.Ordinal) || IsToolchainInclude(entry, systemPaths);
				});

				foreach (IWYUIncludeEntry entry in info.IncludesSeenInFile)
				{
					if (entry.Full.Contains("/ThirdParty/", StringComparison.Ordinal) || IsToolchainInclude(entry, systemPaths))
					{
						info.Includes.Add(entry);
					}

					if (entry.InsideDecl && infos.TryGetValue(entry.Full, out entry.Resolved))
					{
						// Several files can include the same header inside a declaration. Keep the lowest one for determinism.
						includedInsideDecl.AddOrUpdate(entry.Resolved, info, (_, existing) => String.CompareOrdinal(info.File, existing.File) < 0 ? info : existing);
						info.Includes.Add(entry);
					}

					// We don't want to remove these because they enable includes of windows headers.
					if (entry.Printable.StartsWith("Windows/AllowWindows", StringComparison.Ordinal) ||
						entry.Printable.StartsWith("Windows/HideWindows", StringComparison.Ordinal) ||
						entry.Printable.StartsWith("Windows/WindowsHWrapper.h", StringComparison.Ordinal))
					{
						info.Includes.Add(entry);
					}
				}

				// This is workaround for iwyu bug. If you include STableRow.h you also need SListViewEntry.h
				// Need to fix iwyu bug but also I want the dependency in the code to go away
				IWYUIncludeEntry? sTableRowEntry = null;
				IWYUIncludeEntry? sListViewEntry = null;

				foreach (IWYUIncludeEntry include in info.Includes)
				{
					if (include.Resolved == null)
					{
						if (!infos.TryGetValue(include.Full, out include.Resolved))
						{
							if (!include.Full.Contains(".gen.cpp", StringComparison.Ordinal) &&
								!include.Full.Contains("/ThirdParty/", StringComparison.Ordinal) &&
								!include.Full.Contains("/AutoSDK/", StringComparison.Ordinal) &&
								!include.Full.Contains("/VNI/", StringComparison.Ordinal))
							{
								lock (skippedHeaders)
								{
									if (!skippedHeaders.TryGetValue(include.Full, out include.Resolved))
									{
										IWYUInfo newInfo = new();
										include.Resolved = newInfo;
										newInfo.File = include.Full;
										skippedHeaders.Add(include.Full, newInfo);
									}
								}
							}
						}

						sTableRowEntry ??= include.Printable == "Widgets/Views/STableRow.h" ? include : null;
						sListViewEntry ??= include.Printable == "Widgets/Views/SListView.h" ? include : null;
					}
				}

				if (sTableRowEntry != null && sListViewEntry == null)
				{
					sListViewEntry = new IWYUIncludeEntry() { Full = sTableRowEntry.Full.Replace("STableRow.h", "SListView.h", StringComparison.Ordinal), Printable = "Widgets/Views/SListView.h" };
					info.Includes.Add(sListViewEntry);
					infos.TryGetValue(sListViewEntry.Full, out sListViewEntry.Resolved);
				}
			});

			// Resolving includes inside generated files.
			Parallel2.ForEach(generatedCppInfos, entry =>
			{
				foreach (IWYUIncludeEntry include in entry.Item1.Includes)
				{
					infos.TryGetValue(include.Full, out include.Resolved);
				}
			});
			resolvingIncludes.End();

			using TelemetrySpan parsingSkipped = UbtTracer.StartActiveSpan("ParsingSkippedHeaders");
			int infosCount = infos.Count;
			Logger.LogInformation($"Parsing included headers not supporting being compiled...");
			ParseSkippedHeaders(skippedHeaders, infos, pathToModule, nameToModule, platformHeaderName);
			Logger.LogInformation("Added {IWYUEntryCount} more read-only IWYU entries...", infos.Count - infosCount);

			foreach ((IWYUInfo info, IWYUInfo from) in includedInsideDecl.OrderBy(kvp => kvp.Key.File, StringComparer.Ordinal))
			{
				if (info.IncludesSeenInFile.Count != 0)
				{
					Logger.LogWarning("{IWYUFilePath} - Included inside declaration in {FromIWYUFilePath} but has includes itself.", info.File, from.File);
				}
			}
			parsingSkipped.End();

			// Must finish for every file first; the seen walk reads this state on each file it crosses.
			Parallel2.ForEach(infos.Values, info =>
			{
				// Resolve every seen include; an unresolved entry ends the seen walk.
				foreach (IWYUIncludeEntry seen in info.IncludesSeenInFile)
				{
					if (seen.Resolved == null)
					{
						infos.TryGetValue(seen.Full, out seen.Resolved);
					}
				}

				info.bRewrittenThisPass = WillBeRewritten(info, validPaths);
				info.RecommendedIncludePaths.EnsureCapacity(info.Includes.Count);
				foreach (IWYUIncludeEntry recommended in info.Includes)
				{
					info.RecommendedIncludePaths.Add(recommended.Full);
				}
			});

			// The seen closure is costly per file, so only build it where UpdateFile will read it.
			Parallel2.ForEach(infos.Values, info =>
			{
				if (!info.bRewrittenThisPass)
				{
					return;
				}
				foreach (IWYUIncludeEntry recommended in info.Includes)
				{
					recommended.Resolved?.bNeedsSeenClosure = true;
				}
			});

			Logger.LogInformation($"Generating transitive include lists and forward declaration lists...");
			using (TelemetrySpan generateTransitive = UbtTracer.StartActiveSpan("GenerateTransitiveIncludeLists"))
			{
				Parallel2.ForEach(infos.Values, info =>
				{
					info.TransitiveIncludes.EnsureCapacity(300);
					CalculateTransitive(info, info, info.TransitiveIncludes, null, false, false);
					if (info.bNeedsSeenClosure)
					{
						CalculateTransitive(info, info, info.SeenTransitiveIncludes, info.SeenTransitiveForwardDeclarations, true, true);
					}
				});
			}

			// Promote missing includes. This has to run after the transitive lists exist, because it skips
			// an include that the file already gets transitively.
			Logger.LogInformation($"Promoting missing includes...");
			using (TelemetrySpan promoteMissing = UbtTracer.StartActiveSpan("PromoteMissingIncludes"))
			{
				Parallel2.ForEach(infos.Values, info =>
				{
					foreach (IWYUMissingInclude missingInclude in info.MissingIncludes)
					{
						if (info.TransitiveIncludes.Contains(missingInclude.Full))
						{
							continue;
						}
						if (infos.TryGetValue(missingInclude.Full, out IWYUInfo? value) && value.Module != null)
						{
							// Prefer the public include IWYU already computed.
							if (!String.IsNullOrEmpty(missingInclude.Printable))
							{
								IWYUIncludeEntry entry = new() { Full = missingInclude.Full, Printable = missingInclude.Printable, System = missingInclude.System, Resolved = value, };
								info.Includes.Add(entry);
							}
							else
							{
								// Fallback for older .iwyu data that predates the Printable field.
								string fixedPath = value.File.Replace('/', '\\');
								foreach (DirectoryReference? dir in value.Module.PublicIncludePaths.Union(value.Module.PrivateIncludePaths).Union(value.Module.PublicSystemIncludePaths))
								{
									if (fixedPath.StartsWith(dir.FullName, StringComparison.Ordinal))
									{
										string printable = value.File.Substring(dir.FullName.Length + 1);
										IWYUIncludeEntry entry = new() { Full = missingInclude.Full, Printable = printable, System = false, Resolved = value, };
										info.Includes.Add(entry);
										break;
									}
								}
							}
						}
					}
				});
			}

			// If we have built .gen.cpp it means that it is not inlined in another cpp file
			// And we need to promote the includes needed to the header since we can never modify the .gen.cpp file
			Logger.LogInformation($"Transferring needed includes from .gen.cpp to owning file...");

			// Calculate transitive includes for .gen.cpp/ipp files because they are not in Infos.Values list.
			// This walks the include lists of the infos it reaches, so it has to be complete before the
			// promotion below starts appending to them.
			Parallel2.ForEach(generatedCppInfos, entry =>
			{
				IWYUInfo generatedCpp = entry.Item1;
				generatedCpp.TransitiveIncludes.EnsureCapacity(10);
				CalculateTransitive(generatedCpp, generatedCpp, generatedCpp.TransitiveIncludes, null, false, false);
			});

			// Single threaded for determinism: every generated source file inlined into the same cpp resolves to that one cpp.
			foreach ((IWYUInfo generatedCpp, List<IWYUIncludeEntry> neededIncludes) in generatedCppInfos)
			{
				IWYUInfo? includerInfo = null;

				// If there is only one file in .iwyu it means that .gen.cpp was compiled separately
				// And we need to make sure IncluderInfo has all the includes the generated cpp file needs
				if (generatedCpp.Source!.Files.Count == 1)
				{
					int nameStart = generatedCpp.File.LastIndexOf('/');
					string headerName = generatedCpp.File.Substring(nameStart + 1, generatedCpp.File.Length - nameStart - ".gen.cpp".Length) + "h";
					foreach (IWYUIncludeEntry include in generatedCpp.Includes)
					{
						nameStart = include.Full.LastIndexOf('/');
						string includeName = include.Full.Substring(nameStart + 1);
						if (headerName == includeName)
						{
							infos.TryGetValue(include.Full, out includerInfo);
							break;
						}
					}

					if (includerInfo == null)
					{
						continue;
					}
				}
				else // this .gen.cpp is inlined in a cpp..
				{
					includerInfo = generatedCpp.Source.Files.FirstOrDefault(i => i.File.Contains(".cpp", StringComparison.Ordinal) && !i.File.Contains(".gen", StringComparison.Ordinal));

					if (includerInfo == null)
					{
						continue;
					}
				}

				foreach (IWYUIncludeEntry include in neededIncludes)
				{
					// If file included by .gen.cpp (or file .gen.cpp is inlined into) does not see needed include, then we need to add it
					if (includerInfo.TransitiveIncludes.Contains(include.Full))
					{
						continue;
					}

					bool isExcluded = include.Full.Contains("/ThirdParty/", StringComparison.Ordinal) || IsToolchainInclude(include, systemPaths);
					if (!isExcluded)
					{
						if (include.Resolved == null)
						{
							infos.TryGetValue(include.Full, out include.Resolved);
						}
						includerInfo.Includes.Add(include);
					}
				}
			}

			if (!String.IsNullOrEmpty(PrintInfo))
			{
				PrintInfo = PrintInfo.Replace('\\', '/');
				bool found = false;
				// Sort for determinism.
				foreach (IWYUInfo info in infos.Values.OrderBy(info => info.File, StringComparer.Ordinal))
				{
					if (info.File.Contains(PrintInfo, StringComparison.OrdinalIgnoreCase))
					{
						Logger.LogInformation("--- {IWYUFilePath} ---", info.File);
						Logger.LogInformation($"  Transitive includes");
						foreach (string transitiveInclude in info.TransitiveIncludes.Order(StringComparer.Ordinal))
						{
							Logger.LogInformation("    {TransitiveInclude}", transitiveInclude);
						}
						found = true;
					}
				}
				if (found)
				{
					return 0;
				}

				Logger.LogError("PrintInfo file not found ({PrintInfoPath})", PrintInfo);
				return 1;
			}

			if (!String.IsNullOrEmpty(ExportMetadataPath))
			{
				using TelemetrySpan exportEvent = UbtTracer.StartActiveSpan("ExportMetadata");
				ExportMetadata(ExportMetadataPath, infos, nameToModule, systemPaths, targetDescriptors[0], HeaderDeprecationTag);
				Logger.LogInformation("Exported IWYU metadata to {Path}", Path.GetFullPath(ExportMetadataPath));

				// If only exporting metadata (no -Write or -Compare), skip the update/compare step
				if (!bWrite && !bCompare)
				{
					return 0;
				}
			}

			if (bCompare)
			{
				using TelemetrySpan compareFiles = UbtTracer.StartActiveSpan("CompareFiles");
				return CompareFiles(infos, validPaths, pathToModule, nameToModule, platformHeaderName, Logger);
			}
			else
			{
				using TelemetrySpan updateFiles = UbtTracer.StartActiveSpan("UpdateFiles");
				return UpdateFiles(infos, validPaths, platformHeaderName, Logger);
			}
		}

		static UEBuildModule? GetModule(string file, Dictionary<string, UEBuildModule> pathToModule)
		{
			string filePath = file;
			while (true)
			{
				int lastIndexOfSlash = filePath.LastIndexOf('/');
				if (lastIndexOfSlash == -1)
				{
					break;
				}

				filePath = filePath.Substring(0, lastIndexOfSlash);
				UEBuildModule? module;
				if (pathToModule.TryGetValue(filePath, out module))
				{
					return module;
				}
			}
			return null;
		}

		static string? GetFullName(string include, string from, UEBuildModule? module, Dictionary<string, UEBuildModule> nameToModule, HashSet<UEBuildModule>? visited = null)
		{
			if (module == null)
			{
				return null;
			}
			foreach (DirectoryReference? dir in module.PublicIncludePaths.Union(module.PrivateIncludePaths).Union(module.PublicSystemIncludePaths))
			{
				FileReference fileReference = FileReference.Combine(dir, include);
				FileItem fileItem = FileItem.GetItemByFileReference(fileReference);
				if (fileItem.Exists)
				{
					return fileItem.Location.FullName.Replace('\\', '/');
				}
			}

			bool nested = visited != null;

			if (!nested)
			{
				FileReference fileReference = FileReference.Combine(new FileReference(from).Directory, include);
				FileItem fileItem = FileItem.GetItemByFileReference(fileReference);
				if (fileItem.Exists)
				{
					return fileItem.Location.FullName.Replace('\\', '/');
				}
			}

			foreach (string? publicModule in module.Rules.PublicDependencyModuleNames.Union(module.Rules.PublicIncludePathModuleNames).Union(module.Rules.PrivateIncludePathModuleNames).Union(module.Rules.PrivateDependencyModuleNames))
			{
				UEBuildModule? dependencyModule;
				if (nameToModule.TryGetValue(publicModule, out dependencyModule))
				{
					if (visited == null)
					{
						visited = [module, dependencyModule];
					}
					else if (!visited.Add(dependencyModule))
					{
						continue;
					}

					string? str = GetFullName(include, from, dependencyModule, nameToModule, visited);
					if (str != null)
					{
						return str;
					}
				}
			}

			if (!nested)
			{
				// This should only show system includes..
				//Console.WriteLine($"Can't resolve {Include} from module {Module.Name}");
			}

			return null;
		}

		/// <summary>
		/// The C standard library headers, from https://en.cppreference.com/c/header. Code is entitled to include
		/// any of these directly, so they are not toolchain private even though the compiler ships several of them
		/// in the same directory as its own intrinsics. Names the current compiler does not ship never match, which
		/// is why this tracks the standard rather than the contents of a particular compiler release.
		/// </summary>
		private static readonly HashSet<string> s_cStandardLibraryHeaders = new(StringComparer.OrdinalIgnoreCase)
		{
			"assert.h", "complex.h", "ctype.h", "errno.h", "fenv.h", "float.h", "inttypes.h", "iso646.h",
			"limits.h", "locale.h", "math.h", "setjmp.h", "signal.h", "stdalign.h", "stdarg.h", "stdatomic.h",
			"stdbit.h", "stdbool.h", "stdckdint.h", "stddef.h", "stdint.h", "stdio.h", "stdlib.h", "stdmchar.h",
			"stdnoreturn.h", "string.h", "tgmath.h", "threads.h", "time.h", "uchar.h", "wchar.h", "wctype.h",
		};

		/// <summary>
		/// True if an include belongs to the toolchain rather than to the code being analysed, and so should be left
		/// exactly as the file already has it rather than being suggested or removed.
		/// </summary>
		private static bool IsToolchainInclude(IWYUIncludeEntry entry, List<string> systemPaths)
		{
			// Judged on the include as it would be written. A mapping can point a use whose symbol resolves inside
			// the toolchain at a first party header, and that suggestion is ours to manage.
			if (!entry.System)
			{
				return false;
			}

			if (s_cStandardLibraryHeaders.Contains(Path.GetFileName(entry.Full)))
			{
				return false;
			}

			return systemPaths.Any(systemPath => entry.InPath(systemPath));
		}

		/// <summary>
		/// Expands an include written with the COMPILED_PLATFORM_HEADER macro family into the paths it can name.
		/// Returns an empty array if the include does not use one of those macros.
		/// PLATFORM_IS_EXTENSION is not known here, so both the non-extension form and the platform extension form are
		/// returned, non-extension first. Callers should use the first one that resolves to a file that exists.
		/// See COMPILED_PLATFORM_HEADER in Runtime/Core/Public/HAL/PreprocessorHelpers.h.
		/// </summary>
		internal static string[] GetCompiledPlatformHeaderCandidates(ReadOnlySpan<char> includeSpan, string platformHeaderName)
		{
			const string MacroName = "COMPILED_PLATFORM_HEADER";
			int macroIndex = includeSpan.IndexOf(MacroName);
			if (macroIndex == -1)
			{
				return [];
			}

			ReadOnlySpan<char> macroSpan = includeSpan.Slice(macroIndex + MacroName.Length);
			int open = macroSpan.IndexOf('(');
			int close = macroSpan.IndexOf(')');
			if (open == -1 || close < open)
			{
				return [];
			}

			ReadOnlySpan<char> variant = macroSpan.Slice(0, open).Trim();
			ReadOnlySpan<char> arguments = macroSpan.Slice(open + 1, close - open - 1);

			// COMPILED_PLATFORM_HEADER(Suffix) -> "Platform/PlatformSuffix" or "PlatformSuffix"
			if (variant.IsEmpty)
			{
				ReadOnlySpan<char> suffix = arguments.Trim();
				return [$"{platformHeaderName}/{platformHeaderName}{suffix}", $"{platformHeaderName}{suffix}"];
			}

			// COMPILED_PLATFORM_HEADER_GENERATED(Suffix) -> "PlatformSuffix", never in a directory
			if (variant.SequenceEqual("_GENERATED"))
			{
				return [$"{platformHeaderName}{arguments.Trim()}"];
			}

			// COMPILED_PLATFORM_HEADER_WITH_PREFIX(Prefix, Suffix) -> "Prefix/Platform/PlatformSuffix" or "Prefix/PlatformSuffix"
			if (variant.SequenceEqual("_WITH_PREFIX"))
			{
				int comma = arguments.IndexOf(',');
				if (comma == -1)
				{
					return [];
				}
				ReadOnlySpan<char> prefix = arguments.Slice(0, comma).Trim();
				ReadOnlySpan<char> suffix = arguments.Slice(comma + 1).Trim();
				return [$"{prefix}/{platformHeaderName}/{platformHeaderName}{suffix}", $"{prefix}/{platformHeaderName}{suffix}"];
			}

			return [];
		}

		static void ParseSkippedHeaders(Dictionary<string, IWYUInfo> skippedHeaders, Dictionary<string, IWYUInfo> infos, Dictionary<string, UEBuildModule> pathToModule, Dictionary<string, UEBuildModule> nameToModule, string platformHeaderName)
		{
			foreach (KeyValuePair<string, IWYUInfo> kvp in skippedHeaders)
			{
				infos.Add(kvp.Key, kvp.Value);
			}
			while (true)
			{
				Dictionary<string, IWYUInfo> newSkippedHeaders = [];
				Parallel2.ForEach(skippedHeaders.Values, info =>
				{
					info.Module = GetModule(info.File, pathToModule);

					bool hasIncludeGuard = false;
					int ifCount = 0;
					int skipDepth = 0; // > 0 means we're inside a known-false #if block
					string[] lines = File.ReadAllLines(info.File);
					foreach (string line in lines)
					{
						ReadOnlySpan<char> lineSpan = line.AsSpan().TrimStart();
						if (lineSpan.Length == 0 || lineSpan[0] != '#')
						{
							continue;
						}
						lineSpan = lineSpan.Slice(1).TrimStart();
						if (lineSpan.StartsWith("if"))
						{
							// Include guards are special
							if (!hasIncludeGuard)
							{
								if (lineSpan.StartsWith("ifndef ") && lineSpan.EndsWith("_H"))
								{
									hasIncludeGuard = true;
									continue;
								}
							}

							if (skipDepth > 0)
							{
								// Already skipping — just track nesting depth
								skipDepth++;
							}
							else
							{
								// Check if this is a known-false condition
								ReadOnlySpan<char> condition = lineSpan.StartsWith("if ") ? lineSpan.Slice(3).TrimStart()
									: lineSpan.StartsWith("ifdef ") ? lineSpan.Slice(6).TrimStart()
									: [];

								if (condition.Length > 0 &&
									(condition.SequenceEqual("0") ||
									 condition.StartsWith("UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_")))
								{
									skipDepth = 1;
								}
							}
							++ifCount;
						}
						else if (lineSpan.StartsWith("endif"))
						{
							if (skipDepth > 0)
							{
								skipDepth--;
							}
							--ifCount;
						}
						else if (lineSpan.StartsWith("include"))
						{
							if (skipDepth > 0)
							{
								continue; // Inside a known-false #if block — skip this include
							}
							ReadOnlySpan<char> includeSpan = lineSpan.Slice("include".Length).TrimStart();
							char leadingIncludeChar = includeSpan[0];
							bool isSystemInclude = leadingIncludeChar == '<';
							string[] candidates;
							if (leadingIncludeChar == '"' || isSystemInclude)
							{
								ReadOnlySpan<char> start = includeSpan.Slice(1);
								int endIndex = start.IndexOf(isSystemInclude ? '>' : '"');
								ReadOnlySpan<char> fileSpan = start.Slice(0, endIndex);
								candidates = [fileSpan.ToString()];
							}
							else
							{
								// Platform headers are included through a macro, and dropping those includes here
								// truncates the include graph of every file above them.
								candidates = GetCompiledPlatformHeaderCandidates(includeSpan, platformHeaderName);
							}

							foreach (string include in candidates)
							{
								string? file = GetFullName(include, info.File, info.Module, nameToModule);
								if (file == null)
								{
									continue;
								}

								IWYUInfo? includeInfo;
								lock (infos)
								{
									if (!infos.TryGetValue(file, out includeInfo))
									{
										if (!skippedHeaders.TryGetValue(file, out includeInfo))
										{
											includeInfo = new();
											includeInfo.File = file;
											newSkippedHeaders.Add(file, includeInfo);
											infos.Add(file, includeInfo);
										}
									}
								}
								if (includeInfo != null)
								{
									IWYUIncludeEntry entry = new();
									entry.Full = file;
									entry.Printable = include;
									entry.System = isSystemInclude;
									entry.Resolved = includeInfo;
									info.IncludesSeenInFile.Add(entry);
									info.Includes.Add(entry);
								}
								break;
							}
						}
					}
				});
				if (newSkippedHeaders.Count == 0)
				{
					return;
				}
				skippedHeaders = newSkippedHeaders;
			}
		}

		/// <summary>
		/// True if UpdateFiles will rewrite this file.
		/// Shared by UpdateFile and the transitive pre-pass, which must agree on which files lose their unrecommended includes.
		/// </summary>
		bool WillBeRewritten(IWYUInfo info, HashSet<string> validPaths)
		{
			if (!IsValidForUpdate(info, validPaths, true))
			{
				return false;
			}

			// If we only want to update private files we early out for non-private headers
			return info.IsPrivate || !(bUpdateOnlyPrivate || info.Module?.Rules.IWYUSupport == IWYUSupport.KeepPublicAsIsForNow);
		}

		static bool IsValidForUpdate(IWYUInfo info, HashSet<string> validPaths, bool obeyModuleRules)
		{
			if (info.Source == null) // .generated.h is also in this list, ignore them
			{
				return false;
			}

			if (obeyModuleRules && info.Module?.Rules.IWYUSupport != IWYUSupport.Full)
			{
				return false;
			}

			// There are some codegen files with this name
			if (info.File.Contains(".gen.h", StringComparison.Ordinal))
			{
				return false;
			}

			// Skip ThirdParty files if there is a thirdparty sub folder inside a module
			if (info.File.Contains("/ThirdParty/", StringComparison.Ordinal))
			{
				return false;
			}

			// Filter out files
			foreach (string validPath in validPaths)
			{
				if (info.File.Contains(validPath, StringComparison.Ordinal))
				{
					return true;
				}
			}
			return false;
		}

		[SuppressMessage("Maintainability", "CA1505:Avoid unmaintainable code", Justification = "@TODO Refactor into smaller methods")]
		int UpdateFiles(Dictionary<string, IWYUInfo> infos, HashSet<string> validPaths, string platformHeaderName, ILogger logger)
		{
			SortedDictionary<string, List<string>>? sortedLog = null;
			if (!bWrite)
			{
				sortedLog = [];
			}

			List<ValueTuple<IWYUInfo, List<string>>> updatedFiles = []; // <FilePath>, <NewLines>
			HashSet<IWYUFile> skippedFiles = [];
			int outOfDateCount = 0;

			// Totals over the updated files, logged as a summary after the parse.
			int statHeadersUpdated = 0;
			int statCppsUpdated = 0;
			int statIncludesAdded = 0;
			int statIncludesRemoved = 0;
			int statIncludesRemovedTransitive = 0;
			int statForwardDeclarationsAdded = 0;

			logger.LogInformation($"Updating code files (in memory)...");

			uint filesParseCount = 0;
			int processSuccess = 1;

			void UpdateFile(IWYUInfo info)
			{
				if (!WillBeRewritten(info, validPaths))
				{
					return;
				}

				bool isCpp = info.IsCpp;
				bool isInternal = info.File.Contains("/Internal/", StringComparison.Ordinal);

				Interlocked.Increment(ref filesParseCount);

				string matchingH = "";
				if (isCpp)
				{
					int lastSlash = info.File.LastIndexOf('/') + 1;
					matchingH = info.File.Substring(lastSlash, info.File.Length - lastSlash - 4) + ".h";
				}

				Dictionary<string, string> transitivelyIncluded = [];
				SortedSet<string> cleanedupIncludes = [];
				SortedSet<string> forwardDeclarationsToAdd = [];

				// Includes still going to be written; only these may excuse another, so nothing is skipped in favor of a header that is itself skipped.
				// A suppressed include is covered by whichever live include excused it, since that include's closure contains its own.
				HashSet<string> liveIncludePaths = [];
				foreach (IWYUIncludeEntry recommended in info.Includes)
				{
					bool bSkipped = info.File == recommended.Full || (isCpp && recommended.Full.EndsWith(".generated.h", StringComparison.Ordinal));
					if (!bSkipped)
					{
						liveIncludePaths.Add(recommended.Full);
					}
				}

				foreach (IWYUIncludeEntry include in info.Includes)
				{
					// We never remove header with name matching cpp
					string nameWithoutPath = include.Printable;
					int lastSlash = nameWithoutPath.LastIndexOf('/');
					if (lastSlash != -1)
					{
						nameWithoutPath = nameWithoutPath.Substring(lastSlash + 1);
					}

					if (isCpp && include.Full.EndsWith(".generated.h", StringComparison.Ordinal))
					{
						continue;
					}

					string quotedPrintable = include.System ? $"<{include.Printable}>" : $"\"{include.Printable}\"";

					bool keep = true;
					if (info.File == include.Full) // Sometimes IWYU outputs include to the same file if .gen.cpp is inlined and includes file with slightly different path. just skip those
					{
						keep = false;
					}
					else if (isCpp && matchingH == nameWithoutPath)
					{
						keep = true;
					}
					else if (!bNoTransitiveIncludes)
					{
						foreach (IWYUIncludeEntry include2 in info.Includes)
						{
							if (include2.Resolved != null && include2.Full != include.Full
								&& liveIncludePaths.Contains(include2.Full))
							{
								string key = include.Full;
								if (include2.Resolved.SeenTransitiveIncludes!.Contains(key))
								{
									if (sortedLog != null)
									{
										// HashSet drops the provenance chain; the immediate includer is enough for the diagnostic log.
										transitivelyIncluded.TryAdd(quotedPrintable, include2.Printable);
									}

									keep = false;
									liveIncludePaths.Remove(include.Full);
									break;
								}
							}
						}
					}
					if (keep)
					{
						cleanedupIncludes.Add(quotedPrintable);
					}
				}

				// We don't remove seen includes that are redundant because they are included through other includes that are needed.
				if (!bRemoveRedundantIncludes)
				{
					List<string> toReadd = [];
					foreach (IWYUIncludeEntry seen in info.IncludesSeenInFile)
					{
						string quotedPrintable = seen.System ? $"<{seen.Printable}>" : $"\"{seen.Printable}\"";
						if (!cleanedupIncludes.Contains(quotedPrintable) && info.TransitiveIncludes.Contains(seen.Full))
						{
							cleanedupIncludes.Add(quotedPrintable);
						}
					}
				}

				// Ignore forward declarations for cpp files. They are very rarely needed and we let the user add them manually instead
				if (!isCpp)
				{
					foreach (IWYUForwardEntry forwardDeclaration in info.ForwardDeclarations)
					{
						bool add = forwardDeclaration.Present == false;
						if (!bNoTransitiveIncludes)
						{
							foreach (IWYUIncludeEntry include2 in info.Includes)
							{
								if (include2.Resolved != null && include2.Resolved.SeenTransitiveForwardDeclarations.Contains(forwardDeclaration.Printable))
								{
									add = false;
									break;
								}
							}
						}
						if (add)
						{
							forwardDeclarationsToAdd.Add(forwardDeclaration.Printable);
						}
					}
				}

				// Read all lines of the header/source file
				string[] existingLines = File.ReadAllLines(info.File);

				if (existingLines.Length > 1 && existingLines[0].Contains("automatically generated", StringComparison.Ordinal))
				{
					return;
				}

				SortedDictionary<string, string> linesToRemove = [];
				SortedSet<string> includesToAdd = [.. cleanedupIncludes];

				bool hasIncludes = false;
				string? firstForwardDeclareLine = null;

				HashSet<string> seenIncludes = [];
				foreach (IWYUIncludeEntry seenInclude in info.IncludesSeenInFile)
				{
					if (seenInclude.Printable.EndsWith(".ipp", StringComparison.Ordinal)) // Abuse this to make sure we never remove .ipp includes
					{
						includesToAdd.Remove($"\"{seenInclude.Printable}\"");
						continue;
					}

					if (seenInclude.System)
					{
						seenIncludes.Add($"<{seenInclude.Printable}>");
					}
					else
					{
						seenIncludes.Add($"\"{seenInclude.Printable}\"");
					}
				}

				bool forceKeepScope = false;
				bool errorOnMoreIncludes = false;
				int lineIndex = -1;

				// This makes sure that we have at least HAL/Platform.h included if the file contains XXX_API
				bool containsApi = false;
				bool lookForApi = false;
				if (info.Includes.Count == 0)
				{
					foreach (IWYUMissingInclude missing in info.MissingIncludes)
					{
						lookForApi = lookForApi || missing.Full.Contains("Definitions.h", StringComparison.Ordinal);
					}
				}

				int includeCounter = 0;
				// Traverse all lines in file and figure out which includes that should be added or removed
				foreach (string line in existingLines)
				{
					++lineIndex;

					ReadOnlySpan<char> lineSpan = line.AsSpan().Trim();
					bool startsWithHash = lineSpan.Length > 0 && lineSpan[0] == '#';
					if (startsWithHash)
					{
						lineSpan = lineSpan.Slice(1).TrimStart();
					}

					if (!startsWithHash || !lineSpan.StartsWith("include"))
					{
						// Might be forward declaration.. 
						if (forwardDeclarationsToAdd.Remove(line)) // Skip adding the ones that already exists
						{
							firstForwardDeclareLine ??= line;
						}

						if (line.Contains("IWYU pragma: ", StringComparison.Ordinal))
						{
							if (line.Contains(": begin_keep", StringComparison.Ordinal))
							{
								forceKeepScope = true;
							}
							else if (line.Contains(": end_keep", StringComparison.Ordinal))
							{
								forceKeepScope = false;
							}
						}

						// File is autogenerated by some tool, don't mess with it
						if (line.Contains("AUTO GENERATED CONTENT, DO NOT MODIFY", StringComparison.Ordinal))
						{
							return;
						}

						if (lookForApi && !containsApi && line.Contains("_API", StringComparison.Ordinal))
						{
							containsApi = true;
						}

						continue;
					}

					if (errorOnMoreIncludes)
					{
						Interlocked.Exchange(ref processSuccess, 0);
						logger.LogError("{IWYUFilePath} - Found special include using macro and did not expect more includes in this file", info.File);
						return;
					}

					++includeCounter;

					hasIncludes = true;

					bool forceKeep = false;

					ReadOnlySpan<char> includeSpan = lineSpan.Slice("include".Length).TrimStart();
					char leadingIncludeChar = includeSpan[0];
					if (leadingIncludeChar != '"' && leadingIncludeChar != '<')
					{
						if (includeSpan.IndexOf("UE_INLINE_GENERATED_CPP_BY_NAME") != -1)
						{
							int open = includeSpan.IndexOf('(') + 1;
							int close = includeSpan.IndexOf(')');
							string actualInclude = $"\"{includeSpan.Slice(open, close - open)}.gen.cpp\"";
							includesToAdd.Remove(actualInclude);
						}
						else if (includeSpan.IndexOf("COMPILED_PLATFORM_HEADER") != -1)
						{
							foreach (string candidate in GetCompiledPlatformHeaderCandidates(includeSpan, platformHeaderName))
							{
								includesToAdd.Remove($"\"{candidate}\"");
							}
						}
						else
						{
							// TODO: These are includes made through defines. IWYU should probably report these in their original shape
							// .. so a #include MY_SPECIAL_INCLUDE is actually reported as MY_SPECIAL_INCLUDE from IWYU instead of what the define expands to
							// For now, let's assume that if there is one line in the file that is an include 
							if (includesToAdd.Count == 1)
							{
								//IncludesToAdd.Clear();
								//ErrorOnMoreIncludes = true;
							}
						}
						continue;
					}
					else
					{
						int index = includeSpan.Slice(1).IndexOf(leadingIncludeChar == '"' ? '"' : '>');
						if (index != -1)
						{
							includeSpan = includeSpan.Slice(0, index + 2);
						}

						if (line.Contains("IWYU pragma: ", StringComparison.Ordinal))
						{
							forceKeep = true;
						}
					}

					string include = includeSpan.ToString();

					// If Include is not seen it means that it is probably inside a #if/#endif with condition false. These includes we can't touch
					if (!seenIncludes.Contains(include))
					{
						continue;
					}

					if (!forceKeep && !forceKeepScope && !cleanedupIncludes.Contains(include))
					{
						linesToRemove.TryAdd(line, include);
					}
					else
					{
						if (!includesToAdd.Remove(include))
						{
							// Include can be relative path of cpp file
							if (info.IsCpp && includeCounter == 1) // First include can have a different path
							{
							}
						}
					}
				}

				if (containsApi && lookForApi)
				{
					//IncludesToAdd.Add(new IWYUIncludeEntry() { Full = PlatformInfo!.File, Printable = "HAL/Platform.h", Resolved = PlatformInfo });
					if (!linesToRemove.Remove("#include \"HAL/Platform.h\""))
					{
						includesToAdd.Add("\"HAL/Platform.h\"");
					}
				}

				// Nothing has changed! early out of this file
				if (includesToAdd.Count == 0 && linesToRemove.Count == 0 && forwardDeclarationsToAdd.Count == 0)
				{
					return;
				}

				// If code file last write time is newer than IWYU file this means that iwyu is not up to date and needs to compile before we can apply anything
				if (!bIgnoreUpToDateCheck)
				{
					FileInfo iwyuFileInfo = new(info.Source!.Name!);
					FileInfo codeFileInfo = new(info.File!);
					if (codeFileInfo.LastWriteTime > iwyuFileInfo.LastWriteTime)
					{
						Interlocked.Increment(ref outOfDateCount);
						return;
					}
				}

				SortedSet<string> linesToAdd = [];

				foreach (string includeToAdd in includesToAdd)
				{
					linesToAdd.Add("#include " + includeToAdd);
				}

				Interlocked.Increment(ref isCpp ? ref statCppsUpdated : ref statHeadersUpdated);
				Interlocked.Add(ref statIncludesAdded, linesToAdd.Count);
				Interlocked.Add(ref statIncludesRemoved, linesToRemove.Count);
				Interlocked.Add(ref statIncludesRemovedTransitive, linesToRemove.Count(pair => transitivelyIncluded.ContainsKey(pair.Value)));
				Interlocked.Add(ref statForwardDeclarationsAdded, forwardDeclarationsToAdd.Count);

				if (sortedLog != null)
				{
					List<string> logLines = [];
					{
						foreach (string i in linesToAdd)
						{
							logLines.Add("  +" + i);
						}
						foreach (KeyValuePair<string, string> pair in linesToRemove)
						{
							string line = "  -" + pair.Key;
							string? reason;
							if (transitivelyIncluded.TryGetValue(pair.Value, out reason))
							{
								line += "  (Transitively included from " + reason + ")";
							}
							logLines.Add(line);
						}
						foreach (string i in forwardDeclarationsToAdd)
						{
							logLines.Add("  +" + i);
						}
					}

					lock (sortedLog)
					{
						sortedLog.Add(info.File, logLines);
					}
				}

				List<string> newLines = new(existingLines.Length);
				SortedSet<string> linesRemoved = [];

				if (!hasIncludes)
				{
					lineIndex = 0;
					foreach (string oldLine in existingLines)
					{
						newLines.Add(oldLine);
						++lineIndex;

						if (!oldLine.TrimStart().StartsWith("#pragma", StringComparison.Ordinal))
						{
							continue;
						}

						newLines.Add("");
						foreach (string line in linesToAdd)
						{
							newLines.Add(line);
						}

						newLines.AddRange(existingLines.Skip(lineIndex));
						break;
					}
				}
				else
				{
					// This is a bit of a tricky problem to solve in a generic ways since there are lots of exceptions and hard to make assumptions
					// Right now we make the assumption that if there are 
					// That will be the place where we add/remove our includes.

					int contiguousNonIncludeLineCount = 0;
					bool isInFirstIncludeBlock = true;
					int lastSeenIncludeBeforeCode = -1;
					int firstForwardDeclareLineIndex = -1;

					foreach (string oldLine in existingLines)
					{
						ReadOnlySpan<char> oldLineSpan = oldLine.AsSpan().TrimStart();
						bool startsWithHash = oldLineSpan.Length > 0 && oldLineSpan[0] == '#';
						if (startsWithHash)
						{
							oldLineSpan = oldLineSpan.Slice(1).TrimStart();
						}

						bool isInclude = startsWithHash && oldLineSpan.StartsWith("include");

						string oldLineTrimmedStart = oldLine.TrimStart();

						if (!isInclude)
						{
							if (isInFirstIncludeBlock)
							{
								if (!String.IsNullOrEmpty(oldLineTrimmedStart))
								{
									++contiguousNonIncludeLineCount;
								}
								if (lastSeenIncludeBeforeCode != -1 && contiguousNonIncludeLineCount > 10)
								{
									isInFirstIncludeBlock = false;
								}
								if (oldLineTrimmedStart.StartsWith("#if", StringComparison.Ordinal))
								{
									// This logic is a bit shaky but handle the situations where file starts with #if and ends with #endif
									if (lastSeenIncludeBeforeCode != -1)
									{
										isInFirstIncludeBlock = false;
									}
								}

								// This need to be inside "IsInFirstIncludeBlock" check because some files have forward declares far down in the file
								if (firstForwardDeclareLine == oldLine)
								{
									firstForwardDeclareLineIndex = newLines.Count;
								}
							}

							newLines.Add(oldLine);
							continue;
						}

						contiguousNonIncludeLineCount = 0;

						if (!linesToRemove.ContainsKey(oldLine))
						{
							// If we find #include SOME_DEFINE we assume that should be last and "end" the include block with that
							if (!oldLineTrimmedStart.Contains('\"', StringComparison.Ordinal) && !oldLineTrimmedStart.Contains('<', StringComparison.Ordinal))
							{
								isInFirstIncludeBlock = false;
							}
							else if (linesToAdd.Count != 0 && (!isCpp || lastSeenIncludeBeforeCode != -1))
							{
								string lineToAdd = linesToAdd.First();
								if (String.Compare(lineToAdd, oldLine, StringComparison.Ordinal) < 0)
								{
									newLines.Add(lineToAdd);
									linesToAdd.Remove(lineToAdd);
								}
							}

							newLines.Add(oldLine);
						}
						else
						{
							firstForwardDeclareLineIndex = -1; // This should never happen, but just in case, reset since lines have changed
							linesRemoved.Add(oldLine);
						}

						if (isInFirstIncludeBlock)
						{
							lastSeenIncludeBeforeCode = newLines.Count - 1;
						}
					}

					if (linesToAdd.Count > 0)
					{
						if (lastSeenIncludeBeforeCode == -1)
						{
							throw new IWYUUnsupportedFormattingException($"Code structure to complicated for IWYU to update {info.File}. Definitions before includes?");
						}
						int insertPos = lastSeenIncludeBeforeCode + 1;
						if (newLines[lastSeenIncludeBeforeCode].Contains(".generated.h", StringComparison.Ordinal) || newLines[lastSeenIncludeBeforeCode].Contains(".gen.h", StringComparison.Ordinal))
						{
							--insertPos;
						}

						newLines.InsertRange(insertPos, linesToAdd);
						lastSeenIncludeBeforeCode += linesToAdd.Count;

						if (firstForwardDeclareLineIndex != -1 && firstForwardDeclareLineIndex > lastSeenIncludeBeforeCode)
						{
							firstForwardDeclareLineIndex += linesToAdd.Count;
						}
					}

					if (forwardDeclarationsToAdd.Count > 0)
					{
						// TODO: Need to make sure we are not in #if/#endif

						int insertPos;
						if (firstForwardDeclareLineIndex == -1)
						{
							insertPos = lastSeenIncludeBeforeCode + 1;
							if (!String.IsNullOrEmpty(newLines[insertPos]))
							{
								newLines.Insert(insertPos++, "");
							}
							newLines.Insert(insertPos + 1, "");
						}
						else
						{
							insertPos = firstForwardDeclareLineIndex;
						}
						newLines.InsertRange(insertPos + 1, forwardDeclarationsToAdd);
					}
				}

				// If file is public, in engine and we have a deprecation tag set we will 
				// add a deprecated include scope at the end of the file (unless scope already exists, then we'll add it inside that)
				string engineDir = Unreal.EngineDirectory.FullName.Replace('\\', '/');
				if (!(info.IsPrivate || isInternal) && info.File.StartsWith(engineDir, StringComparison.Ordinal) && !String.IsNullOrEmpty(HeaderDeprecationTag))
				{
					Dictionary<string, string> printableToFull = [];
					foreach (IWYUIncludeEntry seen in info.IncludesSeenInFile)
					{
						printableToFull.TryAdd(seen.Printable, seen.Full);
					}

					// Remove the includes in LinesRemoved
					linesRemoved.RemoveWhere(line =>
					{
						ReadOnlySpan<char> includeSpan = line.AsSpan(8).TrimStart();
						char leadingIncludeChar = includeSpan[0];
						if (leadingIncludeChar != '"' && leadingIncludeChar != '<')
						{
							return false;
						}
						int index = includeSpan.Slice(1).IndexOf(leadingIncludeChar == '"' ? '"' : '>');
						if (index == -1)
						{
							return false;
						}
						includeSpan = includeSpan.Slice(1, index);
						string? full;
						if (!printableToFull.TryGetValue(includeSpan.ToString(), out full))
						{
							return false;
						}

						return info.TransitiveIncludes.Contains(full);
					});

					if (linesRemoved.Count > 0)
					{
						int indexOfDeprecateScope = -1;
						string match = "#if " + HeaderDeprecationTag;
						for (int i = newLines.Count - 1; i != 0; --i)
						{
							if (newLines[i] == match)
							{
								indexOfDeprecateScope = i + 1;
								break;
							}
						}

						if (indexOfDeprecateScope == -1)
						{
							newLines.Add("");
							newLines.Add(match);
							indexOfDeprecateScope = newLines.Count;
							newLines.Add("#endif");
						}
						else
						{
							// Scan the already added includes to prevent additional adds.
							int endIndex = indexOfDeprecateScope;
							while (endIndex < newLines.Count && newLines[endIndex] != "#endif")
							{
								linesRemoved.Remove(newLines[endIndex]);
								endIndex++;
							}
						}

						newLines.InsertRange(indexOfDeprecateScope, linesRemoved);
					}
				}
				lock (updatedFiles)
				{
					updatedFiles.Add(new(info, newLines));
				}
			}

			Parallel2.ForEach(infos.Values, info =>
			{
				try
				{
					UpdateFile(info);
				}
				catch (IWYUUnsupportedFormattingException ex)
				{
					logger.LogError(ex, "{Message}", ex.Message);
					Interlocked.Exchange(ref processSuccess, 0);
				}
				catch (Exception ex)
				{
					logger.LogError(ex, "Exception while processing {File} {Exception}", info.File, ex.ToString());
					Interlocked.Exchange(ref processSuccess, 0);
				}
			});

			// Sort for determinism.
			updatedFiles.Sort((a, b) => String.CompareOrdinal(a.Item1.File, b.Item1.File));

			// Something went wrong processing code files.
			if (processSuccess == 0)
			{
				return -1;
			}

			logger.LogInformation(
				"Parsed {FilesParseCount} and updated {UpdatedFilesCount} files (Found {OutOfDateCount} .iwyu files out of date)",
				filesParseCount,
				updatedFiles.Count,
				outOfDateCount);

			logger.LogInformation(
				"IWYU stats: {UpdatedFilesCount} files to update ({HeadersUpdated} headers, {CppsUpdated} cpps), {IncludesRemoved} includes to remove ({IncludesRemovedTransitive} transitively included), {IncludesAdded} includes to add, {ForwardDeclarationsAdded} forward declarations to add, net {NetIncludes} includes",
				statHeadersUpdated + statCppsUpdated,
				statHeadersUpdated,
				statCppsUpdated,
				statIncludesRemoved,
				statIncludesRemovedTransitive,
				statIncludesAdded,
				statForwardDeclarationsAdded,
				statIncludesAdded - statIncludesRemoved);

			// Wooohoo, all files are up-to-date
			if (updatedFiles.Count == 0)
			{
				logger.LogInformation($"All files are up to date!");
				return 0;
			}

			// If we have been logging we can exit now since we don't want to write any files to disk
			// Logger rather than Console so the report reaches IWYULog.txt.
			if (sortedLog != null)
			{
				foreach (KeyValuePair<string, List<string>> kv in sortedLog)
				{
					logger.LogInformation("{File}", kv.Key);
					foreach (string line in kv.Value)
					{
						logger.LogInformation("{Line}", line);
					}

					logger.LogInformation("");
				}
				return 0;
			}

			List<Process> p4Processes = [];

			void AddP4Process(string arguments)
			{
				Process process = new();
				process.StartInfo.WindowStyle = ProcessWindowStyle.Hidden;
				process.StartInfo.CreateNoWindow = true;
				process.StartInfo.FileName = OperatingSystem.IsWindows() ? "p4.exe" : "p4";
				process.StartInfo.Arguments = arguments;
				process.Start();
				p4Processes.Add(process);
			}

			bool WaitForP4()
			{
				bool p4Success = true;
				foreach (Process p4Process in p4Processes)
				{
					p4Process.WaitForExit();
					if (p4Process.ExitCode != 0)
					{
						p4Success = false;
						logger.LogError("p4 edit failed - {P4Arguments}", p4Process.StartInfo.Arguments);
					}
					p4Process.Close();
				}
				p4Processes.Clear();
				return p4Success;
			}

			if (!bNoP4)
			{
				List<IWYUInfo> readOnlyFileInfos = [];
				foreach ((IWYUInfo info, List<string> newLines) in updatedFiles)
				{
					if (new FileInfo(info.File).IsReadOnly)
					{
						readOnlyFileInfos.Add(info);
					}
				}

				if (readOnlyFileInfos.Count > 0)
				{
					// Check out files in batches. This can go quite crazy if there are lots of files.
					// Should probably revisit this code to prevent 100s of p4 processes to start at once
					logger.LogInformation("Opening {ReadOnlyCount} files for edit in P4...", readOnlyFileInfos.Count);
					int showCount = 8;
					foreach (IWYUInfo info in readOnlyFileInfos)
					{
						logger.LogInformation("   edit {IWYUFilePath}", info.File);
						if (--showCount == 0)
						{
							break;
						}
					}
					if (readOnlyFileInfos.Count > 5)
					{
						logger.LogInformation("   ... and {RemainingReadOnlyCount} more.", readOnlyFileInfos.Count - 5);
					}

					StringBuilder p4Arguments = new();
					int batchSize = 10;
					int batchCount = 0;
					int index = 0;
					foreach (IWYUInfo info in readOnlyFileInfos)
					{
						if (!skippedFiles.Contains(info.Source!))
						{
							p4Arguments.Append(" \"").Append(info.File).Append('\"');
							++batchCount;
						}
						++index;
						if (batchCount == batchSize || index == readOnlyFileInfos.Count)
						{
							AddP4Process($"edit{p4Arguments}");
							p4Arguments.Clear();
							batchCount = 0;
						}
					}

					// Waiting for edit
					if (!WaitForP4())
					{
						return -1;
					}
				}
			}

			bool writeSuccess = true;
			logger.LogInformation("Writing {WriteCount} files to disk...", updatedFiles.Count);

			foreach ((IWYUInfo info, List<string> newLines) in updatedFiles)
			{
				if (skippedFiles.Contains(info.Source!))
				{
					continue;
				}

				try
				{
					File.WriteAllLines(info.File, newLines);
				}
				catch (Exception e)
				{
					logger.LogError("Failed to write {IWYUFilePath}: {Message} - File will be reverted", info.File, e.Message);
					skippedFiles.Add(info.Source!); // In case other entries from same file is queued

					AddP4Process($"revert {String.Join(' ', info.Source!.Files.Select(f => f.File))}");
					writeSuccess = false;
				}
			}

			// Waiting for reverts
			if (!WaitForP4())
			{
				return -1;
			}

			if (!writeSuccess)
			{
				return -1;
			}

			logger.LogInformation($"Done!");
			return 0;
		}

		/// <summary>
		/// Calculate all indirect transitive includes for a file. This list contains does not contain itself and will handle circular dependencies
		/// </summary>
		static void CalculateTransitive(IWYUInfo root, IWYUInfo info, HashSet<string> transitiveIncludes, HashSet<string>? transitiveForwardDeclarations, bool useSeenIncludes, bool bSkipPendingRemovals)
		{
			List<IWYUIncludeEntry> includes = useSeenIncludes ? info.IncludesSeenInFile : info.Includes;
			foreach (IWYUIncludeEntry include in includes)
			{
				string key = include.Full;

				// Skip includes this pass will delete, so one file is never promised a header another file is losing.
				if (bSkipPendingRemovals && info.bRewrittenThisPass && !info.RecommendedIncludePaths.Contains(key))
				{
					continue;
				}

				if (transitiveIncludes.Contains(key) || include.Resolved == root)
				{
					continue;
				}

				transitiveIncludes.Add(key);
				if (include.Resolved != null)
				{
					CalculateTransitive(root, include.Resolved, transitiveIncludes, transitiveForwardDeclarations, useSeenIncludes, bSkipPendingRemovals);
				}
			}

			if (transitiveForwardDeclarations == null)
			{
				return;
			}

			foreach (IWYUForwardEntry forwardDeclaration in info.ForwardDeclarations)
			{
				// A not-present entry is a declaration this file needs, not one it supplies.
				if (forwardDeclaration.Present)
				{
					transitiveForwardDeclarations.Add(forwardDeclaration.Printable);
				}
			}
		}

		private static int CompareFiles(Dictionary<string, IWYUInfo> infos, HashSet<string> validPaths, Dictionary<string, UEBuildModule> pathToModule, Dictionary<string, UEBuildModule> nameToModule, string platformHeaderName, ILogger logger)
		{
			logger.LogInformation($"Comparing code files...");

			Dictionary<string, IWYUInfo> skippedHeaders = [];

			logger.LogInformation($"Parsing seen headers not supporting being compiled...");
			Parallel2.ForEach(infos.Values, info =>
			{
				foreach (IWYUIncludeEntry include in info.IncludesSeenInFile)
				{
					if (include.Resolved == null)
					{
						if (!infos.TryGetValue(include.Full, out include.Resolved))
						{
							lock (skippedHeaders)
							{
								if (!skippedHeaders.TryGetValue(include.Full, out include.Resolved))
								{
									IWYUInfo newInfo = new();
									include.Resolved = newInfo;
									newInfo.File = include.Full;
									skippedHeaders.Add(include.Full, newInfo);
								}
							}
						}
					}
				}
			});
			ParseSkippedHeaders(skippedHeaders, infos, pathToModule, nameToModule, platformHeaderName);

			//List<ValueTuple<float, IWYUInfo>> RatioList = new();

			ConcurrentDictionary<string, long> allSeenIncludes = new();

			List<ValueTuple<IWYUInfo, HashSet<string>>> infosToCompare = [];

			logger.LogInformation($"Generating transitive seen include lists...");
			Parallel2.ForEach(infos.Values, info =>
			{
				if (!IsValidForUpdate(info, validPaths, false) || info.File.EndsWith(".h", StringComparison.Ordinal))
				{
					return;
				}

				HashSet<string> seenTransitiveIncludes = [];
				CalculateTransitive(info, info, seenTransitiveIncludes, null, true, false);

				lock (infosToCompare)
				{
					infosToCompare.Add(new(info, seenTransitiveIncludes));
				}

				foreach (string include in seenTransitiveIncludes.Union(info.TransitiveIncludes))
				{
					allSeenIncludes.TryAdd(include, 0);
				}
			});

			ConcurrentDictionary<string, long> fileToSize = new(allSeenIncludes);

			logger.LogInformation($"Reading file sizes...");
			Parallel2.ForEach(allSeenIncludes, info =>
			{
				fileToSize[info.Key] = (new FileInfo(info.Key)).Length;
			});

			logger.LogInformation($"Calculate total amount of bytes included per file...");
			List<ValueTuple<long, IWYUInfo>> byteSizeDiffList = [];
			Parallel2.ForEach(infosToCompare, kvp =>
			{
				long optimizedSize = 0;
				long seenSize = 0;
				foreach (string include in kvp.Item1.TransitiveIncludes)
				{
					optimizedSize += fileToSize[include];
				}

				foreach (string? include in kvp.Item2)
				{
					seenSize += fileToSize[include];
				}

				long diff = seenSize - optimizedSize;
				lock (byteSizeDiffList)
				{
					byteSizeDiffList.Add(new(diff, kvp.Item1));
				}
			});

			// List.Sort is unstable, so add a tiebreaker for determinism.
			byteSizeDiffList.Sort((a, b) =>
			{
				if (a.Item1 == b.Item1)
				{
					return a.Item2.File.CompareTo(b.Item2.File, StringComparison.Ordinal);
				}

				if (a.Item1 < b.Item1)
				{
					return 1;
				}

				return -1;
			});

			int printCount = 20;

			logger.LogInformation("");
			logger.LogInformation("Top {PrintCount} most reduction in bytes parsed by compiler frontend", printCount);
			logger.LogInformation("----------------------------------------------------------");
			int end = Math.Min(20, byteSizeDiffList.Count);

			int longestName = 0;
			for (int i = 0; i != end; ++i)
			{
				IWYUInfo file = byteSizeDiffList[i].Item2;
				longestName = Math.Max(longestName, Path.GetFileName(file.File).Length);
			}

			for (int i = 0; i != end; ++i)
			{
				long saved = byteSizeDiffList[i].Item1;
				IWYUInfo file = byteSizeDiffList[i].Item2;
				long optimizedSize = 0;
				foreach (string include in file.TransitiveIncludes)
				{
					optimizedSize += fileToSize[include];
				}

				float percent = 100.0f - (((float)optimizedSize) / (optimizedSize + saved) * 100.0f);
				string name = Path.GetFileName(file.File);
				logger.LogInformation(
					"{PaddedIWYUFilePath}   {OriginalSize} -> {OptimizedSize}  (Saved {SavedBytes} or {Percent:0.0}%)",
					name.PadRight(longestName),
					StringUtils.FormatBytesString(optimizedSize + saved).PadRight(8),
					StringUtils.FormatBytesString(optimizedSize).PadRight(8),
					StringUtils.FormatBytesString(saved).PadRight(7),
					percent);
			}
			logger.LogInformation("");

			DirectoryReference iwyuDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Intermediate", "IWYU");
			Directory.CreateDirectory(iwyuDir.FullName);
			string resultFile = DirectoryReference.Combine(iwyuDir, "CompareToplist.txt").FullName;
			File.WriteAllLines(resultFile, byteSizeDiffList.Take(200).Select(item => item.Item2.File));
			logger.LogInformation("Sorted top list written to {ResultPath} (Can be used as input to -PathToUpdateFile=<file>)", resultFile);
			return 0;
		}

		static void ExportMetadata(string outputPath, Dictionary<string, IWYUInfo> infos, Dictionary<string, UEBuildModule> nameToModule, List<string> systemPaths, TargetDescriptor target, string deprecationTag)
		{
			using FileStream stream = new(outputPath, FileMode.Create);
			using Utf8JsonWriter writer = new(stream, new JsonWriterOptions { Indented = false });

			writer.WriteStartObject();

			// Header
			writer.WriteNumber("Version", 1);
			writer.WriteString("TargetName", target.Name);
			writer.WriteString("Platform", target.Platform.ToString());
			writer.WriteString("Configuration", target.Configuration.ToString());
			writer.WriteString("EngineDir", Unreal.EngineDirectory.FullName);
			writer.WriteString("DeprecationDefine", deprecationTag);

			// Modules
			writer.WriteStartObject("Modules");
			foreach (KeyValuePair<string, UEBuildModule> kvp in nameToModule.OrderBy(kvp => kvp.Key, StringComparer.Ordinal))
			{
				UEBuildModule module = kvp.Value;
				writer.WriteStartObject(kvp.Key);
				writer.WriteString(nameof(module.Name), module.Name);
				writer.WriteString("Directory", module.ModuleDirectory.FullName);
				writer.WriteString("IWYUSupport", module.Rules.IWYUSupport.ToString());

				writer.WriteStartArray("PublicDependencies");
				foreach (string dep in module.Rules.PublicDependencyModuleNames)
				{
					writer.WriteStringValue(dep);
				}
				writer.WriteEndArray();

				writer.WriteStartArray("PrivateDependencies");
				foreach (string dep in module.Rules.PrivateDependencyModuleNames)
				{
					writer.WriteStringValue(dep);
				}
				writer.WriteEndArray();

				writer.WriteEndObject();
			}
			writer.WriteEndObject();

			// Files
			writer.WriteStartObject("Files");
			foreach (KeyValuePair<string, IWYUInfo> kvp in infos.OrderBy(kvp => kvp.Key, StringComparer.Ordinal))
			{
				IWYUInfo info = kvp.Value;
				writer.WriteStartObject(kvp.Key);
				writer.WriteString("File", info.File);
				writer.WriteString("Module", info.Module?.Name ?? "");
				writer.WriteBoolean("IsCpp", info.IsCpp);

				// Includes (IWYU recommended). Sorted for determinism.
				writer.WriteStartArray("Includes");
				foreach (IWYUIncludeEntry include in info.Includes.OrderBy(include => include.Full, StringComparer.Ordinal))
				{
					writer.WriteStartObject();
					writer.WriteString("Full", include.Full);
					writer.WriteString("Printable", include.Printable);
					writer.WriteStartArray("Reasons");
					foreach (string reason in include.Reasons)
					{
						writer.WriteStringValue(reason);
					}
					writer.WriteEndArray();
					writer.WriteBoolean("System", include.System);
					writer.WriteBoolean("InsideDecl", include.InsideDecl);
					writer.WriteString("ResolvedModule", include.Resolved?.Module?.Name ?? "");
					writer.WriteEndObject();
				}
				writer.WriteEndArray();

				// Includes seen in file (on disk)
				writer.WriteStartArray("IncludesSeenInFile");
				foreach (IWYUIncludeEntry seen in info.IncludesSeenInFile)
				{
					writer.WriteStartObject();
					writer.WriteString("Full", seen.Full);
					writer.WriteString("Printable", seen.Printable);
					writer.WriteBoolean("System", seen.System);
					writer.WriteEndObject();
				}
				writer.WriteEndArray();

				// Forward declarations
				writer.WriteStartArray("ForwardDeclarations");
				foreach (IWYUForwardEntry fwd in info.ForwardDeclarations)
				{
					writer.WriteStartObject();
					writer.WriteString("Printable", fwd.Printable);
					writer.WriteBoolean("Present", fwd.Present);
					writer.WriteEndObject();
				}
				writer.WriteEndArray();

				// Missing includes
				writer.WriteStartArray("MissingIncludes");
				foreach (IWYUMissingInclude missing in info.MissingIncludes)
				{
					writer.WriteStartObject();
					writer.WriteString("Full", missing.Full);
					writer.WriteEndObject();
				}
				writer.WriteEndArray();

				writer.WriteEndObject();
			}
			writer.WriteEndObject();

			// System paths
			writer.WriteStartArray("SystemPaths");
			foreach (string path in systemPaths)
			{
				writer.WriteStringValue(path);
			}
			writer.WriteEndArray();

			writer.WriteEndObject();
		}
	}
}
