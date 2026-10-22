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

// IWYUMode is a mode that can be used to clean up includes in source code. It uses the clang based tool WhyInclude (Engine/Binaries/<HostPlatform>/WhyInclude/WhyInclude)
// to figure out what is needed in each .h/.cpp file and then cleans up accordingly. This mode can be used to clean up unreal as well as plugins and projects on top of unreal.
// When WhyInclude for some reason removes includes you want to keep, there are ways to anotate the code. WhyInclude honors the IWYU pragmas in the link below.
//
// IWYU Pragmas: https://github.com/include-what-you-use/include-what-you-use/blob/master/docs/IWYUPragmas.md
//
// Here are examples of how a commandline could look (using ushell)
//
//  1. Will build lyra editor target using WhyInclude instead of clang.exe, and preview how WhyInclude would update module LyraGame and all the modules depending on it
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
//  5. Only generates the ISPC headers and writes all the other actions of the target to a yaml file (outdated or not) for UbaCli to run.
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
		/// Reference to file info. Not populated from the .wio file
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
	}

	/// <summary>
	/// Representing a file (header or source). Each .wio file has a list of these (most of the time only one)
	/// </summary>
	class IWYUInfo
	{
		/// <summary>
		/// Full path of file using forward paths, eg: d:/dev/folder/file.h
		/// </summary>
		public string File { get; set; } = "";

		/// <summary>
		/// Includes that this file needs. This is what WhyInclude have decided is used.
		/// </summary>
		public List<IWYUIncludeEntry> Includes { get; set; } = [];

		/// <summary>
		/// Forward declarations that this file needs. This is what WhyInclude have decided is used.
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
		/// Note, this is based on what WhyInclude believes should be in all includes. So it will not look at "seen includes"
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
		/// Full paths of <see cref="Includes"/>; when <see cref="RewrittenThisPass"/>, a seen include missing from here is about to be deleted.
		/// </summary>
		public HashSet<string> RecommendedIncludePaths = [];

		/// <summary>
		/// True if UpdateFiles will rewrite this file, so its seen includes that are no longer recommended will be removed.
		/// </summary>
		public bool RewrittenThisPass;

		/// <summary>
		/// True if its .wio marks it a monolithic header (FILES flag MonolithicHeader: it expands a macro the project option monolithicHeaderMacros
		/// lists). UpdateFiles never rewrites it; the files including it are rewritten instead.
		/// </summary>
		public bool bMonolithicHeader;

		/// <summary>
		/// True if a rewritten file recommends this one, the only case where <see cref="SeenTransitiveIncludes"/> is read.
		/// </summary>
		public bool NeedsSeenClosure;

		/// <summary>
		/// Full paths of seen includes UpdateFiles would remove but keeps, because a file that is not rewritten reaches a provider it needs only through them.
		/// </summary>
		public HashSet<string>? KeptForDependents;

		/// <summary>
		/// Which .wio file that produced this info. Note, it might be null for some special cases (like .generated.h files)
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
	/// The .wio record WhyInclude writes for each action, which <see cref="FromWio"/> parses into these instances.
	/// </summary>
	class IWYUFile
	{
		/// <summary>
		/// The different headers and source files that was covered by this execution of WhyInclude.
		/// </summary>
		public List<IWYUInfo> Files { get; set; } = [];

		/// <summary>
		/// Name of .wio file
		/// </summary>
		public string? Name;

		/// <summary>
		/// Reads the .wio record WhyInclude writes for one action (through WhyInclude.Ubt.dll, see WhyIncludeLibrary.cs):
		/// the files in order (the main file last) with their includes, forward declarations, seen and missing includes.
		/// Throws InvalidDataException when the record cannot be read.
		/// </summary>
		public static IWYUFile FromWio(string wioPath)
		{
			IWYUFile result = new() { Name = wioPath };
			IWYUInfo? info = null;
			List<string>? reasons = null;
			WhyIncludeLibrary.ReadWio(wioPath,
				file =>
				{
					info = new() { File = file.file, bMonolithicHeader = file.bMonolithicHeader };
					info.Includes.Capacity = file.includeCount;
					info.ForwardDeclarations.Capacity = file.forwardCount;
					info.IncludesSeenInFile.Capacity = file.seenCount;
					info.MissingIncludes.Capacity = file.missingCount;
					result.Files.Add(info);
				},
				include => (include.list == 0 ? info!.Includes : info!.IncludesSeenInFile)
					.Add(new IWYUIncludeEntry { Full = include.fullPath, Printable = include.printable, Reasons = reasons = [], System = include.bAngled, InsideDecl = include.bInsideDeclaration }),
				reason => reasons!.Add(reason),
				forward => info!.ForwardDeclarations.Add(new IWYUForwardEntry { Printable = forward.printable, Present = forward.bPresent }),
				missing => info!.MissingIncludes.Add(new IWYUMissingInclude { Full = missing }));
			return result;
		}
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
		public bool Write = false;

		/// <summary>
		/// Update only includes in cpp files and don't touch headers
		/// </summary>
		[CommandLine("-UpdateOnlyPrivate")]
		public bool UpdateOnlyPrivate = false;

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
		public bool UpdateDependents = false;

		/// <summary>
		/// Will check out files from p4 and write to disk
		/// </summary>
		[CommandLine("-NoP4")]
		public bool NoP4 = false;

		/// <summary>
		/// Allow files to not add includes if they are transitively included by other includes
		/// </summary>
		[CommandLine("-NoTransitive")]
		public bool NoTransitiveIncludes = false;

		/// <summary>
		/// Will remove headers that are needed but redundant because they are included through other needed includes
		/// </summary>
		[CommandLine("-RemoveRedundant")]
		public bool RemoveRedundantIncludes = false;

		/// <summary>
		/// Will skip compiling before updating. Handle with care, this is dangerous since files might not match .wio files
		/// </summary>
		[CommandLine("-NoCompile")]
		public bool NoCompile = false;

		/// <summary>
		/// Builds only the header generating actions (ISPC) and writes every other action to this UbaCli yaml file, outdated or not, then exits.
		/// Run the yaml with UbaCli and then run this mode again with -NoCompile.
		/// </summary>
		[CommandLine("-WriteActionsYaml=")]
		public FileReference? WriteActionsYaml = null;

		/// <summary>
		/// Does not tell a WhyIncludeService serving the target's WhyInclude.json which .wio files this run rewrote
		/// </summary>
		[CommandLine("-NoWhyIncludeNotify")]
		public bool bNoWhyIncludeNotify = false;

		/// <summary>
		/// Seconds to wait for a WhyIncludeService to answer from the rewritten .wio files before warning that it may be stale
		/// </summary>
		[CommandLine("-WhyIncludeNotifyTimeout=")]
		public int WhyIncludeNotifyTimeout = 120;

		/// <summary>
		/// Tells the WhyIncludeService serving <paramref name="manifest"/>, if one listens, which .wio files changed, and waits until it answers from them
		/// </summary>
		async Task NotifyWhyIncludeServiceAsync(FileReference manifest, IReadOnlyCollection<string> changedWio, bool bManifestChanged, ILogger logger)
		{
			if (bNoWhyIncludeNotify)
			{
				logger.LogInformation("Not notifying WhyIncludeService (-NoWhyIncludeNotify)");
				return;
			}
			double? buildSeconds = await WhyIncludeLibrary.NotifyAsync(manifest.FullName, [.. changedWio], bManifestChanged, Math.Max(1, WhyIncludeNotifyTimeout), WhyIncludeLog(logger));
			_loopTimes.ServiceBuild = buildSeconds ?? 0.0;
		}

		/// <summary>
		/// Where &lt;Target&gt;.WhyInclude.json goes, the manifest WhyIncludeService loads (--target name=&lt;manifest&gt;): the target's IWYU
		/// intermediate directory for this configuration and architecture, below the directory holding UHT's &lt;Target&gt;.uhtmanifest
		/// </summary>
		static FileReference GetWhyIncludeManifestLocation(TargetMakefile makefile, UEBuildTarget target)
		{
			return FileReference.Combine(makefile.ProjectIntermediateDirectory, $"{target.TargetName}.WhyInclude.json");
		}

		/// <summary>
		/// UnrealBuildTool's part of the key the dll keeps beside the manifest. It names the makefile the manifest was written from, by the creation
		/// time stored in the makefile (which only a new makefile changes), and the UnrealBuildTool build that wrote it. A makefile that loads is valid
		/// for the target rules, config and source files it was created from, which are what the target's modules and the makefile's units come from,
		/// so with the same makefile and the same UnrealBuildTool the manifest comes out byte for byte the same and the target need not be created for it.
		/// The normal builds' makefiles are named by their write time, since the precompiled header dependency files come from those builds
		/// (see GetWhyIncludePchDependenciesConfiguration).
		/// </summary>
		static string GetWhyIncludeKeyHeader(TargetMakefile makefile, List<WhyIncludeLibrary.Unit> units, TargetDescriptor descriptor)
		{
			string normalMakefiles = String.Join(" ", new[] { descriptor.Configuration, UnrealTargetConfiguration.Development }.Distinct().Select(configuration =>
			{
				FileInfo normal = TargetMakefile.GetLocation(descriptor.ProjectFile, descriptor.Name, descriptor.Platform, descriptor.Architectures, configuration, UnrealIntermediateEnvironment.Default).ToFileInfo();
				return $"{configuration}={(normal.Exists ? normal.LastWriteTimeUtc.Ticks : 0)}";
			}));
			return $"UnrealBuildTool {typeof(IWYUMode).Assembly.ManifestModule.ModuleVersionId}\nRootDirectory {Unreal.RootDirectory.FullName}\nMakefileCreated {makefile.CreateTimeUtc.Ticks}\nUnits {units.Count}\nNormalMakefiles {normalMakefiles}\n";
		}

		/// <summary>
		/// Finds every compile action of the makefile producing a .wio, whether it is outdated or not, with its source file and whether it is a
		/// header check: a .h.cpp wrapper UBT generates to include one header on its own (see UEBuildModuleCPP.GenerateHeaderCpp), no unit of the
		/// normal build. Call it before the makefile's actions are cut down.
		/// </summary>
		static List<WhyIncludeLibrary.Unit> FindWhyIncludeUnits(TargetMakefile makefile)
		{
			List<WhyIncludeLibrary.Unit> units = [];
			foreach (IExternalAction action in makefile.Actions)
			{
				foreach (FileItem producedItem in action.ProducedItems)
				{
					if (producedItem.Name.EndsWith(".wio", StringComparison.Ordinal))
					{
						// The same test as IWYUToolChain's, limited to sources UBT itself wrote
						FileItem? source = FindWhyIncludeSourceFile(action, producedItem);
						bool bHeaderCheck = source != null && source.Name.EndsWith(".h.cpp", StringComparison.Ordinal) && makefile.InternalDependencies.Contains(source);
						units.Add(new WhyIncludeLibrary.Unit(producedItem.AbsolutePath, source?.AbsolutePath, bHeaderCheck));
					}
				}
			}
			return units;
		}

		/// <summary>
		/// The source file a .wio was compiled from. The toolchain names the output after the source file, adding a hash of its path when
		/// two source files of the module share a name (see ClangToolChain.GetCompileArguments_FileType).
		/// </summary>
		static FileItem? FindWhyIncludeSourceFile(IExternalAction action, FileItem wio)
		{
			string outputName = wio.Name[..^".wio".Length];
			foreach (FileItem item in action.PrerequisiteItems)
			{
				if (item.Name == outputName)
				{
					return item;
				}
			}
			foreach (FileItem item in action.PrerequisiteItems)
			{
				string extension = Path.GetExtension(item.Name);
				string baseName = Path.GetFileNameWithoutExtension(item.Name);
				// "X4" is a minimum width: the hash takes four to eight hex digits
				if (outputName.Length > baseName.Length + 1 + extension.Length && outputName.StartsWith(baseName + "_", StringComparison.Ordinal) && outputName.EndsWith(extension, StringComparison.Ordinal)
					&& item.AbsolutePath.StartsWith(Unreal.RootDirectory.FullName, StringComparison.OrdinalIgnoreCase))
				{
					string hashString = ContentHash.MD5(item.AbsolutePath[Unreal.RootDirectory.FullName.Length..]).GetHashCode().ToString("X4");
					if (outputName == $"{baseName}_{hashString}{extension}")
					{
						return item;
					}
				}
			}
			return null;
		}

		/// <summary>
		/// Writes the target's WhyInclude.json if its content differs from the file on disk, and logs where it is: the target's modules, how
		/// they depend on and link to each other, the binaries they link into, and the compile unit (module, source file, .wio) of every compile action
		/// </summary>
		/// <param name="getTarget">Gets the target, as created for the IWYU run; only called when the manifest is written</param>
		/// <param name="descriptor">The target descriptor of the IWYU run, for the precompiled header decisions of a normal build</param>
		/// <param name="buildConfiguration">The build configuration of the IWYU run</param>
		/// <param name="makefile">The target's makefile</param>
		/// <param name="units">The units found by <see cref="FindWhyIncludeUnits"/></param>
		/// <param name="reuse">The manifest WhyIncludeLibrary.FindReusableManifest found, if any</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>Whether the manifest's bytes changed, so a service serving it must reload it</returns>
		static bool WriteWhyIncludeManifest(Func<UEBuildTarget> getTarget, TargetDescriptor descriptor, BuildConfiguration buildConfiguration, TargetMakefile makefile, List<WhyIncludeLibrary.Unit> units, WhyIncludeLibrary.ReusableManifest? reuse, ILogger logger)
		{
			if (reuse != null && WhyIncludeLibrary.IsManifestUnchanged(reuse, units.Count, WhyIncludeLog(logger)))
			{
				return false;
			}
			UEBuildTarget target = getTarget();

			// Every module of the target: those linked into a binary and everything they reference, external modules included
			Dictionary<string, UEBuildModule> nameToModule = new(StringComparer.Ordinal);
			Stack<UEBuildModule> pending = new(target.Binaries.SelectMany(x => x.Modules));
			while (pending.TryPop(out UEBuildModule? module))
			{
				if (nameToModule.TryAdd(module.Name, module))
				{
					foreach (UEBuildModule dependency in GetWhyIncludeDependencyLists(module).SelectMany(x => x))
					{
						pending.Push(dependency);
					}
				}
			}

			// Modules with UObjects, which UHT generates code for (the makefile knows this, the target does not until UHT has run)
			Dictionary<string, DirectoryReference> moduleToGeneratedCodeDir = makefile.UObjectModules.ToDictionary(x => x.ModuleName, x => x.GeneratedCodeDirectory.Location, StringComparer.Ordinal);

			List<WhyIncludeLibrary.ManifestPch>? pch = WhyIncludeLibrary.bWritesPch ? GetWhyIncludePchDecisions(descriptor, buildConfiguration, logger) : null;

			return WhyIncludeLibrary.WriteManifest(GetWhyIncludeManifestLocation(makefile, target).FullName, GetWhyIncludeKeyHeader(makefile, units, descriptor),
				new WhyIncludeLibrary.ManifestTarget(target.TargetName, target.TargetType.ToString(), target.Platform.ToString(), target.Configuration.ToString(), target.Architectures.ToString(), IWYUToolChain.WioFormatVersion,
					Unreal.RootDirectory.FullName, Unreal.EngineDirectory.FullName, target.ProjectFile?.FullName, target.ShouldCompileMonolithic(), target.Rules.bMergeModules),
				target.Binaries.Select(x => new WhyIncludeLibrary.ManifestBinary(x.OutputFilePath.FullName, x.Type.ToString(), x.AllowExports, [.. x.Modules.Select(module => module.Name)])),
				nameToModule.Values.Select(x => new WhyIncludeLibrary.ManifestModule(x.Name, x.Rules.Type.ToString(), GetWhyIncludeHostType(x, target), x.Rules._plugin?.Name, x.ModuleDirectory.FullName, x.IntermediateDirectory.FullName,
					[.. x.GetEmptyApiMacros()], moduleToGeneratedCodeDir.GetValueOrDefault(x.Name)?.FullName, x.Binary?.OutputFilePath.FullName, x.Rules.Type == ModuleRules.ModuleType.CPlusPlus,
					[.. GetWhyIncludeDependencyLists(x).Select(list => list.Select(module => module.Name).ToArray())], [.. x.Rules.CircularlyReferencedDependentModules],
					GetWhyIncludeUnrecordedSources(x, target, logger))),
				units, pch, WhyIncludeLog(logger));
		}

		/// <summary>
		/// The precompiled header decisions UBT makes for the target in a normal build. IWYU builds use no precompiled headers (see
		/// TargetRules.bIWYU and IWYUToolChain.ValidateTarget), so this creates the target again without IWYU, in the query intermediate
		/// environment, and runs the selection QueryMode runs: FindSharedPCHs, CreateSharedPCHInstances, and SetupPrecompiledHeaders
		/// through CreateCompileEnvironmentForIntellisense. No toolchain reaches the precompiled header code, so no compile actions are created.
		/// A module's private PCH, and the shared PCH it provides in the instance most modules of the target use, come with the dependency
		/// file a normal build wrote for them (see GetWhyIncludePchDependencies).
		/// </summary>
		/// <param name="descriptor">The target descriptor of the IWYU run</param>
		/// <param name="buildConfiguration">The build configuration of the IWYU run</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>One entry per C++ module of the target's binaries, or null if the decisions could not be evaluated</returns>
		static List<WhyIncludeLibrary.ManifestPch>? GetWhyIncludePchDecisions(TargetDescriptor descriptor, BuildConfiguration buildConfiguration, ILogger logger)
		{
			try
			{
				TargetDescriptor pchDescriptor = descriptor with { EnableIWYU = false, IntermediateEnvironment = UnrealIntermediateEnvironment.Query };
				logger.LogInformation("Evaluating precompiled header decisions for {Target}...", pchDescriptor.Name);
				UEBuildTarget target = UEBuildTarget.Create(pchDescriptor, buildConfiguration, logger);

				CppCompileEnvironment globalCompileEnvironment = new(target.Platform, UEBuildTarget.GetCppConfiguration(target.Configuration), target.Architectures, SourceFileMetadataCache.CreateHierarchy(null, logger));
				LinkEnvironment globalLinkEnvironment = new(globalCompileEnvironment.Platform, globalCompileEnvironment.Configuration, globalCompileEnvironment.Architectures);
				UEToolChain targetToolChain = target.CreateToolchain(target.Platform, logger);
				targetToolChain.SetEnvironmentVariables();
				target.SetupGlobalEnvironment(targetToolChain, globalCompileEnvironment, globalLinkEnvironment);

				if (target.Rules.bUseSharedPCHs)
				{
					target.FindSharedPCHs(target.Binaries, globalCompileEnvironment, logger);
					UEBuildTarget.CreateSharedPCHInstances(target.Rules, null!, target.Binaries, globalCompileEnvironment, new NullActionGraphBuilder(logger), logger);
				}

				ConcurrentDictionary<UEBuildModuleCPP, CppCompileEnvironment> moduleToCompileEnvironment = new();
				Parallel.ForEach(target.Binaries, binary =>
				{
					CppCompileEnvironment binaryCompileEnvironment = binary.CreateBinaryCompileEnvironment(globalCompileEnvironment);
					Parallel.ForEach(binary.Modules.OfType<UEBuildModuleCPP>().Where(x => x.Binary == binary), module =>
						moduleToCompileEnvironment[module] = module.CreateCompileEnvironmentForIntellisense(target.Rules, binaryCompileEnvironment, logger));
				});

				Dictionary<UEBuildModuleCPP, PrecompiledHeaderTemplate> moduleToTemplate = globalCompileEnvironment.SharedPCHs.ToDictionary(x => x.Module);
				Dictionary<PrecompiledHeaderInstance, PrecompiledHeaderTemplate> instanceToTemplate = new(ReferenceEqualityComparer.Instance);
				foreach (PrecompiledHeaderTemplate template in globalCompileEnvironment.SharedPCHs)
				{
					foreach (PrecompiledHeaderInstance instance in template.Instances)
					{
						instanceToTemplate[instance] = template;
					}
				}

				UnrealTargetConfiguration? dependenciesConfiguration = GetWhyIncludePchDependenciesConfiguration(target);
				Dictionary<PrecompiledHeaderInstance, int> instanceToUsers = new(ReferenceEqualityComparer.Instance);
				foreach (PrecompiledHeaderInstance instance in moduleToCompileEnvironment.Values.Select(x => x.PCHInstance).OfType<PrecompiledHeaderInstance>())
				{
					instanceToUsers[instance] = instanceToUsers.GetValueOrDefault(instance) + 1;
				}

				List<WhyIncludeLibrary.ManifestPch> decisions = [];
				foreach ((UEBuildModuleCPP module, CppCompileEnvironment compileEnvironment) in moduleToCompileEnvironment)
				{
					PrecompiledHeaderInstance? instance = compileEnvironment.PCHInstance;
					PrecompiledHeaderTemplate? usedTemplate = instance == null ? null : instanceToTemplate.GetValueOrDefault(instance);
					string? privatePCH = instance != null && usedTemplate == null ? FileReference.Combine(module.ModuleDirectory, module.Rules.PrivatePCHHeaderFile!).FullName : null;
					string? sharedPCH = target.Rules.bUsePCHFiles && moduleToTemplate.TryGetValue(module, out PrecompiledHeaderTemplate? ownTemplate) ? ownTemplate.HeaderFile.AbsolutePath : null;

					// The variant is the suffix UEBuildModuleCPP.FindOrCreateSharedPCH puts into the instance's wrapper name, SharedPCH.<Module><Variant>.h
					string? variant = null;
					if (instance != null && usedTemplate != null)
					{
						string wrapperName = instance.HeaderFile.Location.GetFileName();
						string prefix = $"SharedPCH.{usedTemplate.Module.Name}";
						if (!wrapperName.StartsWith(prefix, StringComparison.Ordinal) || !wrapperName.EndsWith(".h", StringComparison.Ordinal))
						{
							throw new BuildException("Unexpected shared PCH wrapper {0} for {1}", instance.HeaderFile.Location, module.Name);
						}
						variant = wrapperName[prefix.Length..^2];
					}

					string? privatePCHDependencies = instance != null && usedTemplate == null ? GetWhyIncludePchDependencies(instance.HeaderFile.Location, target, dependenciesConfiguration) : null;
					PrecompiledHeaderInstance? providedInstance = sharedPCH == null ? null : moduleToTemplate[module].Instances
						.OrderByDescending(x => instanceToUsers.GetValueOrDefault(x)).ThenBy(x => x.HeaderFile.Location.GetFileName(), StringComparer.Ordinal).FirstOrDefault();
					string? sharedPCHDependencies = providedInstance == null ? null : GetWhyIncludePchDependencies(providedInstance.HeaderFile.Location, target, dependenciesConfiguration);

					decisions.Add(new WhyIncludeLibrary.ManifestPch(module.Name, module.Rules.PCHUsage.ToString(), privatePCH, sharedPCH, usedTemplate?.Module.Name, variant,
						privatePCHDependencies, sharedPCHDependencies, privatePCHDependencies != null || sharedPCHDependencies != null ? dependenciesConfiguration?.ToString() : null));
				}
				return decisions;
			}
			catch (Exception ex)
			{
				logger.LogWarning(ex, "Precompiled header decisions left out of the WhyInclude manifest: {Message}", ex.Message);
				return null;
			}
		}

		/// <summary>
		/// The configuration whose normal build's precompiled header dependency files the manifest names: the target's own, or Development when
		/// a normal Development build of the target made its makefile later (an IWYU run in Debug beside everyday Development builds). Null when
		/// neither has a makefile.
		/// </summary>
		static UnrealTargetConfiguration? GetWhyIncludePchDependenciesConfiguration(UEBuildTarget target)
		{
			UnrealTargetConfiguration? newest = null;
			DateTime newestTime = DateTime.MinValue;
			foreach (UnrealTargetConfiguration configuration in new[] { target.Configuration, UnrealTargetConfiguration.Development }.Distinct())
			{
				FileInfo makefile = TargetMakefile.GetLocation(target.ProjectFile, target.TargetName, target.Platform, target.Architectures, configuration, UnrealIntermediateEnvironment.Default).ToFileInfo();
				if (makefile.Exists && makefile.LastWriteTimeUtc > newestTime)
				{
					newest = configuration;
					newestTime = makefile.LastWriteTimeUtc;
				}
			}
			return newest;
		}

		/// <summary>
		/// The dependency file a normal build in the given configuration wrote for the precompiled header compiled from a wrapper of the query
		/// environment: the wrapper's path in the default environment, named as VCToolChain names the compile's dependency list (.dep.json for
		/// MSVC, .d for clang), the newer when both exist. Null when neither exists.
		/// </summary>
		static string? GetWhyIncludePchDependencies(FileReference wrapper, UEBuildTarget target, UnrealTargetConfiguration? configuration)
		{
			if (configuration == null)
			{
				return null;
			}
			Dictionary<string, string> queryToDefault = new[] { target.AppName, target.TargetName }.Distinct(StringComparer.OrdinalIgnoreCase).ToDictionary(
				x => UEBuildTarget.GetTargetIntermediateFolderName(x, UnrealIntermediateEnvironment.Query), x => UEBuildTarget.GetTargetIntermediateFolderName(x, UnrealIntermediateEnvironment.Default), StringComparer.OrdinalIgnoreCase);
			for (DirectoryReference? configurationDir = wrapper.Directory; configurationDir != null; configurationDir = configurationDir.ParentDirectory)
			{
				DirectoryReference? queryDir = configurationDir.ParentDirectory;
				if (queryDir?.ParentDirectory != null && queryToDefault.TryGetValue(queryDir.GetDirectoryName(), out string? defaultName))
				{
					string configurationName = configuration == target.Configuration ? configurationDir.GetDirectoryName() : configuration.Value.ToString();
					FileReference normal = FileReference.Combine(queryDir.ParentDirectory, defaultName, configurationName, wrapper.MakeRelativeTo(configurationDir));
					return new[] { ".dep.json", ".d" }.Select(x => new FileInfo(normal.FullName + x)).Where(x => x.Exists).MaxBy(x => x.LastWriteTimeUtc)?.FullName;
				}
			}
			return null;
		}

		/// <summary>
		/// The source files a module without IWYU support compiles in a normal build. IWYU mode creates no compile actions for such a module
		/// (see UEBuildModuleCPP.Compile), so no .wio records them, yet its binary defines what they define.
		/// </summary>
		static string[] GetWhyIncludeUnrecordedSources(UEBuildModule module, UEBuildTarget target, ILogger logger)
		{
			if (module is not UEBuildModuleCPP cppModule || module.Rules.IWYUSupport != IWYUSupport.None || module.Binary == null)
			{
				return [];
			}
			Dictionary<DirectoryItem, FileItem[]> directoryToSourceFiles = [];
			UEBuildModuleCPP.InputFileCollection inputFiles = module.Rules.Target.IsTestTarget
				? cppModule.FindInputFilesTests(target.Platform, directoryToSourceFiles, logger)
				: cppModule.FindInputFiles(target.Platform, directoryToSourceFiles, logger, module.Rules.bForceIncludeTestsFolder);
			return [.. inputFiles.AllCompiledFiles.Select(x => x.AbsolutePath)];
		}

		/// <summary>
		/// The module's public, public include path, private, private include path and dynamically loaded modules. The include path kinds do not link;
		/// dynamically loaded modules are neither included nor linked.
		/// </summary>
		static IEnumerable<IEnumerable<UEBuildModule>> GetWhyIncludeDependencyLists(UEBuildModule module)
		{
			yield return module.PublicDependencyModules ?? [];
			yield return module.PublicIncludePathModules ?? [];
			yield return module.PrivateDependencyModules ?? [];
			yield return module.PrivateIncludePathModules ?? [];
			yield return module.DynamicallyLoadedModules ?? [];
		}

		/// <summary>
		/// Host type of the module: from its plugin or project descriptor when it has one, otherwise from where the engine keeps it
		/// (Runtime, Editor, Developer, ...), as UHT classifies it
		/// </summary>
		static string? GetWhyIncludeHostType(UEBuildModule module, UEBuildTarget target)
		{
			ModuleRules rules = module.Rules;
			if (rules.Type == ModuleRules.ModuleType.External)
			{
				return "ThirdParty";
			}

			ModuleDescriptor? descriptor = null;
			if (rules._plugin != null)
			{
				string descriptorName = rules.IsTestModule ? TargetDescriptor.GetTestedName(rules.Name) : rules.Name;
				descriptor = rules._plugin.Descriptor.Modules?.FirstOrDefault(x => x.Name == descriptorName);
			}
			else if (target.ProjectFile != null && module.RulesFile.IsUnderDirectory(target.ProjectFile.Directory))
			{
				descriptor = target.ProjectDescriptor?.Modules?.FirstOrDefault(x => x.Name == rules.Name);
			}
			if (descriptor != null)
			{
				return descriptor.Type.ToString();
			}

			return rules.Context.DefaultUHTModuleType switch
			{
				UHTModuleType.Program => "Program",
				UHTModuleType.EngineRuntime or UHTModuleType.GameRuntime => "Runtime",
				UHTModuleType.EngineUncooked or UHTModuleType.GameUncooked => "UncookedOnly",
				UHTModuleType.EngineDeveloper or UHTModuleType.GameDeveloper => "Developer",
				UHTModuleType.EngineEditor or UHTModuleType.GameEditor => "Editor",
				UHTModuleType.EngineThirdParty or UHTModuleType.GameThirdParty => "ThirdParty",
				_ => null,
			};
		}

		/// <summary>
		/// Logs what WhyInclude.Ubt.dll reports: level 1 is a warning, anything else information
		/// </summary>
		static Action<int, string> WhyIncludeLog(ILogger logger)
		{
			return (level, message) => logger.Log(level == 1 ? LogLevel.Warning : LogLevel.Information, "{Message}", message);
		}

		/// <summary>
		/// Passed to BuildMode.BuildAsync as its executor: records the .wio files of the actions the build hands to the executor, which are
		/// exactly the outdated ones (BuildAsync deleted their outputs before executing them), then runs them on the executor BuildAsync would
		/// have picked itself. Also times the execution, so the up-to-date check and the execution can be told apart.
		/// </summary>
		sealed class RecordingExecutor : ActionExecutor
		{
			readonly BuildConfiguration _buildConfiguration;
			readonly List<TargetDescriptor> _targetDescriptors;
			readonly ILogger _logger;
			ActionExecutor? _inner;

			// Full paths of the .wio files the executed actions produce, how many actions ran, and Stopwatch timestamps of the start and end of
			// the execution (zero when it did not run)
			public List<string> ChangedWio { get; } = [];
			public int ExecutedActionCount { get; private set; }
			public long StartTimestamp { get; private set; }
			public long EndTimestamp { get; private set; }

			/// <param name="buildConfiguration">The build configuration, which picks the executor</param>
			/// <param name="targetDescriptors">The targets being built</param>
			/// <param name="precreated">An executor created ahead of the build so its startup overlaps the makefile, as BuildMode does; owned and
			/// disposed by this one. Without it the executor is picked when there are actions to run.</param>
			/// <param name="logger">Logger for output</param>
			public RecordingExecutor(BuildConfiguration buildConfiguration, List<TargetDescriptor> targetDescriptors, ActionExecutor? precreated, ILogger logger)
				: base(logger)
			{
				_buildConfiguration = buildConfiguration;
				_targetDescriptors = targetDescriptors;
				_logger = logger;
				_inner = precreated;
			}

			/// <inheritdoc/>
			public override string Name => _inner?.Name ?? "WhyInclude recording";

			/// <inheritdoc/>
			public override bool VerifyOutputs => _inner?.VerifyOutputs ?? true;

			/// <inheritdoc/>
			public override async Task<bool> ExecuteActionsAsync(IEnumerable<LinkedAction> ActionsToExecute, ILogger Logger)
			{
				StartTimestamp = Stopwatch.GetTimestamp();
				List<LinkedAction> actions = [.. ActionsToExecute];
				ExecutedActionCount = actions.Count;
				foreach (LinkedAction action in actions)
				{
					foreach (FileItem producedItem in action.ProducedItems)
					{
						if (producedItem.Name.EndsWith(".wio", StringComparison.Ordinal))
						{
							ChangedWio.Add(producedItem.AbsolutePath);
						}
					}
				}

				try
				{
					if (_inner == null)
					{
						if (actions.Count == 0)
						{
							return true;
						}
						_inner = Executors.ExecutorFactory.Instance.GetExecutor(_buildConfiguration, actions.Count, _targetDescriptors, _logger);
					}
					// A precreated executor also gets an empty list, which stops its startup (eg. UBA's Horde connect) as in a plain build
					return await _inner.ExecuteActionsAsync(actions, Logger);
				}
				finally
				{
					EndTimestamp = Stopwatch.GetTimestamp();
				}
			}

			/// <inheritdoc/>
			public override TelemetryExecutorEvent? GetTelemetryEvent() => _inner?.GetTelemetryEvent();

			/// <summary>
			/// Disposes the executor the actions ran on, once the build is done; Dispose does the same
			/// </summary>
			public void ReleaseExecutor()
			{
				_inner?.Dispose();
				_inner = null;
			}

			/// <inheritdoc/>
			protected override void Dispose(bool disposing)
			{
				if (disposing)
				{
					ReleaseExecutor();
				}
				base.Dispose(disposing);
			}
		}

		/// <summary>
		/// Where an IWYU run with WhyInclude spends its time, logged as one line so an agent's edit loop can be measured from the log
		/// </summary>
		readonly LoopTimings _loopTimes = new();

		sealed class LoopTimings
		{
			public double Startup;
			public double Target;
			public double Makefile;
			public double UpToDate;
			public double Execute;
			public double Build;
			public double Manifest;
			public double Notify;
			public double ServiceBuild;
			public int ExecutedActions;
			public bool ManifestWritten;

			public static double Lap(ref long start)
			{
				long now = Stopwatch.GetTimestamp();
				double seconds = Stopwatch.GetElapsedTime(start, now).TotalSeconds;
				start = now;
				return seconds;
			}

			public void Log(ILogger logger)
			{
				logger.LogInformation("WhyInclude loop: startup {Startup:0.000} s, target {Target:0.000} s, makefile {Makefile:0.000} s, build {Build:0.000} s (up-to-date check {UpToDate:0.000} s, {ExecutedActions} action(s) in {Execute:0.000} s), manifest {Manifest:0.000} s ({ManifestState}), notify {Notify:0.000} s (service build {ServiceBuild:0.000} s)",
					Startup, Target, Makefile, Build, UpToDate, ExecutedActions, Execute, Manifest, ManifestWritten ? "written" : "unchanged", Notify, ServiceBuild);
			}
		}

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
		/// Will ignore update check that .wio is newer than source files.
		/// </summary>
		[CommandLine("-IgnoreUpToDateCheck")]
		public bool IgnoreUpToDateCheck = false;

		/// <summary>
		/// If set, this will keep removed includes in #if/#endif scope at the end of updated file.
		/// Applied to non-private headers that are part of the Engine folder.
		/// </summary>
		[CommandLine("-DeprecateTag")]
		private string? _headerDeprecationTagOverride;

		public string HeaderDeprecationTag
		{
			get
			{
				if (!String.IsNullOrEmpty(_headerDeprecationTagOverride))
				{
					return _headerDeprecationTagOverride;
				}
				return EngineIncludeOrderHelper.GetLatestDeprecationDefine();
			}
			set => _headerDeprecationTagOverride = value;
		}

		/// <summary>
		/// Compare current include structure with how it would look like if WhyInclude was applied on all files
		/// </summary>
		[CommandLine("-Compare")]
		public bool Compare = false;

		/// <summary>
		/// For Development only - Will write a toc referencing all .wio files. Toc can be used by -ReadToc
		/// </summary>
		[CommandLine("-WriteToc")]
		public bool WriteToc = false;

		/// <summary>
		/// For Development only - Will read a toc to find all .wio files instead of building the code.
		/// </summary>
		[CommandLine("-ReadToc")]
		public bool ReadToc = false;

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
			_loopTimes.Startup = (DateTime.Now - Process.GetCurrentProcess().StartTime).TotalSeconds;
			long phaseStart = Stopwatch.GetTimestamp();

			Logger.LogInformation($"====================================================");
			Logger.LogInformation("Running IWYU. {PreviewMode}", Write ? "" : "(Preview mode. Add -Write to write modifications to files)");
			Logger.LogInformation($"====================================================");
			IWYUToolChain.LoadWhyInclude();

			// Create the build configuration object, and read the settings
			CommandLineArguments buildArguments = Arguments.Append(["-IWYU"]); // Add in case it is not added (it is needed for the IWYU toolchain)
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
			// The target's modules go into its WhyInclude.json once the makefile is built
			UEBuildTarget? manifestTarget = null;
			// Set when no module or path is given: build and write the WhyInclude.json, update nothing
			bool bManifestOnly = false;
			// Bringing the whole target's .wio up to date needs the target only to write its WhyInclude.json, so the target is only created
			// once the makefile is known, and not at all when the manifest on disk is the one this makefile gives (see FindReusableManifest)
			bool bDeferTarget = String.IsNullOrEmpty(moduleToUpdateName) && pathToUpdateList.Length == 0
				&& WriteActionsYaml == null && String.IsNullOrEmpty(ExportMetadataPath) && !ReadToc;
			if (bDeferTarget)
			{
				bManifestOnly = true;
				Logger.LogInformation("No -ModuleToUpdate or -PathToUpdate specified. Will bring every .wio of the target up to date and write its WhyInclude.json.");
			}
			else
			{
				using TelemetrySpan _ = UbtTracer.StartActiveSpan("CreatingTargets");
				// Create target to be able to traverse all existing modules
				Logger.LogInformation("Creating BuildTarget for {Target}...", targetName);
				UEBuildTarget target = UEBuildTarget.Create(targetDescriptors[0], buildConfiguration, Logger);
				_loopTimes.Target = LoopTimings.Lap(ref phaseStart);
				manifestTarget = target;

				if (targetDescriptors[0].Platform.IsInGroup(UnrealPlatformGroup.Microsoft))
				{
					VCEnvironment env = target.Rules.WindowsPlatform.Environment!;
					systemPaths.Add(env.ToolChainDir.FullName.Replace('\\', '/'));
					systemPaths.Add(env.WindowsSdkDir.FullName.Replace('\\', '/'));

					// WhyInclude always compiles with clang, whose intrinsic headers live in its own resource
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
				else if (targetDescriptors[0].Platform == UnrealTargetPlatform.Mac || targetDescriptors[0].Platform == UnrealTargetPlatform.IOS)
				{
					// Xcode's Developer directory holds the SDKs and the toolchain's libc++; WhyInclude's own resource directory
					// holds the clang builtins. Without these, SDK headers look like engine headers and get suggested directly.
					// Null when xcode-select finds no Xcode, for one on a non-Mac host
					DirectoryReference? developerDir = ApplePlatformSDK._DeveloperDir.Value;
					if (developerDir != null)
					{
						systemPaths.Add(developerDir.FullName);
					}
					systemPaths.Add(IWYUToolChain.WhyIncludeDirectory.FullName);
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
						// WhyIncludeService reads the target's .wio files through its WhyInclude.json, so the whole target is brought up to date
						bManifestOnly = true;
						Logger.LogInformation("No -ModuleToUpdate or -PathToUpdate specified. Will bring every .wio of the target up to date and write its WhyInclude.json.");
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

					if (UpdateDependents)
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

				if (ReadToc)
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

					// Create the make file that contains all the actions we will use to find .wio files.
					Logger.LogInformation($"Creating MakeFile for target...");
					// Use the make file to build unless -NoCompile is set. -WriteActionsYaml builds only the generated headers and writes the rest to the yaml.
					// The dependency cache is mounted while creating the makefile, which knows the target's own intermediate folder (eg. FortniteClientIWYU
					// rather than UnrealClientIWYU for targets with a unique build environment).
					CppDependencyCache? dependencyCache = (!NoCompile || WriteActionsYaml != null) ? new() : null;

					// Like BuildMode, start the executor ahead of the build: UBA's startup (storage database, server, Horde connect) then overlaps
					// creating and checking the makefile. The recording executor owns it from the start.
					// With WhyInclude the executor records the .wio files of the actions that run: BuildAsync hands it exactly the outdated
					// actions, after deleting their outputs, so those are the .wio a WhyIncludeService must re-read (even when an action fails)
					bool bWhyInclude = manifestTarget != null || bDeferTarget;
					using RecordingExecutor? recorder = bWhyInclude && dependencyCache != null && WriteActionsYaml == null
						? new(buildConfiguration, targetDescriptors, Executors.ExecutorFactory.Instance.PrecreateExecutor(buildConfiguration, targetDescriptors, Logger), Logger) : null;

					TargetMakefile makefile;
					try
					{
						makefile = await BuildMode.CreateMakefileAsync(buildConfiguration, descriptor, workingSet, Logger, dependencyCache);
					}
					finally
					{
						SourceFileMetadataCache.SaveAll();
					}
					_loopTimes.Makefile = LoopTimings.Lap(ref phaseStart);

					// Every compile unit goes into the WhyInclude.json, whatever is built or filtered below
					List<WhyIncludeLibrary.Unit>? manifestUnits = bWhyInclude ? FindWhyIncludeUnits(makefile) : null;
					// The manifest on disk when it is what writing it again gives; a deferred target is then never needed
					WhyIncludeLibrary.ReusableManifest? reusableManifest = manifestUnits != null
						? WhyIncludeLibrary.FindReusableManifest(makefile.ProjectIntermediateDirectory.FullName, GetWhyIncludeKeyHeader(makefile, manifestUnits, descriptor)) : null;
					UEBuildTarget GetManifestTarget()
					{
						if (manifestTarget == null)
						{
							using TelemetrySpan creatingTargetsSpan = UbtTracer.StartActiveSpan("CreatingTargets");
							Logger.LogInformation("Creating BuildTarget for {Target}...", targetName);
							manifestTarget = UEBuildTarget.Create(targetDescriptors[0], buildConfiguration, Logger);
						}
						return manifestTarget;
					}
					if (bDeferTarget)
					{
						if (reusableManifest == null)
						{
							GetManifestTarget();
						}
						// The time to find the manifest reusable or to create the target
						_loopTimes.Target += LoopTimings.Lap(ref phaseStart);
					}
					FileReference? manifestLocation = manifestTarget != null ? GetWhyIncludeManifestLocation(makefile, manifestTarget)
						: reusableManifest != null ? new FileReference(reusableManifest.manifest) : null;

					// The .wio files the build rewrote or deleted, null when nothing was built
					List<string>? changedWio = null;
					if (dependencyCache != null)
					{
						// With -WriteActionsYaml the makefile is cut down to the header generating actions, which are the only ones built here
						List<LinkedAction>? actionsForYaml = WriteActionsYaml != null ? SplitOutHeaderGeneratingActions(descriptor, makefile, Logger) : null;
						try
						{
							await BuildMode.BuildAsync([(descriptor, makefile)], buildConfiguration, BuildOptions.None, null, dependencyCache, Logger, executor: recorder);
						}
						catch when (recorder != null && manifestLocation != null)
						{
							// The failed actions' .wio are gone or rewritten; the service must not keep answering from the deleted ones. The manifest
							// is still written: it lists every unit, and a service answers from the .wio the build did write.
							bool bManifestChanged = WriteWhyIncludeManifest(GetManifestTarget, targetDescriptors[0], buildConfiguration, makefile, manifestUnits!, reusableManifest, Logger);
							await NotifyWhyIncludeServiceAsync(manifestLocation, recorder.ChangedWio, bManifestChanged, Logger);
							throw;
						}
						finally
						{
							dependencyCache.SaveAll();
						}
						if (recorder != null)
						{
							_loopTimes.ExecutedActions = recorder.ExecutedActionCount;
							if (recorder.StartTimestamp != 0)
							{
								_loopTimes.UpToDate = Stopwatch.GetElapsedTime(phaseStart, recorder.StartTimestamp).TotalSeconds;
								_loopTimes.Execute = Stopwatch.GetElapsedTime(recorder.StartTimestamp, recorder.EndTimestamp).TotalSeconds;
							}
						}
						_loopTimes.Build = LoopTimings.Lap(ref phaseStart);

						if (WriteActionsYaml != null && actionsForYaml != null)
						{
							// Linking the remaining actions on their own drops the dependencies on the headers that were just generated
							ActionGraph.Link(actionsForYaml, Logger);
							ActionGraph.CreateDirectoriesForProducedItems(actionsForYaml);
							await UBAExecutor.WriteActionsYamlAsync(WriteActionsYaml.FullName, actionsForYaml, UBAExecutor.GetAppliedConfig([descriptor]), Logger);
							Logger.LogInformation("Wrote {ActionCount} action(s) to {WriteActionsYaml}", actionsForYaml.Count, WriteActionsYaml);
							Logger.LogInformation("Run {WriteActionsYaml} with UbaCli, then run IWYU mode again with -NoCompile", WriteActionsYaml);
							if (bWhyInclude)
							{
								WriteWhyIncludeManifest(GetManifestTarget, targetDescriptors[0], buildConfiguration, makefile, manifestUnits!, reusableManifest, Logger);
								// No .wio was produced yet; the -NoCompile run after UbaCli tells the service
								Logger.LogInformation("Not notifying WhyIncludeService: the .wio files are produced by the actions yaml");
							}
							return 0;
						}

						if (recorder != null)
						{
							changedWio = recorder.ChangedWio;
							// The build is done: end the executor (eg. UBA's session) now rather than after the .wio files are read
							recorder.ReleaseExecutor();
						}
					}

					if (bWhyInclude)
					{
						bool bManifestChanged = WriteWhyIncludeManifest(GetManifestTarget, targetDescriptors[0], buildConfiguration, makefile, manifestUnits!, reusableManifest, Logger);
						_loopTimes.Manifest = LoopTimings.Lap(ref phaseStart);
						_loopTimes.ManifestWritten = bManifestChanged;
						// Without a build (-NoCompile, eg. after running the actions yaml with UbaCli) this run does not know which .wio changed, so the
						// service compares them all. An empty list still waits for the refreshes already queued, so the reply means the service is current.
						await NotifyWhyIncludeServiceAsync(manifestLocation!, changedWio ?? manifestUnits!.ConvertAll(x => x.wio), bManifestChanged, Logger);
						_loopTimes.Notify = LoopTimings.Lap(ref phaseStart);
						_loopTimes.Log(Logger);
					}

					if (bManifestOnly)
					{
						return 0;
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
						if (outputItem.Name.EndsWith(".wio", StringComparison.Ordinal))
						{
							tocContent.Add(outputItem.AbsolutePath);
						}
					}
				}

				// First parse all .wio files and add main entry to lookup (that is the last entry in each file)
				Logger.LogInformation("Parsing {IWYUFileCount} .wio files...", tocContent.Count);
				using TelemetrySpan parsingIwyu = UbtTracer.StartActiveSpan("ParsingIwyu");

				// Sort the toc to maintain determinism across runs.
				tocContent.Sort(StringComparer.Ordinal);

				IWYUFile?[] parsedFiles = new IWYUFile?[tocContent.Count];
				Parallel2.For(0, tocContent.Count, (index) =>
				{
					string iwyuFilePath = tocContent[index];
					try
					{
						IWYUFile iwyuFile = IWYUFile.FromWio(iwyuFilePath);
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
						Logger.LogError(e, "Failed to parse {IWYUFilePath}: {Message} - File will be deleted", iwyuFilePath, e.Message);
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
						// Any record marking the file monolithic marks the kept entry.
						infos[mainInfo.File].bMonolithicHeader |= mainInfo.bMonolithicHeader;
						Logger.LogWarning("Found {IWYUFilePath} multiple times, keeping first entry", mainInfo.File);
					}
				}
				parsingIwyu.End();

				List<(IWYUInfo mainInfo, List<IWYUInfo> generatedHeaders)> generatedHeadersToFixup = [];

				// Now traverse main infos and find additional infos and fix them up
				Logger.LogInformation($"Adding additional infos...");

				// Normalizing an info only writes to infos owned by the same .wio file, and no two .wio files
				// share an info, so this pass is safe to run in parallel. The pass after it is not: it registers
				// infos in Infos and merges include lists between infos owned by different .wio files.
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
							// Any record marking the file monolithic marks the kept entry.
							infos[info.File].bMonolithicHeader |= info.bMonolithicHeader;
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

				// Something went wrong parsing .wio files.
				if (readSuccess == 0)
				{
					return -1;
				}

				if (WriteToc)
				{
					Logger.LogInformation($"Writing TOC that references all .wio files ");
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
						// WhyInclude keeps the declaration as spelled, eg. "class\tUObject;". One made by a macro is spelled as its invocation, eg.
						// "EOS_ENUM_FORWARD_DECL(EOS_EApplicationStatus);", and is kept: no forwarding header declares a type that way.
						int lastSpace = entry.Printable.LastIndexOfAny([' ', '\t']);
						if (lastSpace == -1)
						{
							return false;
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

				info.RewrittenThisPass = WillBeRewritten(info, validPaths);
				info.RecommendedIncludePaths.EnsureCapacity(info.Includes.Count);
				foreach (IWYUIncludeEntry recommended in info.Includes)
				{
					info.RecommendedIncludePaths.Add(recommended.Full);
				}
			});

			// Once per monolithic header that would otherwise be rewritten, in path order.
			List<string> monolithicHeaders = [];
			foreach (IWYUInfo info in infos.Values)
			{
				if (info.bMonolithicHeader && IsValidForUpdate(info, validPaths, true))
				{
					monolithicHeaders.Add(info.File);
				}
			}
			monolithicHeaders.Sort(StringComparer.Ordinal);
			foreach (string monolithicHeader in monolithicHeaders)
			{
				Logger.LogInformation("{IWYUFilePath} - Not rewritten: its .wio marks it a monolithic header (FILES flag MonolithicHeader, project option monolithicHeaderMacros); the files including it are rewritten instead", monolithicHeader);
			}

			// The seen closure is costly per file, so only build it where UpdateFile will read it.
			Parallel2.ForEach(infos.Values, info =>
			{
				if (!info.RewrittenThisPass)
				{
					return;
				}
				foreach (IWYUIncludeEntry recommended in info.Includes)
				{
					recommended.Resolved?.NeedsSeenClosure = true;
				}
			});

			Logger.LogInformation($"Generating transitive include lists and forward declaration lists...");
			using (TelemetrySpan generateTransitive = UbtTracer.StartActiveSpan("GenerateTransitiveIncludeLists"))
			{
				Parallel2.ForEach(infos.Values, info =>
				{
					info.TransitiveIncludes.EnsureCapacity(300);
					CalculateTransitive(info, info, info.TransitiveIncludes, null, false, false);
					if (info.NeedsSeenClosure)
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
							// Spell it relative to the first of its module's include paths that holds it. Info paths use forward slashes on every host.
							foreach (DirectoryReference? dir in value.Module.PublicIncludePaths.Union(value.Module.InternalIncludePaths).Union(value.Module.PrivateIncludePaths).Union(value.Module.PublicSystemIncludePaths))
							{
								string dirPath = dir.FullName.Replace('\\', '/');
								if (value.File.Length > dirPath.Length && value.File[dirPath.Length] == '/' && value.File.StartsWith(dirPath, StringComparison.Ordinal))
								{
									string printable = value.File.Substring(dirPath.Length + 1);
									IWYUIncludeEntry entry = new() { Full = missingInclude.Full, Printable = printable, System = false, Resolved = value, };
									info.Includes.Add(entry);
									break;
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

				// If there is only one file in .wio it means that .gen.cpp was compiled separately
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
				if (!Write && !Compare)
				{
					return 0;
				}
			}

			if (Compare)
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

			// A monolithic header keeps its includes as written; its includers get the exact providers instead.
			if (info.bMonolithicHeader)
			{
				return false;
			}

			// If we only want to update private files we early out for non-private headers
			return info.IsPrivate || !(UpdateOnlyPrivate || info.Module?.Rules.IWYUSupport == IWYUSupport.KeepPublicAsIsForNow);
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

		/// <summary>
		/// The include changes UpdateFiles plans for one rewritten file, by full path.
		/// </summary>
		sealed class PlannedIncludeEdits
		{
			public HashSet<string> Removed = [];
			public List<string> Added = [];
		}

		/// <summary>
		/// A file may rely on what its includes include. A file this run does not rewrite keeps relying on that, so when the planned edits cut
		/// every path from it to a provider its own record needs, the planned removals along one path it has today are kept, the fewest possible.
		/// </summary>
		void KeepIncludesForDependents(Dictionary<string, IWYUInfo> infos, HashSet<string> validPaths, ConcurrentDictionary<IWYUInfo, PlannedIncludeEdits> plans, ILogger logger)
		{
			Dictionary<string, PlannedIncludeEdits> plansByFile = new(StringComparer.Ordinal);
			foreach (KeyValuePair<IWYUInfo, PlannedIncludeEdits> pair in plans)
			{
				plansByFile[pair.Key.File] = pair.Value;
			}

			// The files that reach a planned removal through what they include today
			Dictionary<string, List<string>> includers = new(StringComparer.Ordinal);
			foreach (IWYUInfo info in infos.Values)
			{
				foreach (IWYUIncludeEntry seen in info.IncludesSeenInFile)
				{
					if (!includers.TryGetValue(seen.Full, out List<string>? seenIncluders))
					{
						seenIncluders = [];
						includers.Add(seen.Full, seenIncluders);
					}
					seenIncluders.Add(info.File);
				}
			}
			HashSet<string> reachesRemoval = new(StringComparer.Ordinal);
			Queue<string> pending = new();
			foreach (KeyValuePair<string, PlannedIncludeEdits> pair in plansByFile)
			{
				if (pair.Value.Removed.Count > 0 && reachesRemoval.Add(pair.Key))
				{
					pending.Enqueue(pair.Key);
				}
			}
			while (pending.TryDequeue(out string? pendingFile))
			{
				if (includers.TryGetValue(pendingFile, out List<string>? fileIncluders))
				{
					foreach (string includer in fileIncluders)
					{
						if (reachesRemoval.Add(includer))
						{
							pending.Enqueue(includer);
						}
					}
				}
			}

			// Edges of the include graph after the planned edits; bRemoved marks a seen include the rewrite removes and nothing keeps
			void ForEachInclude(string includerFile, Action<string, bool> visit)
			{
				if (!infos.TryGetValue(includerFile, out IWYUInfo? info))
				{
					return;
				}
				plansByFile.TryGetValue(includerFile, out PlannedIncludeEdits? plan);
				foreach (IWYUIncludeEntry seen in info.IncludesSeenInFile)
				{
					bool bRemoved = plan != null && plan.Removed.Contains(seen.Full) && !(info.KeptForDependents?.Contains(seen.Full) ?? false);
					visit(seen.Full, bRemoved);
				}
				if (plan != null)
				{
					foreach (string added in plan.Added)
					{
						visit(added, false);
					}
				}
			}

			List<IWYUInfo> dependents = [.. infos.Values
				.Where(info => info.Source != null && info.Includes.Count > 0 && reachesRemoval.Contains(info.File) && !WillBeRewritten(info, validPaths))
				.OrderBy(info => info.File, StringComparer.Ordinal)];

			ConcurrentDictionary<IWYUInfo, List<string>> unreached = new();
			Parallel2.ForEach(dependents, info =>
			{
				HashSet<string> reached = new(StringComparer.Ordinal) { info.File };
				Queue<string> toVisit = new();
				toVisit.Enqueue(info.File);
				while (toVisit.TryDequeue(out string? reachedFile))
				{
					ForEachInclude(reachedFile, (target, bRemoved) =>
					{
						if (!bRemoved && reached.Add(target))
						{
							toVisit.Enqueue(target);
						}
					});
				}
				List<string> providers = [.. info.Includes.Select(include => include.Full).Where(full => !reached.Contains(full)).Distinct().OrderBy(full => full, StringComparer.Ordinal)];
				if (providers.Count > 0)
				{
					unreached[info] = providers;
				}
			});

			int keptCount = 0;
			HashSet<string> keptForFiles = new(StringComparer.Ordinal);
			foreach (IWYUInfo info in unreached.Keys.OrderBy(info => info.File, StringComparer.Ordinal))
			{
				foreach (string provider in unreached[info])
				{
					// 0-1 breadth first search over the graph as it is today, where taking a planned removal costs one
					Dictionary<string, int> distance = new(StringComparer.Ordinal) { [info.File] = 0 };
					Dictionary<string, (string From, bool bRemoved)> parent = new(StringComparer.Ordinal);
					LinkedList<string> toVisit = new();
					toVisit.AddFirst(info.File);
					while (toVisit.Count > 0)
					{
						string visitedFile = toVisit.First!.Value;
						toVisit.RemoveFirst();
						if (visitedFile == provider)
						{
							break;
						}
						int fileDistance = distance[visitedFile];
						ForEachInclude(visitedFile, (target, bRemoved) =>
						{
							int targetDistance = fileDistance + (bRemoved ? 1 : 0);
							if (!distance.TryGetValue(target, out int known) || targetDistance < known)
							{
								distance[target] = targetDistance;
								parent[target] = (visitedFile, bRemoved);
								if (bRemoved)
								{
									toVisit.AddLast(target);
								}
								else
								{
									toVisit.AddFirst(target);
								}
							}
						});
					}
					if (!distance.TryGetValue(provider, out int providerDistance) || providerDistance == 0)
					{
						continue;
					}
					for (string node = provider; node != info.File && parent.ContainsKey(node);)
					{
						(string from, bool bRemoved) = parent[node];
						if (bRemoved)
						{
							IWYUInfo includer = infos[from];
							includer.KeptForDependents ??= new(StringComparer.Ordinal);
							if (includer.KeptForDependents.Add(node))
							{
								++keptCount;
							}
						}
						node = from;
					}
					keptForFiles.Add(info.File);
				}
			}

			logger.LogInformation("Kept {KeptCount} planned include removals that {FileCount} files outside the update rely on transitively", keptCount, keptForFiles.Count);
		}

		/// <summary>
		/// Index of the last #define or #undef in the first include block that an include after it can rely on, or -1. The block ends as in
		/// UpdateFiles' placement scan. A new include placed above such a line could pull a header in before it is configured.
		/// </summary>
		static int GetLastConfigurationLineInFirstIncludeBlock(string[] lines, out int firstIncludeBlockEnd)
		{
			firstIncludeBlockEnd = lines.Length;
			int result = -1;
			int pendingConfigurationLine = -1;
			int contiguousNonIncludeLineCount = 0;
			bool bSeenInclude = false;
			for (int index = 0; index < lines.Length; ++index)
			{
				ReadOnlySpan<char> trimmedLine = lines[index].AsSpan().TrimStart();
				ReadOnlySpan<char> directive = trimmedLine;
				bool bStartsWithHash = directive.Length > 0 && directive[0] == '#';
				if (bStartsWithHash)
				{
					directive = directive.Slice(1).TrimStart();
				}

				if (!bStartsWithHash || !directive.StartsWith("include", StringComparison.Ordinal))
				{
					if (!trimmedLine.IsEmpty)
					{
						++contiguousNonIncludeLineCount;
					}
					if (bSeenInclude && (contiguousNonIncludeLineCount > 10 || trimmedLine.StartsWith("#if", StringComparison.Ordinal)))
					{
						firstIncludeBlockEnd = index;
						break;
					}
					if (bStartsWithHash && (directive.StartsWith("define", StringComparison.Ordinal) || directive.StartsWith("undef", StringComparison.Ordinal)))
					{
						pendingConfigurationLine = index;
					}
					continue;
				}

				contiguousNonIncludeLineCount = 0;
				bSeenInclude = true;
				result = pendingConfigurationLine;
				ReadOnlySpan<char> includeSpan = directive.Slice("include".Length).TrimStart();
				if (includeSpan.IsEmpty || (includeSpan[0] != '"' && includeSpan[0] != '<'))
				{
					firstIncludeBlockEnd = index;
					break;
				}
			}
			return result;
		}

		/// <summary>
		/// Index of the last kept #include, after the first include block and before any code, that follows a #define or #undef there and sits in
		/// the #if branch of the file's first include, or -1. New includes placed in the first include block would be read before that configuration.
		/// </summary>
		static int GetConfiguredIncludeAfterFirstIncludeBlock(string[] lines, int firstIncludeBlockEnd, Func<string, bool> isRemoved)
		{
			int result = -1;
			// Every #if, #elif and #else opens a branch of its own, so an include in another branch at the same depth (eg. another platform's) is
			// never taken for one in the first include's branch. Branch 0 is the file outside any #if.
			List<int> openBranches = [];
			int nextBranch = 1;
			int firstIncludeBranch = -1;
			bool bConfigured = false;
			for (int index = 0; index < lines.Length; ++index)
			{
				ReadOnlySpan<char> trimmedLine = lines[index].AsSpan().Trim();
				if (trimmedLine.Length > 0 && trimmedLine[0] == '#')
				{
					ReadOnlySpan<char> directive = trimmedLine.Slice(1).TrimStart();
					if (directive.StartsWith("if", StringComparison.Ordinal))
					{
						openBranches.Add(nextBranch++);
					}
					else if (directive.StartsWith("el", StringComparison.Ordinal))
					{
						if (openBranches.Count > 0)
						{
							openBranches[^1] = nextBranch++;
						}
					}
					else if (directive.StartsWith("endif", StringComparison.Ordinal))
					{
						if (openBranches.Count > 0)
						{
							openBranches.RemoveAt(openBranches.Count - 1);
						}
					}
					else if (directive.StartsWith("include", StringComparison.Ordinal))
					{
						int branch = openBranches.Count > 0 ? openBranches[^1] : 0;
						firstIncludeBranch = firstIncludeBranch == -1 ? branch : firstIncludeBranch;
						ReadOnlySpan<char> includeSpan = directive.Slice("include".Length).TrimStart();
						bool bQuotedOrAngled = !includeSpan.IsEmpty && (includeSpan[0] == '"' || includeSpan[0] == '<');
						if (index >= firstIncludeBlockEnd && bConfigured && bQuotedOrAngled && branch == firstIncludeBranch && !isRemoved(lines[index]))
						{
							result = index;
						}
					}
					else if (index >= firstIncludeBlockEnd && (directive.StartsWith("define", StringComparison.Ordinal) || directive.StartsWith("undef", StringComparison.Ordinal)))
					{
						bConfigured = true;
					}
					continue;
				}

				bool bComment = trimmedLine.StartsWith("//", StringComparison.Ordinal) || trimmedLine.StartsWith("/*", StringComparison.Ordinal) || trimmedLine.StartsWith("*", StringComparison.Ordinal);
				if (index >= firstIncludeBlockEnd && !bComment && trimmedLine.IndexOfAny(';', '{', '}') != -1)
				{
					break;
				}
			}
			return result;
		}

		[SuppressMessage("Maintainability", "CA1505:Avoid unmaintainable code", Justification = "@TODO Refactor into smaller methods")]
		int UpdateFiles(Dictionary<string, IWYUInfo> infos, HashSet<string> validPaths, string platformHeaderName, ILogger logger)
		{
			SortedDictionary<string, List<string>>? sortedLog = null;
			if (!Write)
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

			// With Plans set, only records which seen includes the rewrite would remove and which includes it would add.
			void UpdateFile(IWYUInfo info, ConcurrentDictionary<IWYUInfo, PlannedIncludeEdits>? plans)
			{
				if (!WillBeRewritten(info, validPaths))
				{
					return;
				}

				bool isCpp = info.IsCpp;
				bool isInternal = info.File.Contains("/Internal/", StringComparison.Ordinal);

				if (plans == null)
				{
					Interlocked.Increment(ref filesParseCount);
				}

				string matchingH = "";
				if (isCpp)
				{
					int lastSlash = info.File.LastIndexOf('/') + 1;
					matchingH = info.File.Substring(lastSlash, info.File.Length - lastSlash - 4) + ".h";
				}

				Dictionary<string, string> transitivelyIncluded = [];
				SortedSet<string> cleanedupIncludes = [];
				Dictionary<string, string> cleanedupIncludePaths = [];
				SortedSet<string> forwardDeclarationsToAdd = [];

				// Includes still going to be written; only these may excuse another, so nothing is skipped in favor of a header that is itself skipped.
				// A suppressed include is covered by whichever live include excused it, since that include's closure contains its own.
				HashSet<string> liveIncludePaths = [];
				foreach (IWYUIncludeEntry recommended in info.Includes)
				{
					bool skipped = info.File == recommended.Full || (isCpp && recommended.Full.EndsWith(".generated.h", StringComparison.Ordinal));
					if (!skipped)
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
					if (info.File == include.Full) // Sometimes WhyInclude outputs include to the same file if .gen.cpp is inlined and includes file with slightly different path. just skip those
					{
						keep = false;
					}
					else if (isCpp && matchingH == nameWithoutPath)
					{
						keep = true;
					}
					else if (!NoTransitiveIncludes)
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
						cleanedupIncludePaths.TryAdd(quotedPrintable, include.Full);
					}
				}

				// We don't remove seen includes that are redundant because they are included through other includes that are needed.
				if (!RemoveRedundantIncludes)
				{
					List<string> toReadd = [];
					foreach (IWYUIncludeEntry seen in info.IncludesSeenInFile)
					{
						string quotedPrintable = seen.System ? $"<{seen.Printable}>" : $"\"{seen.Printable}\"";
						if (!cleanedupIncludes.Contains(quotedPrintable) && info.TransitiveIncludes.Contains(seen.Full))
						{
							cleanedupIncludes.Add(quotedPrintable);
							cleanedupIncludePaths.TryAdd(quotedPrintable, seen.Full);
						}
					}
				}

				// Ignore forward declarations for cpp files. They are very rarely needed and we let the user add them manually instead
				if (!isCpp)
				{
					foreach (IWYUForwardEntry forwardDeclaration in info.ForwardDeclarations)
					{
						bool add = forwardDeclaration.Present == false;
						if (!NoTransitiveIncludes)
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
				Dictionary<string, string> seenIncludePaths = [];
				foreach (IWYUIncludeEntry seenInclude in info.IncludesSeenInFile)
				{
					if (seenInclude.Printable.EndsWith(".ipp", StringComparison.Ordinal)) // Abuse this to make sure we never remove .ipp includes
					{
						includesToAdd.Remove($"\"{seenInclude.Printable}\"");
						continue;
					}

					string quotedSeen = seenInclude.System ? $"<{seenInclude.Printable}>" : $"\"{seenInclude.Printable}\"";
					seenIncludes.Add(quotedSeen);
					seenIncludePaths.TryAdd(quotedSeen, seenInclude.Full);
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

					bool bKeptForDependents = info.KeptForDependents != null && seenIncludePaths.TryGetValue(include, out string? seenPath) && info.KeptForDependents.Contains(seenPath);
					if (!forceKeep && !forceKeepScope && !bKeptForDependents && !cleanedupIncludes.Contains(include))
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

				// If code file last write time is newer than .wio file this means that it is not up to date and needs to compile before we can apply anything
				if (!IgnoreUpToDateCheck)
				{
					FileInfo iwyuFileInfo = new(info.Source!.Name!);
					FileInfo codeFileInfo = new(info.File!);
					if (codeFileInfo.LastWriteTime > iwyuFileInfo.LastWriteTime)
					{
						if (plans == null)
						{
							Interlocked.Increment(ref outOfDateCount);
						}
						return;
					}
				}

				if (plans != null)
				{
					PlannedIncludeEdits plan = new();
					foreach (string removedInclude in linesToRemove.Values)
					{
						if (seenIncludePaths.TryGetValue(removedInclude, out string? removedPath))
						{
							plan.Removed.Add(removedPath);
						}
					}
					foreach (string addedInclude in includesToAdd)
					{
						if (cleanedupIncludePaths.TryGetValue(addedInclude, out string? addedPath))
						{
							plan.Added.Add(addedPath);
						}
					}
					plans[info] = plan;
					return;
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
					int lastConfigurationLineIndex = GetLastConfigurationLineInFirstIncludeBlock(existingLines, out int firstIncludeBlockEnd);
					int configuredIncludeLineIndex = GetConfiguredIncludeAfterFirstIncludeBlock(existingLines, firstIncludeBlockEnd, line => linesToRemove.ContainsKey(line));
					int configuredIncludeNewIndex = -1;

					for (int oldLineIndex = 0; oldLineIndex < existingLines.Length; ++oldLineIndex)
					{
						string oldLine = existingLines[oldLineIndex];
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
							else if (linesToAdd.Count != 0 && isInFirstIncludeBlock && configuredIncludeLineIndex == -1 && oldLineIndex > lastConfigurationLineIndex && (!isCpp || lastSeenIncludeBeforeCode != -1))
							{
								string lineToAdd = linesToAdd.First();
								if (String.Compare(lineToAdd, oldLine, StringComparison.Ordinal) < 0)
								{
									newLines.Add(lineToAdd);
									linesToAdd.Remove(lineToAdd);
								}
							}

							newLines.Add(oldLine);
							if (oldLineIndex == configuredIncludeLineIndex)
							{
								configuredIncludeNewIndex = newLines.Count - 1;
							}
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

					if (linesToAdd.Count > 0 && configuredIncludeNewIndex != -1)
					{
						// The .generated.h has to stay the last include, as in the branch below
						int insertPos = configuredIncludeNewIndex + 1;
						if (newLines[configuredIncludeNewIndex].Contains(".generated.h", StringComparison.Ordinal) || newLines[configuredIncludeNewIndex].Contains(".gen.h", StringComparison.Ordinal))
						{
							--insertPos;
						}

						newLines.InsertRange(insertPos, linesToAdd);
						if (lastSeenIncludeBeforeCode >= insertPos)
						{
							lastSeenIncludeBeforeCode += linesToAdd.Count;
						}
						// Forward declarations go after the new includes, which end at the configured include's new index (it moved past them if it
						// is the .generated.h), and not in an existing forward declaration block that comes before them
						lastSeenIncludeBeforeCode = Math.Max(lastSeenIncludeBeforeCode, configuredIncludeNewIndex + linesToAdd.Count);
						if (firstForwardDeclareLineIndex >= insertPos)
						{
							firstForwardDeclareLineIndex += linesToAdd.Count;
						}
						else
						{
							firstForwardDeclareLineIndex = -1;
						}
					}
					else if (linesToAdd.Count > 0)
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

			ConcurrentDictionary<IWYUInfo, PlannedIncludeEdits> plans = new();
			Parallel2.ForEach(infos.Values, info =>
			{
				try
				{
					UpdateFile(info, plans);
				}
				catch (Exception)
				{
					// Reported by the rewrite below
				}
			});
			KeepIncludesForDependents(infos, validPaths, plans, logger);

			Parallel2.ForEach(infos.Values, info =>
			{
				try
				{
					UpdateFile(info, null);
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
				"Parsed {FilesParseCount} and updated {UpdatedFilesCount} files (Found {OutOfDateCount} .wio files out of date)",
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

			if (!NoP4)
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
		static void CalculateTransitive(IWYUInfo root, IWYUInfo info, HashSet<string> transitiveIncludes, HashSet<string>? transitiveForwardDeclarations, bool useSeenIncludes, bool skipPendingRemovals)
		{
			List<IWYUIncludeEntry> includes = useSeenIncludes ? info.IncludesSeenInFile : info.Includes;
			foreach (IWYUIncludeEntry include in includes)
			{
				string key = include.Full;

				// Skip includes this pass will delete, so one file is never promised a header another file is losing.
				if (skipPendingRemovals && info.RewrittenThisPass && !info.RecommendedIncludePaths.Contains(key))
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
					CalculateTransitive(root, include.Resolved, transitiveIncludes, transitiveForwardDeclarations, useSeenIncludes, skipPendingRemovals);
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
