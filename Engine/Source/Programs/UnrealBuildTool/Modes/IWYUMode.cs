// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Concurrent;
using System.Collections.Immutable;
using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Text;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;
using UnrealBuildBase;
using UnrealBuildTool.Actions.ResultStore;
using UnrealBuildTool.Storage.Impl;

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
		/// All symbols that caused this header to be included. Read from the .wio only for -ExportMetadata.
		/// </summary>
		public IReadOnlyList<string> Reasons { get; set; } = [];

		/// <summary>
		/// Reference to file info. Not populated from the .wio file
		/// </summary>
		public IWYUInfo? Resolved;

		/// <summary>
		/// For a file without a record of its own, what it includes in the translation units' include graphs
		/// </summary>
		public List<IWYUIncludeEntry>? UnrecordedIncludes;

		/// <summary>
		/// For a kept include of a file without a record, the seen closure of UnrecordedIncludes
		/// </summary>
		public (HashSet<string> Includes, HashSet<string> ForwardDeclarations)? UnrecordedSeenClosure;

		/// <summary>
		/// Decides if printable should be #include quote or angle bracket
		/// </summary>
		public bool System { get; set; }

		/// <summary>
		/// If true #include was found inside a declaration such as a namespace or class/struct/function
		/// </summary>
		public bool InsideDecl { get; set; }

		/// <summary>
		/// 1-based line of the first use of what this kept include delivers when an #include sits on or after it, else 0; the include stays above it
		/// </summary>
		public int RequiredBeforeLine { get; set; }

		/// <summary>
		/// 1-based #if/#ifdef/#ifndef/#elif/#else lines, outermost first, enclosing every use of this include; empty when any use is unconditional
		/// </summary>
		public int[] ConditionLines { get; set; } = [];

		/// <summary>
		/// The condition lines of each separate conditional block holding uses; ConditionLines is their common prefix
		/// </summary>
		public int[][] ConditionChains { get; set; } = [];

		/// <summary>
		/// 1-based line of the #include this seen include is, 0 when the .wio does not state it
		/// </summary>
		public int Line { get; set; }

		/// <summary>
		/// The file's other needs that export this one
		/// </summary>
		public string[] Facades { get; set; } = [];

		/// <summary>
		/// The file's other needs this one must precede
		/// </summary>
		public string[] Before { get; set; } = [];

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

		/// <summary>
		/// Files of the translation unit that declare or define the entity before the use
		/// </summary>
		public string[] Providers { get; set; }

		/// <summary>
		/// The condition lines of each separate conditional block holding uses, as IWYUIncludeEntry's; null or empty when one use is unconditional
		/// </summary>
		public int[][]? ConditionChains { get; set; }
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
		public bool MonolithicHeader;

		/// <summary>
		/// True if the .wio states needs and seen include lines (schema revision 63): <see cref="Includes"/> are then the needs, and only seen includes are removed
		/// </summary>
		public bool HasNeeds;

		/// <summary>
		/// True if a rewritten file recommends this one, the only case where <see cref="SeenTransitiveIncludes"/> is read.
		/// </summary>
		public bool NeedsSeenClosure;

		/// <summary>
		/// For a rewritten cpp, the seen include of its matching header when no recommended include names it; always kept
		/// </summary>
		public IWYUIncludeEntry? SeenMatchingHeader;

		/// <summary>
		/// Full paths of seen includes UpdateFiles would remove but keeps, because a file that is not rewritten reaches a provider it needs only through them.
		/// </summary>
		public HashSet<string>? KeptForDependents;

		/// <summary>
		/// Includes a generated source inlined into this file needs and the file does not include, mapped to that generated source
		/// </summary>
		public Dictionary<string, string>? GeneratedSourceNeeds;

		/// <summary>
		/// ThirdParty/toolchain includes the .wio keeps that this file does not spell, kept out of <see cref="Includes"/>
		/// </summary>
		public List<IWYUIncludeEntry>? UnspelledExternalIncludes;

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
		/// Reads the .wio record of one action through WhyInclude.Ubt.dll: its files in order (main file last) with their includes, forward
		/// declarations, seen and missing includes, and reasons when readReasons is set. The include graph goes into includeGraph.
		/// </summary>
		public static IWYUFile FromWio(string wioPath, bool readReasons, ConcurrentDictionary<string, ConcurrentDictionary<string, byte>> includeGraph)
		{
			IWYUFile result = new() { Name = wioPath };
			IWYUInfo? info = null;
			List<string>? reasons = null;
			Dictionary<IWYUInfo, List<IWYUIncludeEntry>> needs = [];
			bool statesLines = false;
			WhyIncludeLibrary.ReadWio(wioPath,
				file =>
				{
					info = new() { File = file.File, MonolithicHeader = file.MonolithicHeader };
					info.Includes.Capacity = file.IncludeCount;
					info.ForwardDeclarations.Capacity = file.ForwardCount;
					info.IncludesSeenInFile.Capacity = file.SeenCount;
					info.MissingIncludes.Capacity = file.MissingCount;
					result.Files.Add(info);
				},
				include =>
				{
					statesLines |= include.Line > 0;
					(include.List == 0 ? info!.Includes : info!.IncludesSeenInFile)
						.Add(new IWYUIncludeEntry { Full = include.FullPath, Printable = include.Printable, Reasons = readReasons ? reasons = [] : [], System = include.Angled, InsideDecl = include.InsideDeclaration, RequiredBeforeLine = include.RequiredBeforeLine, ConditionLines = include.ConditionLines ?? [], ConditionChains = include.ConditionChains ?? [], Line = include.Line });
				},
				readReasons ? reason => reasons!.Add(reason) : null,
				forward => info!.ForwardDeclarations.Add(new IWYUForwardEntry { Printable = forward.Printable, Present = forward.Present, Providers = forward.Providers, ConditionChains = forward.ConditionChains }),
				missing => info!.MissingIncludes.Add(new IWYUMissingInclude { Full = missing }),
				(includer, included) =>
				{
					// Every unit repeats the edges of the headers it shares, so look before taking a lock.
					ConcurrentDictionary<string, byte> includedFiles = includeGraph.GetOrAdd(includer, _ => new());
					if (!includedFiles.ContainsKey(included))
					{
						includedFiles.TryAdd(included, 0);
					}
				},
				need =>
				{
					if (!needs.TryGetValue(info!, out List<IWYUIncludeEntry>? fileNeeds))
					{
						needs[info!] = fileNeeds = [];
					}
					fileNeeds.Add(new IWYUIncludeEntry { Full = need.FullPath, Printable = need.Printable, System = need.Angled, RequiredBeforeLine = need.RequiredBeforeLine, ConditionLines = need.ConditionLines, ConditionChains = need.ConditionChains ?? [], Facades = need.Facades, Before = need.Before ?? [] });
				});
			// A record that states lines or needs states every file's needs, so a file without one needs nothing
			if (statesLines || needs.Count != 0)
			{
				foreach (IWYUInfo file in result.Files)
				{
					UseNeeds(file, needs.GetValueOrDefault(file) ?? []);
				}
			}
			return result;
		}

		/// <summary>
		/// Makes a file's needs its Includes, keeping the reasons and spelling of a kept include of the same file; a kept include inside a
		/// declaration stays a need.
		/// </summary>
		internal static void UseNeeds(IWYUInfo info, List<IWYUIncludeEntry> needs)
		{
			Dictionary<string, IWYUIncludeEntry> kept = [];
			foreach (IWYUIncludeEntry include in info.Includes)
			{
				kept.TryAdd(include.Full, include);
			}
			HashSet<string> needed = [];
			foreach (IWYUIncludeEntry need in needs)
			{
				needed.Add(need.Full);
				if (kept.TryGetValue(need.Full, out IWYUIncludeEntry? include))
				{
					need.Reasons = include.Reasons;
					need.InsideDecl = include.InsideDecl;
					need.Printable = include.Printable;
					need.System = include.System;
				}
			}
			foreach (IWYUIncludeEntry include in info.Includes)
			{
				if (include.InsideDecl && needed.Add(include.Full))
				{
					needs.Add(include);
				}
			}
			info.Includes = needs;
			info.HasNeeds = true;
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
		public bool NoWhyIncludeNotify = false;

		/// <summary>
		/// Seconds to wait for a WhyIncludeService to answer from the rewritten .wio files before warning that it may be stale
		/// </summary>
		[CommandLine("-WhyIncludeNotifyTimeout=")]
		public int WhyIncludeNotifyTimeout = 120;

		/// <summary>
		/// Runs the IWYU actions longest first, by the timings earlier runs recorded (Foreman's policy, kept by WhyInclude.Ubt.dll), and
		/// records this run's timings. On by default, -NoWhyIncludeOrderByDuration keeps BuildAsync's order. Needs a WhyInclude.Ubt.dll that
		/// has the duration entries.
		/// </summary>
		[CommandLine("-WhyIncludeOrderByDuration")]
		[CommandLine("-NoWhyIncludeOrderByDuration", Value = "false")]
		public bool WhyIncludeOrderByDuration = true;

		/// <summary>
		/// The timings file -WhyIncludeOrderByDuration reads and updates, by default Engine/Saved/UnrealBuildTool/WhyIncludeDurations.json
		/// </summary>
		[CommandLine("-WhyIncludeDurationHistory=")]
		public FileReference? WhyIncludeDurationHistory = null;

		/// <summary>
		/// Tells the WhyIncludeService serving <paramref name="manifest"/>, if one listens, which .wio files changed, and waits until it answers from them
		/// </summary>
		async Task NotifyWhyIncludeServiceAsync(FileReference manifest, IReadOnlyCollection<string> changedWio, bool manifestChanged, ILogger logger)
		{
			if (NoWhyIncludeNotify)
			{
				logger.LogInformation("Not notifying WhyIncludeService (-NoWhyIncludeNotify)");
				return;
			}
			double? buildSeconds = await WhyIncludeLibrary.NotifyAsync(manifest.FullName, [.. changedWio], manifestChanged, Math.Max(1, WhyIncludeNotifyTimeout), WhyIncludeLog(logger));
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
						bool headerCheck = source != null && source.Name.EndsWith(".h.cpp", StringComparison.Ordinal) && makefile.InternalDependencies.Contains(source);
						units.Add(new WhyIncludeLibrary.Unit(producedItem.AbsolutePath, source?.AbsolutePath, headerCheck));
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

			List<WhyIncludeLibrary.ManifestPch>? pch = WhyIncludeLibrary.WritesPch ? GetWhyIncludePchDecisions(descriptor, buildConfiguration, logger) : null;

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
		/// Extensions VCToolChain gives a compile's dependency list: .dep.json for MSVC, .d for clang
		/// </summary>
		private static readonly ImmutableArray<string> s_dependencyListExtensions = [".dep.json", ".d"];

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
					return s_dependencyListExtensions.Select(x => new FileInfo(normal.FullName + x)).Where(x => x.Exists).MaxBy(x => x.LastWriteTimeUtc)?.FullName;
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
		/// The timings file to order the actions by and record them in, null under -NoWhyIncludeOrderByDuration or when the loaded
		/// WhyInclude.Ubt.dll can't do it
		/// </summary>
		string? GetDurationHistory(ILogger logger)
		{
			if (!WhyIncludeOrderByDuration)
			{
				return null;
			}
			if (!WhyIncludeLibrary.OrdersByDuration)
			{
				logger.LogDebug("Not ordering actions by duration: this WhyInclude.Ubt.dll can't");
				return null;
			}
			return (WhyIncludeDurationHistory ?? FileReference.Combine(Unreal.EngineDirectory, "Saved", "UnrealBuildTool", "WhyIncludeDurations.json")).FullName;
		}

		/// <summary>
		/// Passed to BuildMode.BuildAsync as its executor: records the .wio files of the actions the build hands to the executor, which are
		/// exactly the outdated ones (BuildAsync deleted their outputs before executing them), then runs them on the executor BuildAsync would
		/// have picked itself. Also times the execution, so the up-to-date check and the execution can be told apart.
		/// With a duration history (-WhyIncludeOrderByDuration) it also runs the actions longest first and records how long they took.
		/// </summary>
		sealed class RecordingExecutor : ActionExecutor
		{
			readonly BuildConfiguration _buildConfiguration;
			readonly List<TargetDescriptor> _targetDescriptors;
			readonly string? _durationHistory;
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
			/// <param name="durationHistory">The timings file to order the actions by and record them in, null to leave the order alone</param>
			/// <param name="logger">Logger for output</param>
			public RecordingExecutor(BuildConfiguration buildConfiguration, List<TargetDescriptor> targetDescriptors, ActionExecutor? precreated, string? durationHistory, ILogger logger)
				: base(logger)
			{
				_buildConfiguration = buildConfiguration;
				_targetDescriptors = targetDescriptors;
				_durationHistory = durationHistory;
				_logger = logger;
				_inner = precreated;
			}

			/// <inheritdoc/>
			public override string Name => _inner?.Name ?? "WhyInclude recording";

			/// <inheritdoc/>
			public override bool VerifyOutputs => _inner?.VerifyOutputs ?? true;

			/// <inheritdoc/>
			public override async Task<bool> ExecuteActionsAsync(IEnumerable<LinkedAction> actionsToExecute, ILogger logger)
			{
				StartTimestamp = Stopwatch.GetTimestamp();
				List<LinkedAction> actions = [.. actionsToExecute];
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
					if (_durationHistory == null || actions.Count == 0)
					{
						// A precreated executor also gets an empty list, which stops its startup (eg. UBA's Horde connect) as in a plain build
						return await _inner.ExecuteActionsAsync(actions, logger);
					}

					(actions, string?[] wio) = OrderByDuration(actions, [.. actions.Select(GetWio)], _durationHistory, _logger);
					bool success = await _inner.ExecuteActionsAsync(actions, logger);
					await RecordDurationsAsync(actions, wio, _durationHistory, _logger);
					return success;
				}
				finally
				{
					EndTimestamp = Stopwatch.GetTimestamp();
				}
			}

			/// <summary>
			/// Returns <paramref name="actions"/> and their <paramref name="wio"/> longest first: each action is ranked by its place in
			/// WhyInclude's duration order (long head, unmeasured, the rest longest first), raised to its prerequisites' so no action sorts
			/// before one it waits for, ties keeping BuildAsync's order. UBA registers the actions in list order (their SortIndex is the
			/// position it gives them) and runs the ready ones in that order, so this is the priority it gives them; it overrides
			/// HighPriority, which the duration order mostly agrees with for header units.
			/// </summary>
			static (List<LinkedAction>, string?[]) OrderByDuration(List<LinkedAction> actions, string?[] wio, string durationHistory, ILogger logger)
			{
				int[] order;
				try
				{
					order = WhyIncludeLibrary.OrderByDuration(durationHistory, wio, WhyIncludeLog(logger));
				}
				catch (Exception ex)
				{
					logger.LogWarning("Not ordering actions by duration: {Message}", ex.Message);
					return (actions, wio);
				}
				if (order.Length != actions.Count)
				{
					logger.LogWarning("Not ordering actions by duration: WhyInclude.Ubt.dll returned {Count} places for {ActionCount} actions", order.Length, actions.Count);
					return (actions, wio);
				}

				int[] place = new int[actions.Count];
				for (int index = 0; index < order.Length; ++index)
				{
					place[order[index]] = index;
				}
				Dictionary<LinkedAction, int> indexOf = new(actions.Count, ReferenceEqualityComparer.Instance);
				for (int index = 0; index < actions.Count; ++index)
				{
					indexOf[actions[index]] = index;
				}

				// An action's rank is the latest place among it and the prerequisites being executed with it (up-to-date ones don't wait)
				int[] rank = new int[actions.Count];
				Array.Fill(rank, -1);
				int Rank(int index)
				{
					if (rank[index] < 0)
					{
						int value = place[index];
						foreach (LinkedAction prerequisite in actions[index].PrerequisiteActions)
						{
							if (indexOf.TryGetValue(prerequisite, out int prerequisiteIndex))
							{
								value = Math.Max(value, Rank(prerequisiteIndex));
							}
						}
						rank[index] = value;
					}
					return rank[index];
				}

				// OrderBy is stable, so equal ranks keep BuildAsync's order
				int[] sorted = [.. Enumerable.Range(0, actions.Count).OrderBy(Rank)];
				return ([.. sorted.Select(index => actions[index])], [.. sorted.Select(index => wio[index])]);
			}

			/// <summary>
			/// Hands WhyInclude.Ubt.dll how long each action with a .wio took this run, and where it ran, from the results UBA stored. Only an
			/// action whose .wio exists ran: BuildAsync deleted the outputs of every action it handed over, so the result of one the build
			/// stopped before is an earlier run's and is not read. Cache hits carry no time; a remote run is told by its
			/// "[RemoteExecutor: host]" description.
			/// </summary>
			static async Task RecordDurationsAsync(List<LinkedAction> actions, string?[] wio, string durationHistory, ILogger logger)
			{
				try
				{
					(string Key, double Milliseconds, string? ExecutingHost, bool bSucceeded)?[] rows = new (string, double, string?, bool)?[actions.Count];
					await using ContentAddressableActionResultStore resultStore = new(new FileSystemStorageProvider(), logger);
					await Parallel.ForAsync(0, actions.Count, async (index, cancellationToken) =>
					{
						string? key = wio[index];
						if (key == null || !File.Exists(key))
						{
							return;
						}
						ActionResult? result = null;
						try
						{
							result = await resultStore.LoadResultAsync(actions[index], cancellationToken);
						}
						catch (Exception ex) when (ex is not OperationCanceledException)
						{
						}
						if (result != null && result.Metrics.ExecutionTime > TimeSpan.Zero)
						{
							rows[index] = (key, result.Metrics.ExecutionTime.TotalMilliseconds, GetExecutingHost(result.Description), result.Success);
						}
					});
					WhyIncludeLibrary.RecordDurations(durationHistory, [.. rows.OfType<(string, double, string?, bool)>()], WhyIncludeLog(logger));
				}
				catch (Exception ex) when (ex is not OperationCanceledException)
				{
					logger.LogWarning("Not recording action durations: {Message}", ex.Message);
				}
			}

			/// <summary>
			/// The .wio an action produces, which keys its timings, null when it produces none
			/// </summary>
			static string? GetWio(LinkedAction action)
			{
				return action.ProducedItems.FirstOrDefault(x => x.Name.EndsWith(".wio", StringComparison.Ordinal))?.AbsolutePath;
			}

			/// <summary>
			/// The remote host UBA's "[RemoteExecutor: host]" description suffix names, null for an action that ran on this machine
			/// </summary>
			static string? GetExecutingHost(string description)
			{
				const string Prefix = "[RemoteExecutor: ";
				int start = description.LastIndexOf(Prefix, StringComparison.Ordinal);
				if (start < 0)
				{
					return null;
				}
				start += Prefix.Length;
				int end = description.IndexOf(']', start);
				return end < 0 ? null : description[start..end];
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
		/// For development: logs every need's decision and excusing chain for files whose path contains one of these ';'-separated texts
		/// </summary>
		[CommandLine("-ExplainFile=")]
		public string ExplainFile = "";

		/// <summary>
		/// Export resolved IWYU metadata to a JSON file for external tools.
		/// </summary>
		[CommandLine("-ExportMetadata=")]
		public string? ExportMetadataPath;

		// Without -ModuleToUpdate every -Module is updated (-Module=A+B builds and updates both)
		internal static List<string> GetModuleToUpdateNames(string? moduleToUpdate, IEnumerable<string> onlyModuleNames)
		{
			if (!String.IsNullOrEmpty(moduleToUpdate))
			{
				return [moduleToUpdate];
			}

			return [.. onlyModuleNames];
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
		/// <param name="arguments">Command line arguments</param>
		/// <returns>Exit code</returns>
		/// <param name="logger"></param>
		[SuppressMessage("Maintainability", "CA1505:Avoid unmaintainable code", Justification = "@TODO Refactor into smaller methods")]
		public async Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			arguments.ApplyTo(this);
			_loopTimes.Startup = (DateTime.Now - Process.GetCurrentProcess().StartTime).TotalSeconds;
			long phaseStart = Stopwatch.GetTimestamp();

			logger.LogInformation($"====================================================");
			logger.LogInformation("Running IWYU. {PreviewMode}", Write ? "" : "(Preview mode. Add -Write to write modifications to files)");
			logger.LogInformation($"====================================================");
			IWYUToolChain.LoadWhyInclude();

			// Create the build configuration object, and read the settings
			CommandLineArguments buildArguments = arguments.Append(["-IWYU"]); // Add in case it is not added (it is needed for the IWYU toolchain)
			BuildConfiguration buildConfiguration = new();
			XmlConfig.ApplyTo(buildConfiguration);
			buildArguments.ApplyTo(buildConfiguration);
			buildConfiguration.MaxNestedPathLength = 220; // For now since the path is slightly longer

			// Parse all the target descriptors
			List<TargetDescriptor> targetDescriptors = TargetDescriptor.ParseCommandLine(buildArguments, buildConfiguration, logger);

			if (targetDescriptors.Count != 1)
			{
				logger.LogError("IWYUMode can only handle command lines that produce one target (Cmdline: {CommandLine})", arguments);
				return -1;
			}

			targetDescriptors[0].IntermediateEnvironment = UnrealIntermediateEnvironment.IWYU;

			List<string> moduleToUpdateNames = GetModuleToUpdateNames(ModuleToUpdate, targetDescriptors[0].OnlyModuleNames);

			if (!String.IsNullOrEmpty(ModuleToUpdate) && targetDescriptors[0].OnlyModuleNames.Count > 0 && !targetDescriptors[0].OnlyModuleNames.Contains(ModuleToUpdate))
			{
				logger.LogError("ModuleToUpdate '{ModuleToUpdate}' was not in list of specified modules: {Modules}", ModuleToUpdate, String.Join(", ", targetDescriptors[0].OnlyModuleNames));
				return -1;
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
			bool manifestOnly = false;
			// Bringing the whole target's .wio up to date needs the target only to write its WhyInclude.json, so the target is only created
			// once the makefile is known, and not at all when the manifest on disk is the one this makefile gives (see FindReusableManifest)
			bool deferTarget = moduleToUpdateNames.Count == 0 && pathToUpdateList.Length == 0
				&& WriteActionsYaml == null && String.IsNullOrEmpty(ExportMetadataPath) && !ReadToc;
			if (deferTarget)
			{
				manifestOnly = true;
				logger.LogInformation("No -ModuleToUpdate or -PathToUpdate specified. Will bring every .wio of the target up to date and write its WhyInclude.json.");
			}
			else
			{
				using TelemetrySpan _ = UbtTracer.StartActiveSpan("CreatingTargets");
				// Create target to be able to traverse all existing modules
				logger.LogInformation("Creating BuildTarget for {Target}...", targetName);
				UEBuildTarget target = UEBuildTarget.Create(targetDescriptors[0], buildConfiguration, logger);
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
					DirectoryReference? baseLinuxPath = new LinuxPlatformSDK(logger).GetBaseLinuxPathForArchitecture(target.Architectures.SingleArchitecture);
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
					DirectoryReference? developerDir = ApplePlatformSDK.s_developerDir.Value;
					if (developerDir != null)
					{
						systemPaths.Add(developerDir.FullName);
					}
					systemPaths.Add(IWYUToolChain.WhyIncludeDirectory.FullName);
				}

				logger.LogInformation($"Calculating file filter for IWYU...");

				List<UEBuildModule> ueModulesToUpdate = [];

				// Turn provided module strings into UEBuildModule references
				foreach (string moduleToUpdateName in moduleToUpdateNames)
				{
					UEBuildModule? ueModuleToUpdate = target.GetModuleByName(moduleToUpdateName);
					if (ueModuleToUpdate == null)
					{
						logger.LogError("Can't find module with name {ModuleToUpdate}", moduleToUpdateName);
						return -1;
					}
					ueModulesToUpdate.Add(ueModuleToUpdate);
				}

				if (pathToUpdateList.Length == 0 && ueModulesToUpdate.Count == 0)
				{
					if (WriteActionsYaml != null)
					{
						// The yaml holds every action of the target whatever the filter, it only matters for the -NoCompile run
						logger.LogInformation("No -ModuleToUpdate or -PathToUpdate specified. Will only write the actions yaml.");
					}
					else if (String.IsNullOrEmpty(ExportMetadataPath))
					{
						// WhyIncludeService reads the target's .wio files through its WhyInclude.json, so the whole target is brought up to date
						manifestOnly = true;
						logger.LogInformation("No -ModuleToUpdate or -PathToUpdate specified. Will bring every .wio of the target up to date and write its WhyInclude.json.");
					}
					else
					{
						// When exporting metadata without a module/path filter, include all modules
						logger.LogInformation("No -ModuleToUpdate or -PathToUpdate specified. Will analyze all modules for metadata export.");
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
				foreach (UEBuildModule ueModuleToUpdate in ueModulesToUpdate)
				{
					if (toUpdateHandled.Add(ueModuleToUpdate))
					{
						toUpdateQueue.Enqueue(ueModuleToUpdate);
					}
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
					logger.LogInformation("Will update files matching {PathToUpdate}. Note, path is case sensitive", PathToUpdate);
				}
				else
				{
					logger.LogInformation(
						"Will update {ModulesToUpdateCount} module(s) using IWYU. ({ModulesSkippedCount} skipped because of bEnforceIWYU=false)...",
						modulesToUpdateCount,
						modulesSkippedCount);
				}
			}

			Dictionary<string, IWYUInfo> infos = [];
			// Only appended to by the single threaded registration pass below, so a plain list is enough and
			// keeps the order the entries are processed in stable from run to run.
			List<(IWYUInfo, List<IWYUIncludeEntry>)> generatedCppInfos = [];
			ConcurrentDictionary<string, ConcurrentDictionary<string, byte>> includeGraph = new(StringComparer.Ordinal);

			using (ISourceFileWorkingSet workingSet = new EmptySourceFileWorkingSet())
			{
				List<string>? tocContent = null;
				int readSuccess = 1;

				if (ReadToc)
				{
					string tocName = targetName + ".txt";
					FileReference tocReference = FileReference.Combine(Unreal.EngineDirectory, "Intermediate", "IWYU", tocName);
					logger.LogInformation("Reading TOC from {TOCPath}...", tocReference.FullName);
					if (FileReference.Exists(tocReference))
					{
						tocContent = [.. await FileReference.ReadAllLinesAsync(tocReference)];
					}
				}

				if (tocContent == null)
				{
					TargetDescriptor descriptor = targetDescriptors.First();

					// Create the make file that contains all the actions we will use to find .wio files.
					logger.LogInformation($"Creating MakeFile for target...");
					// Use the make file to build unless -NoCompile is set. -WriteActionsYaml builds only the generated headers and writes the rest to the yaml.
					// The dependency cache is mounted while creating the makefile, which knows the target's own intermediate folder (eg. FortniteClientIWYU
					// rather than UnrealClientIWYU for targets with a unique build environment).
					CppDependencyCache? dependencyCache = (!NoCompile || WriteActionsYaml != null) ? new() : null;

					// Like BuildMode, start the executor ahead of the build: UBA's startup (storage database, server, Horde connect) then overlaps
					// creating and checking the makefile. The recording executor owns it from the start.
					// With WhyInclude the executor records the .wio files of the actions that run: BuildAsync hands it exactly the outdated
					// actions, after deleting their outputs, so those are the .wio a WhyIncludeService must re-read (even when an action fails)
					bool whyInclude = manifestTarget != null || deferTarget;
					bool canRecord = dependencyCache != null && WriteActionsYaml == null;
					string? durationHistory = canRecord ? GetDurationHistory(logger) : null;
					using RecordingExecutor? recorder = canRecord && (whyInclude || durationHistory != null)
						? new(buildConfiguration, targetDescriptors, Executors.ExecutorFactory.Instance.PrecreateExecutor(buildConfiguration, targetDescriptors, logger), durationHistory, logger) : null;

					TargetMakefile makefile;
					try
					{
						makefile = await BuildMode.CreateMakefileAsync(buildConfiguration, descriptor, workingSet, logger, dependencyCache);
					}
					finally
					{
						SourceFileMetadataCache.SaveAll();
					}
					_loopTimes.Makefile = LoopTimings.Lap(ref phaseStart);

					// Every compile unit goes into the WhyInclude.json, whatever is built or filtered below
					List<WhyIncludeLibrary.Unit>? manifestUnits = whyInclude ? FindWhyIncludeUnits(makefile) : null;
					// The manifest on disk when it is what writing it again gives; a deferred target is then never needed
					WhyIncludeLibrary.ReusableManifest? reusableManifest = manifestUnits != null
						? WhyIncludeLibrary.FindReusableManifest(makefile.ProjectIntermediateDirectory.FullName, GetWhyIncludeKeyHeader(makefile, manifestUnits, descriptor)) : null;
					UEBuildTarget GetManifestTarget()
					{
						if (manifestTarget == null)
						{
							using TelemetrySpan creatingTargetsSpan = UbtTracer.StartActiveSpan("CreatingTargets");
							logger.LogInformation("Creating BuildTarget for {Target}...", targetName);
							manifestTarget = UEBuildTarget.Create(targetDescriptors[0], buildConfiguration, logger);
						}
						return manifestTarget;
					}
					if (deferTarget)
					{
						if (reusableManifest == null)
						{
							GetManifestTarget();
						}
						// The time to find the manifest reusable or to create the target
						_loopTimes.Target += LoopTimings.Lap(ref phaseStart);
					}
					FileReference? manifestLocation = manifestTarget != null ? GetWhyIncludeManifestLocation(makefile, manifestTarget)
						: reusableManifest != null ? new FileReference(reusableManifest.Manifest) : null;

					// The .wio files the build rewrote or deleted, null when nothing was built
					List<string>? changedWio = null;
					if (dependencyCache != null)
					{
						// With -WriteActionsYaml the makefile is cut down to the header generating actions, which are the only ones built here
						List<LinkedAction>? actionsForYaml = WriteActionsYaml != null ? SplitOutHeaderGeneratingActions(descriptor, makefile, logger) : null;

						try
						{
							await BuildMode.BuildAsync([(descriptor, makefile)], buildConfiguration, BuildOptions.None, null, dependencyCache, logger, executor: recorder);
						}
						catch when (recorder != null && manifestLocation != null)
						{
							// The failed actions' .wio are gone or rewritten; the service must not keep answering from the deleted ones. The manifest
							// is still written: it lists every unit, and a service answers from the .wio the build did write.
							bool manifestChanged = WriteWhyIncludeManifest(GetManifestTarget, targetDescriptors[0], buildConfiguration, makefile, manifestUnits!, reusableManifest, logger);
							await NotifyWhyIncludeServiceAsync(manifestLocation, recorder.ChangedWio, manifestChanged, logger);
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
							ActionGraph.Link(actionsForYaml, logger);
							ActionGraph.CreateDirectoriesForProducedItems(actionsForYaml);
							await UBAExecutor.WriteActionsYamlAsync(WriteActionsYaml.FullName, actionsForYaml, UBAExecutor.GetAppliedConfig([descriptor]), logger);
							logger.LogInformation("Wrote {ActionCount} action(s) to {WriteActionsYaml}", actionsForYaml.Count, WriteActionsYaml);
							logger.LogInformation("Run {WriteActionsYaml} with UbaCli, then run IWYU mode again with -NoCompile", WriteActionsYaml);
							if (whyInclude)
							{
								WriteWhyIncludeManifest(GetManifestTarget, targetDescriptors[0], buildConfiguration, makefile, manifestUnits!, reusableManifest, logger);
								// No .wio was produced yet; the -NoCompile run after UbaCli tells the service
								logger.LogInformation("Not notifying WhyIncludeService: the .wio files are produced by the actions yaml");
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

					if (whyInclude)
					{
						bool manifestChanged = WriteWhyIncludeManifest(GetManifestTarget, targetDescriptors[0], buildConfiguration, makefile, manifestUnits!, reusableManifest, logger);
						_loopTimes.Manifest = LoopTimings.Lap(ref phaseStart);
						_loopTimes.ManifestWritten = manifestChanged;
						// Without a build (-NoCompile, eg. after running the actions yaml with UbaCli) this run does not know which .wio changed, so the
						// service compares them all. An empty list still waits for the refreshes already queued, so the reply means the service is current.
						await NotifyWhyIncludeServiceAsync(manifestLocation!, changedWio ?? manifestUnits!.ConvertAll(x => x.Wio), manifestChanged, logger);
						_loopTimes.Notify = LoopTimings.Lap(ref phaseStart);
						_loopTimes.Log(logger);
					}

					if (manifestOnly)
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
				logger.LogInformation("Parsing {WioFileCount} .wio files...", tocContent.Count);
				using TelemetrySpan parsingWio = UbtTracer.StartActiveSpan("ParsingWio");

				// Sort the toc to maintain determinism across runs.
				tocContent.Sort(StringComparer.Ordinal);

				IWYUFile?[] parsedFiles = new IWYUFile?[tocContent.Count];
				bool readReasons = !String.IsNullOrEmpty(ExportMetadataPath);
				Parallel2.For(0, tocContent.Count, (index) =>
				{
					string wioFilePath = tocContent[index];
					try
					{
						IWYUFile wioFile = IWYUFile.FromWio(wioFilePath, readReasons, includeGraph);
						if (wioFile.Files.Count == 0)
						{
							logger.LogError("No files found in {WioFilePath}", wioFilePath);
							Interlocked.Exchange(ref readSuccess, 0);
							return;
						}

						wioFile.Name = wioFilePath;
						parsedFiles[index] = wioFile;
					}
					catch (Exception e)
					{
						logger.LogError(e, "Failed to parse {WioFilePath}: {Message} - File will be deleted", wioFilePath, e.Message);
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
						infos[mainInfo.File].MonolithicHeader |= mainInfo.MonolithicHeader;
						logger.LogWarning("Found {IWYUFilePath} multiple times, keeping first entry", mainInfo.File);
					}
				}
				parsingWio.End();

				List<(IWYUInfo mainInfo, List<IWYUInfo> generatedHeaders)> generatedHeadersToFixup = [];

				// Now traverse main infos and find additional infos and fix them up
				logger.LogInformation($"Adding additional infos...");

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
							infos[info.File].MonolithicHeader |= info.MonolithicHeader;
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
					logger.LogInformation($"Writing TOC that references all .wio files ");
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
				IWYUInfo? result = null;
				if (!infos.TryGetValue(fullPath, out result))
				{
					return new(include, null);
				}

				IWYUIncludeEntry entry = new();
				entry.Printable = include;
				entry.Full = fullPath;
				entry.Resolved = result;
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
			logger.LogInformation("Found {IWYUEntryCount} IWYU entries...", infos.Count);

			logger.LogInformation($"Resolving Includes...");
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
					if (!entry.Full.Contains("/ThirdParty/", StringComparison.Ordinal) && !IsToolchainInclude(entry, systemPaths))
					{
						return false;
					}
					if (!info.IncludesSeenInFile.Exists(seen => seen.Full == entry.Full))
					{
						(info.UnspelledExternalIncludes ??= []).Add(entry);
					}
					return true;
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
				IWYUIncludeEntry? tableRowEntry = null;
				IWYUIncludeEntry? listViewEntry = null;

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

						tableRowEntry ??= include.Printable == "Widgets/Views/STableRow.h" ? include : null;
						listViewEntry ??= include.Printable == "Widgets/Views/SListView.h" ? include : null;
					}
				}

				if (tableRowEntry != null && listViewEntry == null)
				{
					listViewEntry = new IWYUIncludeEntry() { Full = tableRowEntry.Full.Replace("STableRow.h", "SListView.h", StringComparison.Ordinal), Printable = "Widgets/Views/SListView.h" };
					info.Includes.Add(listViewEntry);
					infos.TryGetValue(listViewEntry.Full, out listViewEntry.Resolved);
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
			logger.LogInformation($"Parsing included headers not supporting being compiled...");
			ParseSkippedHeaders(skippedHeaders, infos, pathToModule, nameToModule, platformHeaderName);
			logger.LogInformation("Added {IWYUEntryCount} more read-only IWYU entries...", infos.Count - infosCount);

			foreach ((IWYUInfo info, IWYUInfo from) in includedInsideDecl.OrderBy(kvp => kvp.Key.File, StringComparer.Ordinal))
			{
				if (info.IncludesSeenInFile.Count != 0)
				{
					logger.LogWarning("{IWYUFilePath} - Included inside declaration in {FromIWYUFilePath} but has includes itself.", info.File, from.File);
				}
			}
			parsingSkipped.End();

			Dictionary<string, List<IWYUIncludeEntry>> unrecordedIncludes = ResolveUnrecordedIncludes(includeGraph, infos);
			includeGraph.Clear();

			// Must finish for every file first; the seen walk reads this state on each file it crosses.
			Parallel2.ForEach(infos.Values, info =>
			{
				// Resolve every seen include; a file without a record continues the walk through the include graphs.
				foreach (IWYUIncludeEntry seen in info.IncludesSeenInFile)
				{
					if (seen.Resolved == null && !infos.TryGetValue(seen.Full, out seen.Resolved))
					{
						seen.UnrecordedIncludes = unrecordedIncludes.GetValueOrDefault(seen.Full);
					}
				}
				foreach (IWYUIncludeEntry include in info.Includes)
				{
					if (include.Resolved == null)
					{
						include.UnrecordedIncludes = unrecordedIncludes.GetValueOrDefault(include.Full);
					}
				}

				info.RewrittenThisPass = WillBeRewritten(info, validPaths);
			});

			// Once per monolithic header that would otherwise be rewritten, in path order.
			List<string> monolithicHeaders = [];
			foreach (IWYUInfo info in infos.Values)
			{
				if (info.MonolithicHeader && IsValidForUpdate(info, validPaths, true))
				{
					monolithicHeaders.Add(info.File);
				}
			}
			monolithicHeaders.Sort(StringComparer.Ordinal);
			foreach (string monolithicHeader in monolithicHeaders)
			{
				logger.LogInformation("{IWYUFilePath} - Not rewritten: its .wio marks it a monolithic header (FILES flag MonolithicHeader, project option monolithicHeaderMacros); the files including it are rewritten instead", monolithicHeader);
			}

			logger.LogInformation($"Generating transitive include lists and forward declaration lists...");
			using (TelemetrySpan generateTransitive = UbtTracer.StartActiveSpan("GenerateTransitiveIncludeLists"))
			{
				Parallel2.ForEach(infos.Values, info =>
				{
					info.TransitiveIncludes.EnsureCapacity(300);
					CalculateTransitive(info, info, info.TransitiveIncludes, null, false, false);
				});
			}

			// Promote missing includes. This has to run after the transitive lists exist, because it skips
			// an include that the file already gets transitively.
			logger.LogInformation($"Promoting missing includes...");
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
			logger.LogInformation($"Transferring needed includes from .gen.cpp to owning file...");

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
					string headerName = String.Concat(generatedCpp.File.AsSpan(nameStart + 1, generatedCpp.File.Length - nameStart - ".gen.cpp".Length), "h");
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

				bool inlined = generatedCpp.Source.Files.Count != 1;
				foreach (IWYUIncludeEntry include in neededIncludes)
				{
					bool isExcluded = include.Full.Contains("/ThirdParty/", StringComparison.Ordinal) || IsToolchainInclude(include, systemPaths);
					if (inlined && !isExcluded && !generatedCpp.TransitiveIncludes.Contains(include.Full))
					{
						includerInfo.GeneratedSourceNeeds ??= new(StringComparer.Ordinal);
						includerInfo.GeneratedSourceNeeds.TryAdd(include.Full, generatedCpp.File);
					}

					// If file included by .gen.cpp (or file .gen.cpp is inlined into) does not see needed include, then we need to add it
					if (includerInfo.TransitiveIncludes.Contains(include.Full))
					{
						continue;
					}

					if (!isExcluded)
					{
						if (include.Resolved == null)
						{
							infos.TryGetValue(include.Full, out include.Resolved);
						}
						includerInfo.Includes.Add(WithSpellingSeenInFile(include, includerInfo));
					}
				}
			}

			// Built only once the include lists are final, since promoted and transferred includes are written too.
			Parallel2.ForEach(infos.Values, info =>
			{
				info.RecommendedIncludePaths.EnsureCapacity(info.Includes.Count);
				foreach (IWYUIncludeEntry recommended in info.Includes)
				{
					info.RecommendedIncludePaths.Add(recommended.Full);
				}
			});

			// Costly, so only built where UpdateFile reads it.
			Parallel2.ForEach(infos.Values, info =>
			{
				if (!info.RewrittenThisPass)
				{
					return;
				}
				info.SeenMatchingHeader = FindSeenMatchingHeader(info);
				foreach (IWYUIncludeEntry recommended in GetExcusingIncludes(info, !RemoveRedundantIncludes))
				{
					recommended.Resolved?.NeedsSeenClosure = true;
				}
			});

			using (TelemetrySpan generateSeenTransitive = UbtTracer.StartActiveSpan("GenerateSeenTransitiveIncludeLists"))
			{
				Parallel2.ForEach(infos.Values, info =>
				{
					if (info.NeedsSeenClosure)
					{
						CalculateTransitive(info, info, info.SeenTransitiveIncludes, info.SeenTransitiveForwardDeclarations, true, true);
					}
					if (info.RewrittenThisPass)
					{
						CalculateUnrecordedSeenClosures(info, !RemoveRedundantIncludes);
					}
				});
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
						logger.LogInformation("--- {IWYUFilePath} ---", info.File);
						logger.LogInformation($"  Transitive includes");
						foreach (string transitiveInclude in info.TransitiveIncludes.Order(StringComparer.Ordinal))
						{
							logger.LogInformation("    {TransitiveInclude}", transitiveInclude);
						}
						found = true;
					}
				}
				if (found)
				{
					return 0;
				}

				logger.LogError("PrintInfo file not found ({PrintInfoPath})", PrintInfo);
				return 1;
			}

			if (!String.IsNullOrEmpty(ExportMetadataPath))
			{
				using TelemetrySpan exportEvent = UbtTracer.StartActiveSpan("ExportMetadata");
				ExportMetadata(ExportMetadataPath, infos, nameToModule, systemPaths, targetDescriptors[0], HeaderDeprecationTag);
				logger.LogInformation("Exported IWYU metadata to {Path}", Path.GetFullPath(ExportMetadataPath));

				// If only exporting metadata (no -Write or -Compare), skip the update/compare step
				if (!Write && !Compare)
				{
					return 0;
				}
			}

			if (Compare)
			{
				using TelemetrySpan compareFiles = UbtTracer.StartActiveSpan("CompareFiles");
				return CompareFiles(infos, validPaths, pathToModule, nameToModule, platformHeaderName, logger);
			}
			else
			{
				using TelemetrySpan updateFiles = UbtTracer.StartActiveSpan("UpdateFiles");
				return UpdateFiles(infos, validPaths, platformHeaderName, logger);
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

		/// <summary>
		/// What each file without an info includes in the include graphs, resolved to infos. An info parsed from header text also gets the
		/// graphs' includes, since the text misses #include_next and macro spellings.
		/// </summary>
		internal static Dictionary<string, List<IWYUIncludeEntry>> ResolveUnrecordedIncludes(IReadOnlyDictionary<string, ConcurrentDictionary<string, byte>> includeGraph, Dictionary<string, IWYUInfo> infos)
		{
			Dictionary<string, List<IWYUIncludeEntry>> unrecordedIncludes = new(StringComparer.Ordinal);
			List<IWYUIncludeEntry> textParsedIncludes = [];
			foreach ((string includer, ConcurrentDictionary<string, byte> includedFiles) in includeGraph)
			{
				if (infos.TryGetValue(includer, out IWYUInfo? info))
				{
					if (info.Source == null)
					{
						HashSet<string> seenFiles = info.IncludesSeenInFile.Select(seen => seen.Full).ToHashSet(StringComparer.Ordinal);
						foreach (string included in includedFiles.Keys.Order(StringComparer.Ordinal))
						{
							if (seenFiles.Add(included))
							{
								IWYUIncludeEntry seen = new() { Full = included, Printable = included, Resolved = infos.GetValueOrDefault(included) };
								info.IncludesSeenInFile.Add(seen);
								textParsedIncludes.Add(seen);
							}
						}
					}
					continue;
				}
				List<IWYUIncludeEntry> includes = new(includedFiles.Count);
				foreach (string included in includedFiles.Keys.Order(StringComparer.Ordinal))
				{
					includes.Add(new IWYUIncludeEntry { Full = included, Printable = included, Resolved = infos.GetValueOrDefault(included) });
				}
				unrecordedIncludes.Add(includer, includes);
			}
			foreach (IWYUIncludeEntry include in unrecordedIncludes.Values.SelectMany(includes => includes).Concat(textParsedIncludes))
			{
				if (include.Resolved == null)
				{
					include.UnrecordedIncludes = unrecordedIncludes.GetValueOrDefault(include.Full);
				}
			}
			return unrecordedIncludes;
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
			if (info.MonolithicHeader)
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

			// Edges of the include graph after the planned edits; removed marks a seen include the rewrite removes and nothing keeps
			void ForEachInclude(string includerFile, Action<string, bool> visit)
			{
				if (!infos.TryGetValue(includerFile, out IWYUInfo? info))
				{
					return;
				}
				plansByFile.TryGetValue(includerFile, out PlannedIncludeEdits? plan);
				foreach (IWYUIncludeEntry seen in info.IncludesSeenInFile)
				{
					bool removed = plan != null && plan.Removed.Contains(seen.Full) && !(info.KeptForDependents?.Contains(seen.Full) ?? false);
					visit(seen.Full, removed);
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
					ForEachInclude(reachedFile, (target, removed) =>
					{
						if (!removed && reached.Add(target))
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
					Dictionary<string, (string From, bool Removed)> parent = new(StringComparer.Ordinal);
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
						ForEachInclude(visitedFile, (target, removed) =>
						{
							int targetDistance = fileDistance + (removed ? 1 : 0);
							if (!distance.TryGetValue(target, out int known) || targetDistance < known)
							{
								distance[target] = targetDistance;
								parent[target] = (visitedFile, removed);
								if (removed)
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
						(string from, bool removed) = parent[node];
						if (removed)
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
			bool seenInclude = false;
			for (int index = 0; index < lines.Length; ++index)
			{
				ReadOnlySpan<char> trimmedLine = lines[index].AsSpan().TrimStart();
				ReadOnlySpan<char> directive = trimmedLine;
				bool startsWithHash = directive.Length > 0 && directive[0] == '#';
				if (startsWithHash)
				{
					directive = directive.Slice(1).TrimStart();
				}

				if (!startsWithHash || !directive.StartsWith("include", StringComparison.Ordinal))
				{
					if (!trimmedLine.IsEmpty)
					{
						++contiguousNonIncludeLineCount;
					}
					if (seenInclude && (contiguousNonIncludeLineCount > 10 || trimmedLine.StartsWith("#if", StringComparison.Ordinal)))
					{
						firstIncludeBlockEnd = index;
						break;
					}
					if (startsWithHash && (directive.StartsWith("define", StringComparison.Ordinal) || directive.StartsWith("undef", StringComparison.Ordinal)))
					{
						pendingConfigurationLine = index;
					}
					continue;
				}

				contiguousNonIncludeLineCount = 0;
				seenInclude = true;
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
			bool configured = false;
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
						bool quotedOrAngled = !includeSpan.IsEmpty && (includeSpan[0] == '"' || includeSpan[0] == '<');
						if (index >= firstIncludeBlockEnd && configured && quotedOrAngled && branch == firstIncludeBranch && !isRemoved(lines[index]))
						{
							result = index;
						}
					}
					else if (index >= firstIncludeBlockEnd && (directive.StartsWith("define", StringComparison.Ordinal) || directive.StartsWith("undef", StringComparison.Ordinal)))
					{
						configured = true;
					}
					continue;
				}

				bool comment = trimmedLine.StartsWith("//", StringComparison.Ordinal) || trimmedLine.StartsWith("/*", StringComparison.Ordinal) || trimmedLine.StartsWith("*", StringComparison.Ordinal);
				if (index >= firstIncludeBlockEnd && !comment && trimmedLine.IndexOfAny(';', '{', '}') != -1)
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
			string[] explainFiles = ExplainFile.Replace('\\', '/').Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);

			// With Plans set, only records which seen includes the rewrite would remove and which includes it would add.
			void UpdateFile(IWYUInfo info, ConcurrentDictionary<IWYUInfo, PlannedIncludeEdits>? plans)
			{
				StringBuilder? explain = null;
				if (explainFiles.Any(e => info.File.Contains(e, StringComparison.OrdinalIgnoreCase)))
				{
					explain = new();
					explain.AppendLine($"--- explain {info.File} --- RewrittenThisPass={info.RewrittenThisPass} Phase={(plans != null ? "plan" : "write")}");
				}

				if (!WillBeRewritten(info, validPaths))
				{
					if (explain != null)
					{
						logger.LogInformation("{Explain}", explain.Append("  outcome not-rewritten").ToString());
					}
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
					matchingH = String.Concat(info.File.AsSpan(lastSlash, info.File.Length - lastSlash - 4), ".h");
				}

				Dictionary<string, string> transitivelyIncluded = [];
				SortedSet<string> cleanedupIncludes = [];
				Dictionary<string, string> cleanedupIncludePaths = [];
				SortedSet<string> forwardDeclarationsToAdd = [];
				Dictionary<string, int>? requiredBeforeLines = null;

				// Includes still going to be written; only these may excuse another, so nothing is skipped in favor of a header that is itself skipped.
				// A suppressed include is covered by whichever live include excused it, since that include's closure contains its own.
				// A suppressed include that stays spelled anyway as a redundant seen include stays live.
				HashSet<string> liveIncludePaths = [];
				List<IWYUIncludeEntry> excusingIncludes = GetExcusingIncludes(info, !RemoveRedundantIncludes);
				HashSet<string>? deliveredByNeeds = null;
				foreach (IWYUIncludeEntry recommended in excusingIncludes)
				{
					bool skipped = info.File == recommended.Full || (isCpp && recommended.Full.EndsWith(".generated.h", StringComparison.Ordinal));
					if (!skipped)
					{
						liveIncludePaths.Add(recommended.Full);
					}
				}
				Dictionary<string, IWYUIncludeEntry>? needsByFull = null;
				if (info.HasNeeds)
				{
					needsByFull = [];
					foreach (IWYUIncludeEntry need in info.Includes)
					{
						needsByFull.TryAdd(need.Full, need);
					}
				}

				// Read all lines of the header/source file
				string[] existingLines = File.ReadAllLines(info.File);

				if (existingLines.Length > 1 && existingLines[0].Contains("automatically generated", StringComparison.Ordinal))
				{
					if (explain != null)
					{
						logger.LogInformation("{Explain}", explain.Append("  outcome skipped-automatically-generated").ToString());
					}
					return;
				}

				string[] directiveLines = MaskBlockCommentLines(existingLines);
				Dictionary<string, int> spelledLines = GetSpelledIncludeLines(directiveLines, info.IncludesSeenInFile);
				int firstCodeLine = GetFirstCodeLine(existingLines);
				int includeBlockCodeLine = GetIncludeBlockCodeLine(existingLines, directiveLines, firstCodeLine);
				int[] conditionalBlocks = GetConditionalBlocks(directiveLines, out List<int> blockParents);
				int codeBlock = GetCodeEnclosingBlock(existingLines, conditionalBlocks, blockParents);
				int addedBlock = GetAddedIncludeBlock(spelledLines, conditionalBlocks, includeBlockCodeLine);
				Dictionary<string, int>? generatedSourceRequiredLines = GetGeneratedSourceRequiredLines(info, directiveLines, spelledLines);
				// An excuser stays above the excused one's required line too, so only an include placed above that can excuse it in turn.
				Dictionary<string, int>? excusedRequiredLines = null;
				int RequiredBeforeLineOf(IWYUIncludeEntry entry)
				{
					return GetExcuserRequiredBeforeLine(GetRequiredBeforeLine(entry, generatedSourceRequiredLines, spelledLines), excusedRequiredLines?.GetValueOrDefault(entry.Full) ?? 0);
				}
				void NoteExcused(IWYUIncludeEntry excuser, IWYUIncludeEntry excused)
				{
					int excuserLine = RequiredBeforeLineOf(excuser);
					int line = GetExcuserRequiredBeforeLine(excuserLine, RequiredBeforeLineOf(excused));
					if (line != excuserLine)
					{
						(excusedRequiredLines ??= [])[excuser.Full] = line;
					}
				}
				Dictionary<string, int>? conditionalAddBlocks = null;
				int AddedBlockOf(IWYUIncludeEntry entry) => conditionalAddBlocks != null && conditionalAddBlocks.TryGetValue(entry.Full, out int block) ? block
					: GetAddedIncludeBlock(directiveLines, conditionalBlocks, RequiredBeforeLineOf(entry), addedBlock);
				int BlockOf(IWYUIncludeEntry entry) => spelledLines.TryGetValue(entry.Full, out int line) ? conditionalBlocks[line - 1] : AddedBlockOf(entry);
				// An include in a branch whose condition every use of an add meets excuses the add
				Dictionary<int, (ConditionElement[]? Chain, int OpeningLine)>? blockChains = null;
				Dictionary<IWYUIncludeEntry, (ConditionElement[]? Chain, int LastConditionLine)>? useChains = null;
				bool ExcusesFrom(IWYUIncludeEntry excuser, IWYUIncludeEntry excused)
				{
					int excuserBlock = BlockOf(excuser);
					bool excusedIsSpelled = spelledLines.ContainsKey(excused.Full);
					if (ExcusesFromBlock(excuserBlock, BlockOf(excused), excusedIsSpelled, codeBlock, blockParents))
					{
						// A spelled include dropped for an excuser in its own branch must stay excused, or the next run adds it back
						return !excusedIsSpelled || excuserBlock == 0 || ExcusesFromBlock(excuserBlock, AddedBlockOf(excused), false, codeBlock, blockParents)
							|| ExcusesUsesFromBranch(excuserBlock, excused);
					}
					return !excusedIsSpelled && excuserBlock != 0 && ExcusesUsesFromBranch(excuserBlock, excused);
				}
				bool ExcusesUsesFromBranch(int excuserBlock, IWYUIncludeEntry excused)
				{
					if (excused.ConditionLines.Length == 0 && excused.ConditionChains.Length <= 1)
					{
						return false;
					}
					blockChains ??= [];
					if (!blockChains.TryGetValue(excuserBlock, out (ConditionElement[]? Chain, int OpeningLine) block))
					{
						ConditionElement[]? chain = GetBlockConditionChain(directiveLines, conditionalBlocks, blockParents, excuserBlock, out int openingLine);
						blockChains[excuserBlock] = block = (chain, openingLine);
					}
					if (block.Chain == null)
					{
						return false;
					}
					useChains ??= new(ReferenceEqualityComparer.Instance);
					if (!useChains.TryGetValue(excused, out (ConditionElement[]? Chain, int LastConditionLine) use))
					{
						ConditionElement[]? chain = GetAddConditionChain(directiveLines, conditionalBlocks, blockParents, 0, excused.ConditionLines, excused.ConditionChains, out int lastConditionLine);
						useChains[excused] = use = (chain, lastConditionLine);
					}
					return (use.Chain != null && IsConditionImpliedByUse(directiveLines, block.Chain, block.OpeningLine, use.Chain, use.LastConditionLine))
						|| IsConditionImpliedByEveryUse(directiveLines, conditionalBlocks, blockParents, block.Chain, block.OpeningLine, excused.ConditionChains);
				}
				HashSet<string> unplacedIncludes = [];
				foreach ((string full, int line) in spelledLines)
				{
					if (line >= firstCodeLine || !IsSameOrNestedBlock(codeBlock, conditionalBlocks[line - 1], blockParents))
					{
						unplacedIncludes.Add(full);
					}
				}

				// An add whose every use is conditional goes into a branch with the same condition chain, and is unplaced like a spelled one
				Dictionary<string, ConditionalIncludePlacement>? conditionalPlacements = null;
				if (info.Includes.Exists(include => include.ConditionLines.Length != 0 || include.ConditionChains.Length > 1))
				{
					Dictionary<string, (ConditionElement[] Chain, string Key, int RequiredBeforeLine, int LastConditionLine)> conditionalAdds = [];
					HashSet<string> unconditionalAdds = [];
					foreach (IWYUIncludeEntry include in info.Includes)
					{
						if (spelledLines.ContainsKey(include.Full) || unconditionalAdds.Contains(include.Full))
						{
							continue;
						}
						ConditionElement[]? chain = GetAddConditionChain(directiveLines, conditionalBlocks, blockParents, codeBlock, include.ConditionLines, include.ConditionChains, out int lastConditionLine);
						string? key = chain is { Length: > 0 } ? GetConditionChainKey(chain) : null;
						int requiredBeforeLine = RequiredBeforeLineOf(include);
						bool hasOther = conditionalAdds.TryGetValue(include.Full, out (ConditionElement[] Chain, string Key, int RequiredBeforeLine, int LastConditionLine) other);
						if (key == null || (hasOther && other.Key != key))
						{
							unconditionalAdds.Add(include.Full);
							conditionalAdds.Remove(include.Full);
							continue;
						}
						if (hasOther && other.RequiredBeforeLine > 0 && (requiredBeforeLine == 0 || other.RequiredBeforeLine < requiredBeforeLine))
						{
							requiredBeforeLine = other.RequiredBeforeLine;
						}
						conditionalAdds[include.Full] = (chain!, key, requiredBeforeLine, Math.Max(hasOther ? other.LastConditionLine : 0, lastConditionLine));
					}

					if (conditionalAdds.Count != 0)
					{
						Dictionary<string, ConditionalIncludeBranch> conditionalBranches = GetConditionalIncludeBranches(directiveLines, conditionalBlocks, blockParents, codeBlock, includeBlockCodeLine);
						Dictionary<(int Anchor, string Key), int> groupBlocks = [];
						conditionalPlacements = [];
						conditionalAddBlocks = [];
						GetLastConfigurationLineInFirstIncludeBlock(directiveLines, out int firstIncludeBlockEnd);
						foreach ((string full, (ConditionElement[] chain, _, int requiredBeforeLine, int lastConditionLine)) in conditionalAdds)
						{
							ConditionalIncludePlacement placement = GetConditionalIncludePlacement(directiveLines, conditionalBlocks, blockParents, chain, conditionalBranches, requiredBeforeLine, addedBlock);
							if (placement.Opened.Length != 0 && !IsConditionChainStableFrom(directiveLines, chain, placement.Anchor == AfterIncludeBlockAnchor ? firstIncludeBlockEnd - 1 : placement.Anchor, lastConditionLine))
							{
								continue;
							}
							int block = placement.Block;
							if (placement.Opened.Length != 0 && !groupBlocks.TryGetValue((placement.Anchor, placement.Key), out block))
							{
								blockParents.Add(placement.Block);
								block = blockParents.Count - 1;
								groupBlocks[(placement.Anchor, placement.Key)] = block;
							}
							conditionalPlacements[full] = placement;
							conditionalAddBlocks[full] = block;
							if (!IsSameOrNestedBlock(codeBlock, block, blockParents))
							{
								unplacedIncludes.Add(full);
							}
						}
					}
				}

				// An unconditional add takes the required line of the include it excuses unless that moves it to another block. Only an add kept
				// for its own need does, or it would be pulled above the spelled include that excuses it
				int matchingHeaderLine = -1;
				int addGroupBlockEnd = -1;
				HashSet<string> keptIncludePaths = [];
				bool IsWrittenAboveRequiredLine(IWYUIncludeEntry excuser, IWYUIncludeEntry excused, bool addTakesRequiredLine = true)
				{
					int excuserLine = RequiredBeforeLineOf(excuser);
					int excusedLine = RequiredBeforeLineOf(excused);
					int spelledLine = spelledLines.GetValueOrDefault(excuser.Full);
					if (IsPlacedAboveRequiredLine(excuserLine, spelledLine, excusedLine, includeBlockCodeLine))
					{
						return true;
					}
					if (!addTakesRequiredLine || !keptIncludePaths.Contains(excuser.Full))
					{
						return false;
					}
					if (matchingHeaderLine == -1)
					{
						matchingHeaderLine = isCpp ? GetMatchingHeaderLine(spelledLines, matchingH) : 0;
					}
					// A conditional add never takes another's required line; it is written after its placement's anchor
					if (conditionalPlacements != null && conditionalPlacements.TryGetValue(excuser.Full, out ConditionalIncludePlacement? placement))
					{
						if (placement.Anchor == AfterIncludeBlockAnchor && addGroupBlockEnd == -1)
						{
							GetLastConfigurationLineInFirstIncludeBlock(directiveLines, out addGroupBlockEnd);
						}
						return IsConditionalAddWrittenAboveRequiredLine(placement.Anchor, addGroupBlockEnd, excusedLine, matchingHeaderLine);
					}
					return IsAddWrittenAboveRequiredLine(spelledLine, conditionalAddBlocks?.ContainsKey(excuser.Full) == true, excusedLine, matchingHeaderLine)
						&& BlockOf(excuser) == GetAddedIncludeBlock(directiveLines, conditionalBlocks, GetExcuserRequiredBeforeLine(excuserLine, excusedLine), addedBlock);
				}

				List<(string Full, string Quoted, string Decision, List<string> Details)>? explainNeeds = explain != null ? [] : null;
				Dictionary<string, string>? explainKeptBy = explain != null ? [] : null;
				Dictionary<string, string>? explainSpelledKeeps = explain != null ? [] : null;
				void ExplainStage(string stage)
				{
					if (explainKeptBy != null)
					{
						foreach (string kept in cleanedupIncludes)
						{
							explainKeptBy.TryAdd(kept, stage);
						}
					}
				}

				foreach (IWYUIncludeEntry include in ExcusersFirst(info.Includes))
				{
					// We never remove header with name matching cpp
					string nameWithoutPath = include.Printable;
					int lastSlash = nameWithoutPath.LastIndexOf('/');
					if (lastSlash != -1)
					{
						nameWithoutPath = nameWithoutPath.Substring(lastSlash + 1);
					}

					string quotedPrintable = include.System ? $"<{include.Printable}>" : $"\"{include.Printable}\"";

					if (isCpp && include.Full.EndsWith(".generated.h", StringComparison.Ordinal))
					{
						explainNeeds?.Add((include.Full, quotedPrintable, "skipped-generated-h", []));
						continue;
					}

					bool keep = true;
					string? explainDecision = null;
					List<string>? explainDetails = explainNeeds != null ? [] : null;
					if (info.File == include.Full) // Sometimes WhyInclude outputs include to the same file if .gen.cpp is inlined and includes file with slightly different path. just skip those
					{
						keep = false;
						explainDecision = "skipped-self-include";
					}
					else if (isCpp && matchingH == nameWithoutPath)
					{
						keep = true;
						explainDecision = "matching-header";
					}
					else if (!NoTransitiveIncludes)
					{
						// An add only takes over the required line of a need no include already written above that line excuses
						for (int pass = 0; pass < 2 && keep; pass++)
						{
							bool addTakesRequiredLine = pass == 1;
							// A need exported by another live need of the file is supplied by it, whatever either one's own cleanup drops
							foreach (string facadeFull in include.Facades)
							{
								if (needsByFull != null && needsByFull.TryGetValue(facadeFull, out IWYUIncludeEntry? facade) && facade.Full != include.Full
									&& liveIncludePaths.Contains(facade.Full) && IsWrittenAboveRequiredLine(facade, include, addTakesRequiredLine)
									&& ExcusesFrom(facade, include))
								{
									if (sortedLog != null)
									{
										transitivelyIncluded.TryAdd(quotedPrintable, facade.Printable);
									}
									keep = false;
									NoteExcused(facade, include);
									if (RemoveRedundantIncludes || !spelledLines.ContainsKey(include.Full) || !(deliveredByNeeds ??= GetDeliveredByNeeds(info)).Contains(include.Full))
									{
										liveIncludePaths.Remove(include.Full);
									}
									explainDecision = $"excused-by-facade {facade.Full}";
									break;
								}
							}
							foreach (IWYUIncludeEntry include2 in keep ? excusingIncludes : [])
							{
								if (include2.Full != include.Full
									&& liveIncludePaths.Contains(include2.Full) && IsWrittenAboveRequiredLine(include2, include, addTakesRequiredLine)
									&& ExcusesFrom(include2, include))
								{
									string key = include.Full;
									if (SeenClosureOf(include2, false)?.Contains(key) == true)
									{
										if (sortedLog != null)
										{
											// HashSet drops the provenance chain; the immediate includer is enough for the diagnostic log.
											transitivelyIncluded.TryAdd(quotedPrintable, include2.Printable);
										}

										keep = false;
										NoteExcused(include2, include);
										if (RemoveRedundantIncludes || !spelledLines.ContainsKey(include.Full) || !(deliveredByNeeds ??= GetDeliveredByNeeds(info)).Contains(include.Full))
										{
											liveIncludePaths.Remove(include.Full);
										}
										if (explainDetails != null)
										{
											explainDecision = $"excused-by {include2.Full}";
											List<string>? chain = FindSeenClosurePath(info, include2, key);
											explainDetails.Add(chain != null ? $"chain {String.Join(" > ", chain)}" : "chain not-found");
											explainDetails.Add($"via {(include2.Resolved != null ? "seen-transitive" : include2.UnrecordedSeenClosure != null ? "unrecorded-seen-closure" : "none")}, excuser {(spelledLines.ContainsKey(include2.Full) ? "spelled" : "unspelled")}, needed {(liveIncludePaths.Contains(include.Full) ? "stays-live" : "dead")}");
										}
										break;
									}
								}
							}
						}
						if (keep && explainDetails != null)
						{
							foreach (IWYUIncludeEntry include2 in excusingIncludes)
							{
								if (include2.Full != include.Full && SeenClosureOf(include2, false)?.Contains(include.Full) == true)
								{
									string rejected = !liveIncludePaths.Contains(include2.Full) ? "not-live"
										: !IsWrittenAboveRequiredLine(include2, include) ? "not-above-required-line"
										: "block";
									explainDetails.Add($"not-excused-by {include2.Full} ({rejected})");
								}
							}
						}
					}
					explainNeeds?.Add((include.Full, quotedPrintable, explainDecision ?? "needed", explainDetails!));
					if (keep)
					{
						keptIncludePaths.Add(include.Full);
						cleanedupIncludes.Add(quotedPrintable);
						cleanedupIncludePaths.TryAdd(quotedPrintable, include.Full);
						int requiredBeforeLine = RequiredBeforeLineOf(include);
						if (requiredBeforeLine > 0)
						{
							requiredBeforeLines ??= [];
							requiredBeforeLines[quotedPrintable] = requiredBeforeLines.TryGetValue(quotedPrintable, out int other) ? Math.Min(other, requiredBeforeLine) : requiredBeforeLine;
						}
					}
				}
				// An include kept before it excused a later one takes that one's required line too
				if (excusedRequiredLines != null)
				{
					foreach ((string quoted, string full) in cleanedupIncludePaths)
					{
						if (excusedRequiredLines.TryGetValue(full, out int excusedLine))
						{
							requiredBeforeLines ??= [];
							requiredBeforeLines[quoted] = requiredBeforeLines.TryGetValue(quoted, out int other) ? Math.Min(other, excusedLine) : excusedLine;
						}
					}
				}
				ExplainStage("needed");

				if (info.SeenMatchingHeader != null)
				{
					string quotedMatchingHeader = info.SeenMatchingHeader.System ? $"<{info.SeenMatchingHeader.Printable}>" : $"\"{info.SeenMatchingHeader.Printable}\"";
					cleanedupIncludes.Add(quotedMatchingHeader);
					cleanedupIncludePaths.TryAdd(quotedMatchingHeader, info.SeenMatchingHeader.Full);
				}
				ExplainStage("seen-matching-header");

				// We don't remove seen includes that are redundant because they are included through other includes that are needed.
				if (!RemoveRedundantIncludes)
				{
					List<string> toReadd = [];
					foreach (IWYUIncludeEntry seen in info.IncludesSeenInFile)
					{
						string quotedPrintable = seen.System ? $"<{seen.Printable}>" : $"\"{seen.Printable}\"";
						if (!cleanedupIncludes.Contains(quotedPrintable) && (deliveredByNeeds ??= GetDeliveredByNeeds(info)).Contains(seen.Full))
						{
							cleanedupIncludes.Add(quotedPrintable);
							cleanedupIncludePaths.TryAdd(quotedPrintable, seen.Full);
						}
					}
				}
				ExplainStage("redundant-seen");

				if (info.UnspelledExternalIncludes != null)
				{
					foreach (IWYUIncludeEntry external in info.UnspelledExternalIncludes)
					{
						KeepUnspelledExternalInclude(info, external, cleanedupIncludes, cleanedupIncludePaths);
						ExplainStage($"unspelled-external {external.Full}");
					}
				}

				// A cpp keeps the seen include that supplies a needed declaration, and gets the forward declaration only when none does.
				foreach (IWYUForwardEntry forwardDeclaration in info.ForwardDeclarations)
				{
					bool add = forwardDeclaration.Present == false;
					IReadOnlySet<string> unplacedForForward = add ? GetUnplacedForForward(directiveLines, conditionalBlocks, blockParents, spelledLines, firstCodeLine, unplacedIncludes, forwardDeclaration.ConditionChains) : unplacedIncludes;
					if (add && (!NoTransitiveIncludes || isCpp))
					{
						add = !IsSuppliedByKeptInclude(info, forwardDeclaration.Printable, true, unplacedForForward) && !IsProvidedByKeptInclude(info, forwardDeclaration, unplacedForForward);
					}
					if (add && isCpp)
					{
						add = !KeepSeenCarrier(info, forwardDeclaration.Printable, true, cleanedupIncludes, cleanedupIncludePaths, unplacedForForward) &&
							!KeepSeenProvider(info, forwardDeclaration, cleanedupIncludes, cleanedupIncludePaths, unplacedForForward);
					}
					if (add)
					{
						forwardDeclarationsToAdd.Add(forwardDeclaration.Printable);
					}
					ExplainStage($"forward-declaration {forwardDeclaration.Printable}");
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
				// Seen includes sit on their stated lines only; the same spelling elsewhere is in a branch the build did not take
				HashSet<int>? seenLines = info.HasNeeds ? [.. info.IncludesSeenInFile.Where(seen => seen.Line > 0).Select(seen => seen.Line)] : null;
				bool IsRemovedLine(int index) => linesToRemove.ContainsKey(existingLines[index]) && (seenLines == null || seenLines.Contains(index + 1));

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
				int matchingHeaderLineIndex = -1;
				// Traverse all lines in file and figure out which includes that should be added or removed
				foreach (string line in existingLines)
				{
					++lineIndex;

					ReadOnlySpan<char> lineSpan = directiveLines[lineIndex].AsSpan().Trim();
					bool startsWithHash = lineSpan.Length > 0 && lineSpan[0] == '#';
					if (startsWithHash)
					{
						lineSpan = lineSpan.Slice(1).TrimStart();
					}

					if (!startsWithHash || !lineSpan.StartsWith("include"))
					{
						// Might be forward declaration..
						if (forwardDeclarationsToAdd.Remove(directiveLines[lineIndex])) // Skip adding the ones that already exists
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
							if (explain != null)
							{
								logger.LogInformation("{Explain}", explain.Append("  outcome skipped-auto-generated-content").ToString());
							}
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
					if (isCpp && matchingHeaderLineIndex == -1 && IsMatchingHeader(include, matchingH))
					{
						matchingHeaderLineIndex = lineIndex;
					}

					// If Include is not seen it means that it is probably inside a #if/#endif with condition false. These includes we can't touch
					if (!seenIncludes.Contains(include) || (seenLines != null && !seenLines.Contains(lineIndex + 1)))
					{
						continue;
					}

					bool keptForDependents = info.KeptForDependents != null && seenIncludePaths.TryGetValue(include, out string? seenPath) && info.KeptForDependents.Contains(seenPath);
					if (explainSpelledKeeps != null && !cleanedupIncludes.Contains(include))
					{
						explainSpelledKeeps.TryAdd(include, forceKeep || forceKeepScope ? "pragma-keep" : keptForDependents ? "kept-for-dependents" : lineIndex == matchingHeaderLineIndex ? "matching-header-line" : "unneeded");
					}
					// UBT requires the cpp's matching header first even when the cpp uses nothing from it
					if (!forceKeep && !forceKeepScope && !keptForDependents && !cleanedupIncludes.Contains(include) && lineIndex != matchingHeaderLineIndex)
					{
						linesToRemove.TryAdd(line, include);
					}
					else if (requiredBeforeLines != null && requiredBeforeLines.TryGetValue(include, out int requiredBeforeLine) && lineIndex > requiredBeforeLine - 1 && requiredBeforeLine - 1 > matchingHeaderLineIndex && lineIndex + 1 < firstCodeLine && includesToAdd.Contains(include))
					{
						// Spelled below its first use, it moves above it; spelled after code, it completes that code and stays; a use at or above the matching header leaves it
						if (!forceKeep && !forceKeepScope)
						{
							linesToRemove.TryAdd(line, include);
						}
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

				void FlushExplain(string outcome)
				{
					if (explain == null)
					{
						return;
					}
					HashSet<string> removedValues = [.. linesToRemove.Values];
					string FinalState(string quoted) => includesToAdd.Contains(quoted) ? (removedValues.Contains(quoted) ? "moved" : "added")
						: removedValues.Contains(quoted) ? "removed" : seenIncludes.Contains(quoted) ? "spelled" : "absent";
					foreach ((string full, string quoted, string decision, List<string> details) in explainNeeds!)
					{
						string state = FinalState(quoted);
						explain.AppendLine(decision == "needed" ? $"  need {full} -> {state}" : $"  need {full} -> {decision} [final {state}]");
						foreach (string detail in details)
						{
							explain.AppendLine($"    {detail}");
						}
					}
					foreach (string quoted in cleanedupIncludes)
					{
						explain.AppendLine($"  kept {quoted} {FinalState(quoted)} ({explainKeptBy!.GetValueOrDefault(quoted, "?")})");
					}
					foreach ((string quoted, string reason) in explainSpelledKeeps!)
					{
						if (!removedValues.Contains(quoted))
						{
							explain.AppendLine($"  kept {quoted} spelled ({reason})");
						}
					}
					foreach (string quoted in includesToAdd)
					{
						explain.AppendLine($"  {(removedValues.Contains(quoted) ? "moved" : "added")} {quoted}");
					}
					foreach (string quoted in removedValues)
					{
						if (!includesToAdd.Contains(quoted))
						{
							explain.AppendLine($"  removed {quoted}");
						}
					}
					foreach (string forwardDeclaration in forwardDeclarationsToAdd)
					{
						explain.AppendLine($"  fwd+ {forwardDeclaration}");
					}
					logger.LogInformation("{Explain}", explain.Append($"  outcome {outcome}").ToString());
				}

				// Nothing has changed! early out of this file
				if (includesToAdd.Count == 0 && linesToRemove.Count == 0 && forwardDeclarationsToAdd.Count == 0)
				{
					FlushExplain("unchanged");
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
						FlushExplain("out-of-date");
						return;
					}
				}

				FlushExplain(plans != null ? "planned" : "rewritten");

				if (plans != null)
				{
					PlannedIncludeEdits plan = new();
					foreach (string removedInclude in linesToRemove.Values)
					{
						if (!includesToAdd.Contains(removedInclude) && seenIncludePaths.TryGetValue(removedInclude, out string? removedPath))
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

				List<(string Line, ConditionalIncludePlacement Placement)>? conditionalLines = null;
				if (conditionalPlacements != null)
				{
					foreach (string includeToAdd in includesToAdd)
					{
						if (cleanedupIncludePaths.TryGetValue(includeToAdd, out string? addedPath) && conditionalPlacements.TryGetValue(addedPath, out ConditionalIncludePlacement? placement)
							&& linesToAdd.Remove("#include " + includeToAdd))
						{
							(conditionalLines ??= []).Add(("#include " + includeToAdd, placement));
						}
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

						if (!directiveLines[lineIndex - 1].TrimStart().StartsWith("#pragma", StringComparison.Ordinal))
						{
							continue;
						}

						newLines.Add("");
						foreach (string line in linesToAdd)
						{
							newLines.Add(line);
						}
						if (conditionalLines != null)
						{
							List<string> groups = GetConditionalIncludeLines(conditionalLines.Select(add => (add.Line, add.Placement with { Anchor = AfterIncludeBlockAnchor, Opened = add.Placement.Chain })))[AfterIncludeBlockAnchor];
							newLines.AddRange(linesToAdd.Count == 0 ? groups.Skip(1) : groups);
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
					int lastConfigurationLineIndex = GetLastConfigurationLineInFirstIncludeBlock(directiveLines, out int firstIncludeBlockEnd);
					int configuredIncludeLineIndex = GetConfiguredIncludeAfterFirstIncludeBlock(directiveLines, firstIncludeBlockEnd, line => linesToRemove.ContainsKey(line));
					int configuredIncludeNewIndex = -1;

					// An include whose use comes before a later #include goes where nothing between it and that use can hide it
					Dictionary<int, SortedSet<string>>? requiredLinesByAnchor = null;
					if (requiredBeforeLines != null)
					{
						foreach ((string requiredInclude, int requiredBeforeLine) in requiredBeforeLines)
						{
							string requiredLine = "#include " + requiredInclude;
							if (linesToAdd.Remove(requiredLine))
							{
								int anchor = Math.Max(GetRequiredIncludeAnchor(directiveLines, requiredBeforeLine), matchingHeaderLineIndex);
								requiredLinesByAnchor ??= [];
								if (!requiredLinesByAnchor.TryGetValue(anchor, out SortedSet<string>? anchored))
								{
									requiredLinesByAnchor[anchor] = anchored = [];
								}
								anchored.Add(requiredLine);
							}
						}
					}

					// A conditional add follows the same rule: nothing goes above the matching header
					Dictionary<int, List<string>>? conditionalLinesByAnchor = null;
					List<string>? conditionalGroupLines = null;
					if (conditionalLines != null)
					{
						conditionalLinesByAnchor = GetConditionalIncludeLines(conditionalLines.Select(add => add.Placement.Anchor == AfterIncludeBlockAnchor || add.Placement.Anchor >= matchingHeaderLineIndex ? add
							: (add.Line, GetAnchoredConditionalIncludePlacement(conditionalBlocks, blockParents, add.Placement.Chain, add.Placement.Key, matchingHeaderLineIndex))));
						conditionalLinesByAnchor.Remove(AfterIncludeBlockAnchor, out conditionalGroupLines);
					}

					bool AddRequiredLines(int anchor)
					{
						SortedSet<string>? anchored = null;
						bool added = requiredLinesByAnchor != null && requiredLinesByAnchor.Remove(anchor, out anchored);
						if (added)
						{
							newLines.AddRange(anchored!);
						}
						if (conditionalLinesByAnchor != null && conditionalLinesByAnchor.Remove(anchor, out List<string>? conditional))
						{
							newLines.AddRange(conditional);
						}
						return added;
					}

					if (AddRequiredLines(-1))
					{
						lastSeenIncludeBeforeCode = newLines.Count - 1;
					}

					bool[] removedLines = new bool[existingLines.Length];
					for (int index = 0; index < existingLines.Length; ++index)
					{
						ReadOnlySpan<char> directive = directiveLines[index].AsSpan().TrimStart();
						removedLines[index] = directive.Length > 0 && directive[0] == '#' && directive.Slice(1).TrimStart().StartsWith("include") && IsRemovedLine(index);
					}
					ICollection<int>? addAnchors = requiredLinesByAnchor?.Keys;
					if (conditionalLinesByAnchor != null && conditionalLinesByAnchor.Count != 0)
					{
						HashSet<int> anchors = [.. conditionalLinesByAnchor.Keys];
						anchors.UnionWith(addAnchors ?? []);
						addAnchors = anchors;
					}
					bool[] emptiedLines = GetEmptiedConditionalLines(existingLines, directiveLines, removedLines, addAnchors);

					int[] braceDepths = GetBraceDepths(directiveLines);
					int forwardDeclarationAnchor = GetForwardDeclarationAnchor(directiveLines, conditionalBlocks, braceDepths, firstCodeLine, codeBlock);
					int forwardDeclarationAnchorNewIndex = -1;
					for (int oldLineIndex = 0; oldLineIndex < existingLines.Length; ++oldLineIndex)
					{
						string oldLine = existingLines[oldLineIndex];
						ReadOnlySpan<char> oldLineSpan = directiveLines[oldLineIndex].AsSpan().TrimStart();
						bool startsWithHash = oldLineSpan.Length > 0 && oldLineSpan[0] == '#';
						if (startsWithHash)
						{
							oldLineSpan = oldLineSpan.Slice(1).TrimStart();
						}

						bool isInclude = startsWithHash && oldLineSpan.StartsWith("include");

						string oldLineTrimmedStart = directiveLines[oldLineIndex].TrimStart();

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

							if (!emptiedLines[oldLineIndex])
							{
								newLines.Add(oldLine);
							}
							if (AddRequiredLines(oldLineIndex) && isInFirstIncludeBlock)
							{
								lastSeenIncludeBeforeCode = newLines.Count - 1;
							}
							if (oldLineIndex == forwardDeclarationAnchor)
							{
								forwardDeclarationAnchorNewIndex = newLines.Count - 1;
							}
							continue;
						}

						contiguousNonIncludeLineCount = 0;
						if (braceDepths[oldLineIndex] > 0)
						{
							isInFirstIncludeBlock = false;
						}

						if (!IsRemovedLine(oldLineIndex))
						{
							// If we find #include SOME_DEFINE we assume that should be last and "end" the include block with that
							if (!oldLineTrimmedStart.Contains('\"', StringComparison.Ordinal) && !oldLineTrimmedStart.Contains('<', StringComparison.Ordinal))
							{
								isInFirstIncludeBlock = false;
							}
							// An add can carry the use a pending required include has to precede, so adds wait until every required include is placed
							else if (linesToAdd.Count != 0 && isInFirstIncludeBlock && configuredIncludeLineIndex == -1 && oldLineIndex > lastConfigurationLineIndex && (!isCpp || lastSeenIncludeBeforeCode != -1)
								&& (requiredLinesByAnchor == null || requiredLinesByAnchor.Count == 0))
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
							if (!includesToAdd.Contains(linesToRemove[oldLine]))
							{
								linesRemoved.Add(oldLine);
							}
						}
						AddRequiredLines(oldLineIndex);
						if (oldLineIndex == forwardDeclarationAnchor)
						{
							forwardDeclarationAnchorNewIndex = newLines.Count - 1;
						}

						if (isInFirstIncludeBlock)
						{
							lastSeenIncludeBeforeCode = newLines.Count - 1;
						}
					}

					List<string> trailingLines = [.. linesToAdd, .. conditionalGroupLines ?? []];
					if (trailingLines.Count > 0 && configuredIncludeNewIndex != -1)
					{
						// The .generated.h has to stay the last include, as in the branch below
						int insertPos = configuredIncludeNewIndex + 1;
						if (newLines[configuredIncludeNewIndex].Contains(".generated.h", StringComparison.Ordinal) || newLines[configuredIncludeNewIndex].Contains(".gen.h", StringComparison.Ordinal))
						{
							--insertPos;
						}

						newLines.InsertRange(insertPos, trailingLines);
						if (forwardDeclarationAnchorNewIndex != -1 && forwardDeclarationAnchorNewIndex >= insertPos - 1)
						{
							forwardDeclarationAnchorNewIndex += trailingLines.Count;
						}
						if (lastSeenIncludeBeforeCode >= insertPos)
						{
							lastSeenIncludeBeforeCode += trailingLines.Count;
						}
						// Forward declarations go after the new includes, which end at the configured include's new index (it moved past them if it
						// is the .generated.h), and not in an existing forward declaration block that comes before them
						lastSeenIncludeBeforeCode = Math.Max(lastSeenIncludeBeforeCode, configuredIncludeNewIndex + trailingLines.Count);
						if (firstForwardDeclareLineIndex >= insertPos)
						{
							firstForwardDeclareLineIndex += trailingLines.Count;
						}
						else
						{
							firstForwardDeclareLineIndex = -1;
						}
					}
					else if (trailingLines.Count > 0)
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

						newLines.InsertRange(insertPos, trailingLines);
						lastSeenIncludeBeforeCode += trailingLines.Count;
						if (forwardDeclarationAnchorNewIndex != -1 && forwardDeclarationAnchorNewIndex >= insertPos - 1)
						{
							forwardDeclarationAnchorNewIndex += trailingLines.Count;
						}

						if (firstForwardDeclareLineIndex != -1 && firstForwardDeclareLineIndex > lastSeenIncludeBeforeCode)
						{
							firstForwardDeclareLineIndex += trailingLines.Count;
						}
					}

					if (forwardDeclarationsToAdd.Count > 0)
					{
						// TODO: Need to make sure we are not in #if/#endif
						InsertForwardDeclarations(newLines, Math.Max(lastSeenIncludeBeforeCode, forwardDeclarationAnchorNewIndex), firstForwardDeclareLineIndex, forwardDeclarationsToAdd);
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
			bool p4Success = true;
			const int MaxP4Processes = 32;

			void WaitForOldestP4()
			{
				Process p4Process = p4Processes[0];
				p4Processes.RemoveAt(0);
				p4Process.WaitForExit();
				if (p4Process.ExitCode != 0)
				{
					p4Success = false;
					logger.LogError("p4 edit failed - {P4Arguments}", p4Process.StartInfo.Arguments);
				}
				p4Process.Close();
			}

			void AddP4Process(string arguments)
			{
				if (p4Processes.Count >= MaxP4Processes)
				{
					WaitForOldestP4();
				}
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
				while (p4Processes.Count > 0)
				{
					WaitForOldestP4();
				}
				bool success = p4Success;
				p4Success = true;
				return success;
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
					WriteAllLinesRetrying(info.File, newLines, logger);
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
		/// What the needs supply through their own closures; holds a need only when another need reaches it
		/// </summary>
		internal static HashSet<string> GetDeliveredByNeeds(IWYUInfo info)
		{
			HashSet<string> delivered = [];
			foreach (IWYUIncludeEntry include in info.Includes)
			{
				if (include.Resolved != null && include.Resolved != info)
				{
					CalculateTransitive(info, include.Resolved, delivered, null, false, false);
				}
			}
			return delivered;
		}

		/// <summary>
		/// Calculate all indirect transitive includes for a file. This list contains does not contain itself and will handle circular dependencies
		/// </summary>
		internal static void CalculateTransitive(IWYUInfo root, IWYUInfo info, HashSet<string> transitiveIncludes, HashSet<string>? transitiveForwardDeclarations, bool useSeenIncludes, bool skipPendingRemovals)
		{
			List<IWYUIncludeEntry> includes = useSeenIncludes ? info.IncludesSeenInFile : info.Includes;
			// A file rewritten this pass also supplies what it adds: every recommended include is spelled there or reached through one that is.
			IEnumerable<IWYUIncludeEntry> walked = useSeenIncludes && skipPendingRemovals && info.RewrittenThisPass ? includes.Concat(info.Includes) : includes;
			foreach (IWYUIncludeEntry include in walked)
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
				else if (useSeenIncludes && include.UnrecordedIncludes != null)
				{
					CalculateTransitiveUnrecorded(root, include.UnrecordedIncludes, transitiveIncludes, transitiveForwardDeclarations, skipPendingRemovals);
				}
			}

			if (transitiveForwardDeclarations == null)
			{
				return;
			}

			foreach (IWYUForwardEntry forwardDeclaration in info.ForwardDeclarations)
			{
				// A rewritten file also supplies the declarations it needs
				if (forwardDeclaration.Present || (useSeenIncludes && skipPendingRemovals && info.RewrittenThisPass))
				{
					transitiveForwardDeclarations.Add(forwardDeclaration.Printable);
				}
			}
		}

		/// <summary>
		/// For -ExplainFile: the first include path, breadth first, from a kept include to the target over the edges of <see cref="SeenClosureOf"/>
		/// </summary>
		internal static List<string>? FindSeenClosurePath(IWYUInfo file, IWYUIncludeEntry from, string target)
		{
			IWYUInfo root = from.Resolved ?? file;
			Dictionary<string, IWYUIncludeEntry?> parents = new(StringComparer.Ordinal) { [from.Full] = null };
			Queue<IWYUIncludeEntry> queue = new();
			queue.Enqueue(from);
			while (queue.Count != 0)
			{
				IWYUIncludeEntry current = queue.Dequeue();
				IEnumerable<IWYUIncludeEntry> next;
				if (current.Resolved != null)
				{
					IWYUInfo node = current.Resolved;
					next = node.RewrittenThisPass ? node.IncludesSeenInFile.Concat(node.Includes).Where(entry => node.RecommendedIncludePaths.Contains(entry.Full)) : node.IncludesSeenInFile;
				}
				else
				{
					next = current.UnrecordedIncludes ?? [];
				}
				foreach (IWYUIncludeEntry entry in next)
				{
					if (entry.Resolved == root || parents.ContainsKey(entry.Full))
					{
						continue;
					}
					parents[entry.Full] = current;
					if (entry.Full == target)
					{
						List<string> path = [];
						for (IWYUIncludeEntry? step = entry; step != null; step = parents[step.Full])
						{
							path.Add(step.Full);
						}
						path.Reverse();
						return path;
					}
					queue.Enqueue(entry);
				}
			}
			return null;
		}

		/// <summary>
		/// Gives each kept include without a record the seen closure of what the graphs show it including
		/// </summary>
		internal static void CalculateUnrecordedSeenClosures(IWYUInfo info, bool keepsRedundantSeen)
		{
			foreach (IWYUIncludeEntry include in GetExcusingIncludes(info, keepsRedundantSeen))
			{
				if (include.Resolved == null && include.UnrecordedIncludes != null)
				{
					(HashSet<string> Includes, HashSet<string> ForwardDeclarations) closure = (new(StringComparer.Ordinal), new(StringComparer.Ordinal));
					CalculateTransitiveUnrecorded(info, include.UnrecordedIncludes, closure.Includes, closure.ForwardDeclarations, true);
					include.UnrecordedSeenClosure = closure;
				}
			}
		}

		private static void CalculateTransitiveUnrecorded(IWYUInfo root, List<IWYUIncludeEntry> includes,HashSet<string> transitiveIncludes, HashSet<string>? transitiveForwardDeclarations, bool skipPendingRemovals)
		{
			foreach (IWYUIncludeEntry include in includes)
			{
				if (include.Resolved == root || !transitiveIncludes.Add(include.Full))
				{
					continue;
				}
				if (include.Resolved != null)
				{
					CalculateTransitive(root, include.Resolved, transitiveIncludes, transitiveForwardDeclarations, true, skipPendingRemovals);
				}
				else if (include.UnrecordedIncludes != null)
				{
					CalculateTransitiveUnrecorded(root, include.UnrecordedIncludes, transitiveIncludes, transitiveForwardDeclarations, skipPendingRemovals);
				}
			}
		}

		/// <summary>
		/// The conditional block of the first include block, where added includes go
		/// </summary>
		internal static int GetAddedIncludeBlock(IReadOnlyDictionary<string, int> spelledLines, int[] conditionalBlocks, int firstCodeLine)
		{
			int firstSpelledLine = spelledLines.Count != 0 ? spelledLines.Values.Min() : 0;
			return firstSpelledLine != 0 && firstSpelledLine < firstCodeLine ? conditionalBlocks[firstSpelledLine - 1] : 0;
		}

		/// <summary>
		/// The conditional block an add required before requiredBeforeLine lands in, after its required-include anchor; addedBlock without one
		/// </summary>
		internal static int GetAddedIncludeBlock(IReadOnlyList<string> directiveLines, int[] conditionalBlocks, int requiredBeforeLine, int addedBlock)
		{
			if (requiredBeforeLine <= 0)
			{
				return addedBlock;
			}
			int anchor = GetRequiredIncludeAnchor(directiveLines, requiredBeforeLine);
			return anchor >= 0 && anchor < conditionalBlocks.Length ? conditionalBlocks[anchor] : 0;
		}

		/// <summary>
		/// The first code line below the first include block, where added includes are written. The block runs from the first include over
		/// at most ten code lines between includes and ends at an #if, an include inside braces or a macro #include.
		/// </summary>
		internal static int GetIncludeBlockCodeLine(string[] lines, string[] directiveLines, int firstCodeLine)
		{
			int lastInclude = GetFirstIncludeBlockLastInclude(directiveLines);
			if (lastInclude == -1 || lastInclude + 1 < firstCodeLine)
			{
				return firstCodeLine;
			}
			int codeLine = GetFirstCodeLine(new ArraySegment<string>(lines, lastInclude + 1, lines.Length - lastInclude - 1));
			return codeLine == Int32.MaxValue ? codeLine : lastInclude + 1 + codeLine;
		}

		/// <summary>
		/// Index of the last include of the first include block as UpdateFile walks it, or -1 when there is none.
		/// </summary>
		internal static int GetFirstIncludeBlockLastInclude(string[] directiveLines)
		{
			int[] braceDepths = GetBraceDepths(directiveLines);
			int contiguousNonIncludeLineCount = 0;
			int lastInclude = -1;
			for (int index = 0; index < directiveLines.Length; ++index)
			{
				string trimmed = directiveLines[index].TrimStart();
				ReadOnlySpan<char> directive = trimmed.AsSpan();
				bool isInclude = directive.Length > 0 && directive[0] == '#' && directive.Slice(1).TrimStart().StartsWith("include");
				if (!isInclude)
				{
					if (trimmed.Length != 0)
					{
						++contiguousNonIncludeLineCount;
					}
					if (lastInclude != -1 && (contiguousNonIncludeLineCount > 10 || trimmed.StartsWith("#if", StringComparison.Ordinal)))
					{
						break;
					}
					continue;
				}
				contiguousNonIncludeLineCount = 0;
				if (braceDepths[index] > 0 || (!trimmed.Contains('\"', StringComparison.Ordinal) && !trimmed.Contains('<', StringComparison.Ordinal)))
				{
					break;
				}
				lastInclude = index;
			}
			return lastInclude;
		}

		/// <summary>
		/// Per line, the id of the innermost #if/#elif/#else branch it sits in, or 0 outside any; an #ifndef/#define include guard is no branch.
		/// </summary>
		internal static int[] GetConditionalBlocks(IReadOnlyList<string> lines) => GetConditionalBlocks(lines, out _);

		/// <summary>
		/// GetConditionalBlocks, with the id of the block each block sits in: parents[id], 0 for a block outside any.
		/// </summary>
		internal static int[] GetConditionalBlocks(IReadOnlyList<string> lines, out List<int> parents)
		{
			int[] result = new int[lines.Count];
			Stack<int> open = new();
			int nextId = 0;
			parents = [0];
			List<int> parentOf = parents;
			int Open()
			{
				parentOf.Add(open.Count > 0 ? open.Peek() : 0);
				return ++nextId;
			}
			string? guard = null;
			bool firstDirective = true;
			for (int index = 0; index < lines.Count; ++index)
			{
				ReadOnlySpan<char> span = lines[index].AsSpan().Trim();
				if (span.Length != 0 && span[0] == '#')
				{
					span = span.Slice(1).TrimStart();
					if (firstDirective)
					{
						firstDirective = false;
						if (span.StartsWith("ifndef", StringComparison.Ordinal))
						{
							guard = span.Slice("ifndef".Length).Trim().ToString();
							continue;
						}
					}
					else if (guard != null)
					{
						bool isGuard = span.StartsWith("define", StringComparison.Ordinal) && span.Slice("define".Length).Trim().ToString() == guard;
						open.Push(isGuard ? 0 : Open());
						guard = null;
						if (isGuard)
						{
							continue;
						}
					}

					if (span.StartsWith("if", StringComparison.Ordinal))
					{
						open.Push(Open());
					}
					else if (span.StartsWith("el", StringComparison.Ordinal) && open.Count > 0)
					{
						open.Pop();
						open.Push(Open());
					}
					else if (span.StartsWith("endif", StringComparison.Ordinal) && open.Count > 0)
					{
						open.Pop();
						result[index] = open.Count > 0 ? open.Peek() : 0;
						continue;
					}
				}
				result[index] = open.Count > 0 ? open.Peek() : 0;
			}
			return result;
		}

		/// <summary>
		/// Per line, whether it belongs to an #if ... #endif block that removals left with only blank lines, nested ones included, or is a
		/// blank line after such a block that would double the one before it
		/// </summary>
		internal static bool[] GetEmptiedConditionalLines(IReadOnlyList<string> lines, IReadOnlyList<string> directiveLines, IReadOnlyList<bool> removed, ICollection<int>? anchors)
		{
			bool[] result = new bool[lines.Count];
			Stack<(int Start, bool HasContent, bool HasRemoved)> open = new();
			for (int index = 0; index < lines.Count; ++index)
			{
				ReadOnlySpan<char> span = directiveLines[index].AsSpan().Trim();
				bool isDirective = span.Length != 0 && span[0] == '#';
				if (isDirective)
				{
					span = span.Slice(1).TrimStart();
				}

				if (isDirective && span.StartsWith("if", StringComparison.Ordinal))
				{
					open.Push((index, false, false));
				}
				else if (isDirective && span.StartsWith("endif", StringComparison.Ordinal) && open.Count > 0)
				{
					(int start, bool hasContent, bool hasRemoved) = open.Pop();
					bool emptied = !hasContent && hasRemoved;
					if (emptied)
					{
						Array.Fill(result, true, start, index - start + 1);
					}
					if (open.Count > 0)
					{
						(int Start, bool HasContent, bool HasRemoved) parent = open.Pop();
						open.Push(emptied ? (parent.Start, parent.HasContent, true) : (parent.Start, true, parent.HasRemoved));
					}
				}
				else if (!(isDirective && span.StartsWith("el", StringComparison.Ordinal)) && open.Count > 0)
				{
					(int Start, bool HasContent, bool HasRemoved) frame = open.Pop();
					if (removed[index])
					{
						frame.HasRemoved = true;
					}
					else if (!String.IsNullOrWhiteSpace(lines[index]))
					{
						frame.HasContent = true;
					}
					open.Push(frame);
				}

				if (anchors != null && open.Count > 0 && anchors.Contains(index))
				{
					(int Start, bool HasContent, bool HasRemoved) frame = open.Pop();
					open.Push((frame.Start, true, frame.HasRemoved));
				}
			}

			int lastKept = -1;
			bool afterEmptied = false;
			for (int index = 0; index < lines.Count; ++index)
			{
				if (result[index])
				{
					afterEmptied = true;
				}
				else if (!removed[index])
				{
					if (afterEmptied && lastKept != -1 && String.IsNullOrWhiteSpace(lines[index]) && String.IsNullOrWhiteSpace(lines[lastKept]))
					{
						result[index] = true;
					}
					else
					{
						lastKept = index;
					}
					afterEmptied = false;
				}
			}
			return result;
		}

		/// <summary>
		/// The innermost conditional block holding every code line, or 0 when some code is outside any block; lone forward declarations do not count
		/// </summary>
		internal static int GetCodeEnclosingBlock(IReadOnlyList<string> lines, int[] conditionalBlocks, IReadOnlyList<int> parents)
		{
			int common = -1;
			bool inBlockComment = false;
			for (int i = 0; i < lines.Count; ++i)
			{
				ReadOnlySpan<char> line = lines[i].AsSpan().Trim();
				bool isCode = false;
				while (!line.IsEmpty && !isCode)
				{
					if (inBlockComment)
					{
						int end = line.IndexOf("*/", StringComparison.Ordinal);
						if (end == -1)
						{
							break;
						}
						inBlockComment = false;
						line = line.Slice(end + 2).TrimStart();
					}
					else if (line.StartsWith("/*", StringComparison.Ordinal))
					{
						inBlockComment = true;
						line = line.Slice(2);
					}
					else if (line.StartsWith("//", StringComparison.Ordinal) || line[0] == '#' || IsLoneForwardDeclaration(line))
					{
						break;
					}
					else
					{
						isCode = true;
					}
				}
				if (!isCode)
				{
					continue;
				}

				int block = conditionalBlocks[i];
				if (common == -1)
				{
					common = block;
				}
				while (common != block)
				{
					if (common > block)
					{
						common = parents[common];
					}
					else
					{
						block = parents[block];
					}
				}
				if (common == 0)
				{
					return 0;
				}
			}
			return Math.Max(common, 0);
		}

		/// <summary>
		/// True if block inner is block outer or sits in it, directly or through nested blocks; every block sits in block 0.
		/// </summary>
		internal static bool IsSameOrNestedBlock(int inner, int outer, IReadOnlyList<int> parents)
		{
			for (; inner > outer; inner = parents[inner])
			{
			}
			return inner == outer;
		}

		/// <summary>
		/// True if an include in excuserBlock supplies one in excusedBlock: the excuser is outside any block, in the same one, or in the
		/// block holding all code (codeBlock). The last never drops an include in a block enclosing the excuser's, which serves the lines outside it.
		/// </summary>
		internal static bool ExcusesFromBlock(int excuserBlock, int excusedBlock, bool excusedIsSpelled, int codeBlock, IReadOnlyList<int> parents)
		{
			return excuserBlock == excusedBlock || (!(excusedIsSpelled && IsSameOrNestedBlock(excuserBlock, excusedBlock, parents)) && IsSameOrNestedBlock(codeBlock, excuserBlock, parents));
		}

		/// <summary>
		/// Writes the file in its original encoding, retrying while another process holds it open
		/// </summary>
		internal static void WriteAllLinesRetrying(string path, List<string> lines, ILogger logger)
		{
			const int MaxAttempts = 20;
			for (int attempt = 1; ; ++attempt)
			{
				try
				{
					File.WriteAllLines(path, lines, new UTF8Encoding(HasUtf8ByteOrderMark(path)));
					return;
				}
				catch (IOException e) when (attempt < MaxAttempts)
				{
					logger.LogDebug("Retrying write of {IWYUFilePath} ({Attempt}/{MaxAttempts}): {Message}", path, attempt, MaxAttempts, e.Message);
					Thread.Sleep(250 * attempt);
				}
			}
		}

		internal static bool HasUtf8ByteOrderMark(string path)
		{
			Span<byte> head = stackalloc byte[3];
			using FileStream stream = new(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
			return stream.ReadAtLeast(head, 3, throwOnEndOfStream: false) == 3 && head[0] == 0xEF && head[1] == 0xBB && head[2] == 0xBF;
		}

		/// <summary>
		/// Index of the last #include or #endif above the first code line in the block holding all code, else of that block's opening
		/// directive, or -1. Added forward declarations go after it.
		/// </summary>
		internal static int GetForwardDeclarationAnchor(IReadOnlyList<string> directiveLines, int[] conditionalBlocks, int[] braceDepths, int firstCodeLine, int codeBlock)
		{
			for (int index = Math.Min(firstCodeLine - 1, directiveLines.Count) - 1; index >= 0; --index)
			{
				ReadOnlySpan<char> span = directiveLines[index].AsSpan().TrimStart();
				if (conditionalBlocks[index] != codeBlock || braceDepths[index] > 0 || span.Length == 0 || span[0] != '#')
				{
					continue;
				}
				span = span.Slice(1).TrimStart();
				if (span.StartsWith("include", StringComparison.Ordinal) || span.StartsWith("endif", StringComparison.Ordinal)
					|| (codeBlock != 0 && (span.StartsWith("if", StringComparison.Ordinal) || span.StartsWith("el", StringComparison.Ordinal))))
				{
					return index;
				}
			}
			return -1;
		}

		/// <summary>
		/// A need transferred from a generated source, spelled the way the file already includes that header
		/// </summary>
		internal static IWYUIncludeEntry WithSpellingSeenInFile(IWYUIncludeEntry need, IWYUInfo owner)
		{
			IWYUIncludeEntry? spelled = null;
			foreach (IWYUIncludeEntry seen in owner.IncludesSeenInFile)
			{
				if (seen.Full == need.Full && (spelled == null || (seen.Line > 0 && (spelled.Line == 0 || seen.Line < spelled.Line))))
				{
					spelled = seen;
				}
			}
			if (spelled == null || (spelled.Printable == need.Printable && spelled.System == need.System))
			{
				return need;
			}
			return new IWYUIncludeEntry
			{
				Full = need.Full, Printable = spelled.Printable, System = spelled.System, Reasons = need.Reasons, Resolved = need.Resolved, InsideDecl = need.InsideDecl,
				RequiredBeforeLine = need.RequiredBeforeLine, ConditionLines = need.ConditionLines, ConditionChains = need.ConditionChains, Facades = need.Facades, Before = need.Before,
			};
		}

		/// <summary>
		/// 1-based line of the first #include spelling each seen include, keyed by full path; a line the .wio states wins
		/// </summary>
		internal static Dictionary<string, int> GetSpelledIncludeLines(IReadOnlyList<string> lines, IEnumerable<IWYUIncludeEntry> seenInFile)
		{
			Dictionary<string, int> result = [];
			Dictionary<string, string> seenPaths = [];
			foreach (IWYUIncludeEntry seen in seenInFile)
			{
				if (seen.Line > 0 && seen.Line <= lines.Count)
				{
					result[seen.Full] = result.TryGetValue(seen.Full, out int other) ? Math.Min(other, seen.Line) : seen.Line;
				}
				else
				{
					seenPaths.TryAdd(seen.System ? $"<{seen.Printable}>" : $"\"{seen.Printable}\"", seen.Full);
				}
			}
			if (seenPaths.Count == 0)
			{
				return result;
			}

			for (int index = 0; index < lines.Count; ++index)
			{
				ReadOnlySpan<char> span = lines[index].AsSpan().Trim();
				if (span.Length == 0 || span[0] != '#')
				{
					continue;
				}
				span = span.Slice(1).TrimStart();
				if (!span.StartsWith("include", StringComparison.Ordinal))
				{
					continue;
				}
				span = span.Slice("include".Length).TrimStart();
				if (span.Length == 0 || (span[0] != '"' && span[0] != '<'))
				{
					continue;
				}
				int close = span.Slice(1).IndexOf(span[0] == '"' ? '"' : '>');
				if (close != -1 && seenPaths.TryGetValue(span.Slice(0, close + 2).ToString(), out string? full))
				{
					result.TryAdd(full, index + 1);
				}
			}
			return result;
		}

		/// <summary>
		/// True if the excusing include is written above every line the excused one is required before. One spelled at or after
		/// firstCodeLine never moves; one added with no required line only excuses one with none either.
		/// </summary>
		internal static bool IsPlacedAboveRequiredLine(IWYUIncludeEntry excuser, int excuserSpelledLine, IWYUIncludeEntry excused, int firstCodeLine)
		{
			return IsPlacedAboveRequiredLine(excuser.RequiredBeforeLine, excuserSpelledLine, excused.RequiredBeforeLine, firstCodeLine);
		}

		internal static bool IsPlacedAboveRequiredLine(int excuserRequiredBeforeLine, int excuserSpelledLine, int excusedRequiredBeforeLine, int firstCodeLine)
		{
			return (excusedRequiredBeforeLine == 0 && excuserSpelledLine < firstCodeLine)
				||(excuserSpelledLine != 0 && excuserSpelledLine < excusedRequiredBeforeLine)
				|| (excuserRequiredBeforeLine != 0 && excuserRequiredBeforeLine <= excusedRequiredBeforeLine && (excuserSpelledLine == 0 || excuserSpelledLine < firstCodeLine));
		}

		/// <summary>
		/// Required line of an include once it excuses another: the earlier of its own and the excused one's, 0 meaning anywhere.
		/// </summary>
		internal static int GetExcuserRequiredBeforeLine(int excuserRequiredBeforeLine, int excusedRequiredBeforeLine)
		{
			return excusedRequiredBeforeLine != 0 && (excuserRequiredBeforeLine == 0 || excusedRequiredBeforeLine < excuserRequiredBeforeLine) ? excusedRequiredBeforeLine : excuserRequiredBeforeLine;
		}

		/// <summary>
		/// True if an unconditional add is written above the excused one's required line once it takes that line: after the last include
		/// above it, never above the matching header at matchingHeaderLine (0 when none).
		/// </summary>
		internal static bool IsAddWrittenAboveRequiredLine(int excuserSpelledLine, bool excuserConditionalAdd, int excusedRequiredBeforeLine, int matchingHeaderLine)
		{
			return excuserSpelledLine == 0 && !excuserConditionalAdd && excusedRequiredBeforeLine > 0 && matchingHeaderLine < excusedRequiredBeforeLine;
		}

		/// <summary>
		/// True if a conditional add placed after anchor is written above the excused one's required line; it never takes that line.
		/// </summary>
		internal static bool IsConditionalAddWrittenAboveRequiredLine(int anchor, int firstIncludeBlockEnd, int excusedRequiredBeforeLine, int matchingHeaderLine)
		{
			int writtenAfter = anchor == AfterIncludeBlockAnchor ? firstIncludeBlockEnd - 1 : Math.Max(anchor, matchingHeaderLine - 1);
			return excusedRequiredBeforeLine > 0 && writtenAfter + 1 < excusedRequiredBeforeLine;
		}

		/// <summary>
		/// 1-based line of the first spelled include naming the cpp's matching header, 0 when there is none.
		/// </summary>
		internal static int GetMatchingHeaderLine(IReadOnlyDictionary<string, int> spelledLines, string matchingH)
		{
			int result = 0;
			foreach ((string full, int line) in spelledLines)
			{
				if ((result == 0 || line < result) && IsMatchingHeader($"\"{full}\"", matchingH))
				{
					result = line;
				}
			}
			return result;
		}

		/// <summary>
		/// 1-based line of the #include of a generated source inlined into the file, spelled as a path or through UE_INLINE_GENERATED_CPP_BY_NAME; 0 when there is none.
		/// </summary>
		internal static int GetGeneratedSourceIncludeLine(IReadOnlyList<string> lines, IReadOnlyDictionary<string, int> spelledLines, string generatedSource)
		{
			if (spelledLines.TryGetValue(generatedSource, out int spelledLine))
			{
				return spelledLine;
			}
			if (!generatedSource.EndsWith(".gen.cpp", StringComparison.Ordinal))
			{
				return 0;
			}
			int nameStart = generatedSource.LastIndexOf('/') + 1;
			string name = generatedSource.Substring(nameStart, generatedSource.Length - nameStart - ".gen.cpp".Length);
			for (int index = 0; index < lines.Count; ++index)
			{
				ReadOnlySpan<char> span = lines[index].AsSpan().Trim();
				if (span.Length == 0 || span[0] != '#')
				{
					continue;
				}
				span = span.Slice(1).TrimStart();
				if (!span.StartsWith("include", StringComparison.Ordinal))
				{
					continue;
				}
				span = span.Slice("include".Length).TrimStart();
				if (!span.StartsWith("UE_INLINE_GENERATED_CPP_BY_NAME", StringComparison.Ordinal))
				{
					continue;
				}
				int open = span.IndexOf('(');
				int close = span.IndexOf(')');
				if (open != -1 && close > open && span.Slice(open + 1, close - open - 1).Trim().SequenceEqual(name))
				{
					return index + 1;
				}
			}
			return 0;
		}

		/// <summary>
		/// The 1-based line an include must stay above: the first of its RequiredBeforeLine, the #include of a generated source needing it
		/// and the lines of the needs it precedes; 0 when none
		/// </summary>
		internal static int GetRequiredBeforeLine(IWYUIncludeEntry entry, IReadOnlyDictionary<string, int>? generatedSourceRequiredLines, IReadOnlyDictionary<string, int> spelledLines)
		{
			int requiredBeforeLine = entry.RequiredBeforeLine;
			if (generatedSourceRequiredLines != null && generatedSourceRequiredLines.TryGetValue(entry.Full, out int generatedLine) && (requiredBeforeLine == 0 || generatedLine < requiredBeforeLine))
			{
				requiredBeforeLine = generatedLine;
			}
			foreach (string before in entry.Before)
			{
				if (before != entry.Full && spelledLines.TryGetValue(before, out int beforeLine) && (requiredBeforeLine == 0 || beforeLine < requiredBeforeLine))
				{
					requiredBeforeLine = beforeLine;
				}
			}
			return requiredBeforeLine;
		}

		/// <summary>
		/// For each need of an inlined generated source, the kept include that must stay above that source's #include: the first kept
		/// include above it delivering the need, else the need itself, else the first kept include reaching it. Maps it to that #include's line.
		/// </summary>
		internal static Dictionary<string, int>? GetGeneratedSourceRequiredLines(IWYUInfo info, IReadOnlyList<string> lines, IReadOnlyDictionary<string, int> spelledLines)
		{
			if (info.GeneratedSourceNeeds == null)
			{
				return null;
			}
			Dictionary<string, int>? result = null;
			foreach ((string needed, string generatedSource) in info.GeneratedSourceNeeds.OrderBy(pair => pair.Key, StringComparer.Ordinal))
			{
				int generatedLine = GetGeneratedSourceIncludeLine(lines, spelledLines, generatedSource);
				if (generatedLine == 0)
				{
					continue;
				}
				IWYUIncludeEntry? carrier = null;
				foreach (IWYUIncludeEntry include in info.Includes)
				{
					if (include.Full == info.File || include.Full == generatedSource || (include.Full != needed && SeenClosureOf(include, false)?.Contains(needed) != true))
					{
						continue;
					}
					int spelledLine = spelledLines.GetValueOrDefault(include.Full);
					if (spelledLine != 0 && spelledLine < generatedLine)
					{
						carrier = include;
						break;
					}
					if (carrier == null || (include.Full == needed && carrier.Full != needed))
					{
						carrier = include;
					}
				}
				if (carrier != null)
				{
					result ??= new(StringComparer.Ordinal);
					result[carrier.Full] = result.TryGetValue(carrier.Full, out int other) ? Math.Min(other, generatedLine) : generatedLine;
				}
			}
			return result;
		}

		/// <summary>
		/// 1-based first line that is not blank, a comment, a directive or a lone forward declaration; int.MaxValue when none
		/// </summary>
		internal static int GetFirstCodeLine(IReadOnlyList<string> lines)
		{
			bool inBlockComment = false;
			for (int i = 0; i < lines.Count; ++i)
			{
				ReadOnlySpan<char> line = lines[i].AsSpan().Trim();
				while (!line.IsEmpty)
				{
					if (inBlockComment)
					{
						int end = line.IndexOf("*/", StringComparison.Ordinal);
						if (end == -1)
						{
							break;
						}
						inBlockComment = false;
						line = line.Slice(end + 2).TrimStart();
					}
					else if (line.StartsWith("/*", StringComparison.Ordinal))
					{
						inBlockComment = true;
						line = line.Slice(2);
					}
					else if (line.StartsWith("//", StringComparison.Ordinal) || line[0] == '#' || IsLoneForwardDeclaration(line))
					{
						break;
					}
					else
					{
						return i + 1;
					}
				}
			}
			return Int32.MaxValue;
		}

		/// <summary>
		/// True for a trimmed "class Name;" or "struct Name;", optionally in one-line namespaces and with a trailing line comment
		/// </summary>
		internal static bool IsLoneForwardDeclaration(ReadOnlySpan<char> line)
		{
			int comment = line.IndexOf("//", StringComparison.Ordinal);
			if (comment != -1)
			{
				line = line.Slice(0, comment).TrimEnd();
			}
			while (line.StartsWith("namespace ", StringComparison.Ordinal))
			{
				int open = line.IndexOf('{');
				if (open == -1 || line[^1] != '}')
				{
					return false;
				}
				line = line.Slice(open + 1, line.Length - open - 2).Trim();
			}
			if (line.StartsWith("class ", StringComparison.Ordinal))
			{
				line = line.Slice("class ".Length).TrimStart();
			}
			else if (line.StartsWith("struct ", StringComparison.Ordinal))
			{
				line = line.Slice("struct ".Length).TrimStart();
			}
			else
			{
				return false;
			}
			if (line.Length < 2 || line[^1] != ';')
			{
				return false;
			}
			foreach (char c in line.Slice(0, line.Length - 1).TrimEnd())
			{
				if (!Char.IsAsciiLetterOrDigit(c) && c != '_')
				{
					return false;
				}
			}
			return true;
		}

		/// <summary>
		/// The lines with each one starting inside a /* */ comment turned into a // comment, so a commented #include is no directive
		/// </summary>
		internal static string[] MaskBlockCommentLines(IReadOnlyList<string> lines)
		{
			string[] result = new string[lines.Count];
			bool inBlockComment = false;
			for (int index = 0; index < lines.Count; ++index)
			{
				string line = lines[index];
				result[index] = inBlockComment && !String.IsNullOrWhiteSpace(line) ? "//" + line : line;
				for (int i = 0; i < line.Length; ++i)
				{
					bool slashNext = i + 1 < line.Length && line[i + 1] == '/';
					if (inBlockComment)
					{
						if (line[i] == '*' && slashNext)
						{
							inBlockComment = false;
							++i;
						}
					}
					else if (line[i] == '/' && slashNext)
					{
						break;
					}
					else if (line[i] == '/' && i + 1 < line.Length && line[i + 1] == '*')
					{
						inBlockComment = true;
						++i;
					}
					else if (line[i] == '"' || (line[i] == '\'' && (i == 0 || !Char.IsLetterOrDigit(line[i - 1]))))
					{
						char quote = line[i];
						for (++i; i < line.Length && line[i] != quote; ++i)
						{
							if (line[i] == '\\')
							{
								++i;
							}
						}
					}
				}
			}
			return result;
		}

		/// <summary>
		/// True if the quoted or angled include names the cpp's matching header, which UBT requires as the cpp's first include.
		/// </summary>
		internal static bool IsMatchingHeader(string include, string matchingH)
		{
			if (matchingH.Length == 0 || include.Length < 2)
			{
				return false;
			}
			ReadOnlySpan<char> name = include.AsSpan(1, include.Length - 2);
			return name.Slice(name.LastIndexOf('/') + 1).Equals(matchingH, StringComparison.OrdinalIgnoreCase);
		}

		/// <summary>
		/// The first seen include of a cpp naming its matching header, always kept; null for a header or when a recommended include names it
		/// </summary>
		internal static IWYUIncludeEntry? FindSeenMatchingHeader(IWYUInfo info)
		{
			if (!info.IsCpp)
			{
				return null;
			}
			int lastSlash = info.File.LastIndexOf('/') + 1;
			string matchingH = String.Concat(info.File.AsSpan(lastSlash, info.File.Length - lastSlash - 4), ".h");
			bool Names(IWYUIncludeEntry entry) => entry.Full != info.File && IsMatchingHeader(entry.System ? $"<{entry.Printable}>" : $"\"{entry.Printable}\"", matchingH);
			return info.Includes.Exists(Names) ? null : info.IncludesSeenInFile.Find(Names);
		}

		/// <summary>
		/// Includes of the rewritten file that may excuse another: the recommended ones, the kept matching header and, unless redundant
		/// includes are removed, the spelled includes they reach
		/// </summary>
		internal static List<IWYUIncludeEntry> GetExcusingIncludes(IWYUInfo info, bool keepsRedundantSeen)
		{
			List<IWYUIncludeEntry> excusing = info.SeenMatchingHeader == null ? info.Includes : [.. info.Includes, info.SeenMatchingHeader];
			if (!keepsRedundantSeen)
			{
				return excusing;
			}
			HashSet<string>? listed = null;
			List<IWYUIncludeEntry>? remaining = null;
			foreach (IWYUIncludeEntry seen in info.IncludesSeenInFile)
			{
				if (seen.Full != info.File && info.TransitiveIncludes.Contains(seen.Full))
				{
					listed ??= excusing.Select(entry => entry.Full).ToHashSet(StringComparer.Ordinal);
					if (listed.Add(seen.Full))
					{
						(remaining ??= []).Add(seen);
					}
				}
			}
			return remaining == null ? excusing : [.. excusing, .. remaining];
		}

		/// <summary>
		/// Brace depth at the start of each line, skipping directives, line comments and literals; an #include inside braces is in no
		/// include block. Cached per lines instance, since it is asked once per add.
		/// </summary>
		internal static int[] GetBraceDepths(IReadOnlyList<string> lines)
		{
			return s_braceDepths.GetValue(lines, CalculateBraceDepths);
		}

		static readonly System.Runtime.CompilerServices.ConditionalWeakTable<IReadOnlyList<string>, int[]> s_braceDepths = [];

		static int[] CalculateBraceDepths(IReadOnlyList<string> lines)
		{
			int[] depths = new int[lines.Count];
			int depth = 0;
			for (int index = 0; index < lines.Count; ++index)
			{
				depths[index] = depth;
				string line = lines[index];
				if (line.AsSpan().TrimStart().StartsWith("#"))
				{
					continue;
				}
				char quote = '\0';
				for (int i = 0; i < line.Length; ++i)
				{
					char c = line[i];
					if (quote != '\0')
					{
						if (c == '\\')
						{
							++i;
						}
						else if (c == quote)
						{
							quote = '\0';
						}
					}
					else if (c == '"' || (c == '\'' && (i == 0 || !Char.IsAsciiHexDigit(line[i - 1]))))
					{
						quote = c;
					}
					else if (c == '/' && i + 1 < line.Length && line[i + 1] == '/')
					{
						break;
					}
					else if (c == '{')
					{
						++depth;
					}
					else if (c == '}' && depth > 0)
					{
						--depth;
					}
				}
			}
			return depths;
		}

		/// <summary>
		/// Index of the line an include required before requiredBeforeLine is written after: the last #include above it whose #if blocks
		/// enclose it, else the last top-level #pragma once, else the line above. Never after a .generated.h or .gen.h include.
		/// </summary>
		internal static int GetRequiredIncludeAnchor(IReadOnlyList<string> lines, int requiredBeforeLine)
		{
			int useIndex = Math.Min(requiredBeforeLine, lines.Count + 1) - 1;
			List<int> blocks = [];
			int nextBlock = 0;
			List<(int Index, int[] Blocks)> includes = [];
			int lastPragmaOnce = -1;
			int generatedInclude = -1;
			int[] braceDepths = GetBraceDepths(lines);
			for (int index = 0; index < useIndex; ++index)
			{
				ReadOnlySpan<char> directive = lines[index].AsSpan().TrimStart();
				if (directive.Length == 0 || directive[0] != '#')
				{
					continue;
				}
				directive = directive.Slice(1).TrimStart();
				if (directive.StartsWith("include"))
				{
					if (generatedInclude == -1 && (directive.Contains(".generated.h", StringComparison.Ordinal) || directive.Contains(".gen.h", StringComparison.Ordinal)))
					{
						generatedInclude = index;
					}
					if (generatedInclude == -1 && braceDepths[index] == 0)
					{
						includes.Add((index, [.. blocks]));
					}
				}
				else if (directive.StartsWith("endif"))
				{
					if (blocks.Count > 0)
					{
						blocks.RemoveAt(blocks.Count - 1);
					}
				}
				else if (directive.StartsWith("if"))
				{
					blocks.Add(nextBlock++);
				}
				else if (directive.StartsWith("el"))
				{
					if (blocks.Count > 0)
					{
						blocks[^1] = nextBlock++;
					}
				}
				else if (blocks.Count == 0 && directive.StartsWith("pragma") && directive.Slice("pragma".Length).TrimStart().StartsWith("once"))
				{
					lastPragmaOnce = index;
				}
			}
			for (int include = includes.Count - 1; include >= 0; --include)
			{
				int[] includeBlocks = includes[include].Blocks;
				if (includeBlocks.Length <= blocks.Count && includeBlocks.SequenceEqual(blocks.Take(includeBlocks.Length)))
				{
					return includes[include].Index;
				}
			}
			int anchor = lastPragmaOnce != -1 ? lastPragmaOnce : useIndex - 1;
			return generatedInclude != -1 ? Math.Min(anchor, generatedInclude - 1) : anchor;
		}

		/// <summary>
		/// A conditional branch: the block it opens and its normalized #if, preceding #elif and own #elif/#else directives
		/// </summary>
		internal sealed record ConditionElement(int Block, string[] Directives);

		/// <summary>
		/// Where a conditional add is written: after line index Anchor, into Block when Opened is empty, else as a new group opening Opened
		/// </summary>
		internal sealed record ConditionalIncludePlacement(int Anchor, int Block, string Key, ConditionElement[] Chain, ConditionElement[] Opened);

		/// <summary>
		/// A branch holding #include lines above code: its block and the index of its last #include there.
		/// </summary>
		internal readonly record struct ConditionalIncludeBranch(int Block, int LastInclude);

		/// <summary>
		/// Anchor of a conditional add written as a new group where unconditional adds go, after the first include block.
		/// </summary>
		internal const int AfterIncludeBlockAnchor = Int32.MinValue;

		/// <summary>
		/// The directive at index with continuations joined, comments stripped and whitespace collapsed, or null for no directive
		/// </summary>
		internal static string? NormalizeDirective(IReadOnlyList<string> lines, int index)
		{
			StringBuilder joined = new();
			for (int line = index; line < lines.Count; ++line)
			{
				string text = lines[line].TrimEnd();
				bool continued = text.EndsWith('\\');
				joined.Append(continued ? text.AsSpan(0, text.Length - 1) : text).Append(' ');
				if (!continued)
				{
					break;
				}
			}

			StringBuilder result = new();
			bool space = false;
			for (int i = 0; i < joined.Length; ++i)
			{
				char c = joined[i];
				if (c == '/' && i + 1 < joined.Length && joined[i + 1] == '/')
				{
					break;
				}
				if (c == '/' && i + 1 < joined.Length && joined[i + 1] == '*')
				{
					int end = joined.ToString(i + 2, joined.Length - i - 2).IndexOf("*/", StringComparison.Ordinal);
					if (end == -1)
					{
						break;
					}
					i += end + 3;
					space = true;
					continue;
				}
				if (Char.IsWhiteSpace(c))
				{
					space = true;
					continue;
				}
				if (space && result.Length != 0 && !(result.Length == 1 && result[0] == '#'))
				{
					result.Append(' ');
				}
				space = false;
				result.Append(c);
			}
			return result.Length != 0 && result[0] == '#' ? result.ToString() : null;
		}

		/// <summary>
		/// The normalized directives selecting the branch the directive at index opens, or null when it opens none
		/// </summary>
		internal static string[]? GetBranchDirectives(IReadOnlyList<string> lines, int index)
		{
			string? own = NormalizeDirective(lines, index);
			if (own == null)
			{
				return null;
			}
			if (own.StartsWith("#if", StringComparison.Ordinal))
			{
				return [own];
			}
			if (!own.StartsWith("#el", StringComparison.Ordinal))
			{
				return null;
			}

			List<string> directives = [own];
			int depth = 0;
			for (int line = index - 1; line >= 0; --line)
			{
				ReadOnlySpan<char> span = lines[line].AsSpan().Trim();
				if (span.Length == 0 || span[0] != '#')
				{
					continue;
				}
				span = span.Slice(1).TrimStart();
				if (span.StartsWith("endif", StringComparison.Ordinal))
				{
					++depth;
				}
				else if (span.StartsWith("if", StringComparison.Ordinal))
				{
					if (depth == 0)
					{
						directives.Add(NormalizeDirective(lines, line)!);
						directives.Reverse();
						return [.. directives];
					}
					--depth;
				}
				else if (depth == 0 && span.StartsWith("elif", StringComparison.Ordinal))
				{
					directives.Add(NormalizeDirective(lines, line)!);
				}
			}
			return null;
		}

		/// <summary>
		/// The condition chain of conditionLines (1-based, outermost first) without the leading elements enclosing all code; null when a
		/// line opens no branch or is not nested in the one before it
		/// </summary>
		internal static ConditionElement[]? GetConditionChain(IReadOnlyList<string> lines, int[] conditionalBlocks, IReadOnlyList<int> parents, int codeBlock, IReadOnlyList<int> conditionLines)
		{
			List<ConditionElement> chain = [];
			int outer = 0;
			foreach (int conditionLine in conditionLines)
			{
				if (conditionLine < 1 || conditionLine > lines.Count)
				{
					return null;
				}
				string[]? directives = GetBranchDirectives(lines, conditionLine - 1);
				int block = conditionalBlocks[conditionLine - 1];
				if (directives == null || (block == outer && block != 0) || !IsSameOrNestedBlock(block, outer, parents))
				{
					return null;
				}
				outer = block;
				if (chain.Count != 0 || !IsSameOrNestedBlock(codeBlock, block, parents))
				{
					chain.Add(new ConditionElement(block, GetSelectingDirectives(directives)));
				}
			}
			return [.. chain];
		}

		/// <summary>
		/// The condition chain an add for uses under each of conditionChains goes into: their longest shared leading chain when it
		/// selects the same branches, else the chain of conditionLines
		/// </summary>
		internal static ConditionElement[]? GetAddConditionChain(IReadOnlyList<string> lines, int[] conditionalBlocks, IReadOnlyList<int> parents, int codeBlock, int[] conditionLines, int[][] conditionChains, out int lastConditionLine)
		{
			if (conditionChains.Length > 1)
			{
				int minLength = conditionChains.Min(c => c.Length);
				for (int length = minLength; length > 0; --length)
				{
					ConditionElement[]? shared = null;
					string? sharedKey = null;
					lastConditionLine = 0;
					foreach (int[] chainLines in conditionChains)
					{
						ConditionElement[]? chain = GetConditionChain(lines, conditionalBlocks, parents, codeBlock, chainLines[..length]);
						string? key = chain is { Length: > 0 } ? GetConditionChainKey(chain) : null;
						if (key == null || (sharedKey != null && key != sharedKey))
						{
							shared = null;
							break;
						}
						shared ??= chain;
						sharedKey = key;
						lastConditionLine = Math.Max(lastConditionLine, chainLines[length - 1]);
					}
					if (shared != null)
					{
						return shared;
					}
				}
			}
			lastConditionLine = conditionLines.Length != 0 ? conditionLines.Max() : 0;
			return conditionLines.Length != 0 ? GetConditionChain(lines, conditionalBlocks, parents, codeBlock, conditionLines) : null;
		}

		/// <summary>
		/// An #else of an #if group without #elif as the negated #if ("#else" of "#if !WITH_EDITOR" is "#if WITH_EDITOR"); other branches as they are
		/// </summary>
		internal static string[] GetSelectingDirectives(string[] directives)
		{
			if (directives.Length != 2 || directives[1] != "#else")
			{
				return directives;
			}
			string head = directives[0];
			if (head.StartsWith("#ifdef ", StringComparison.Ordinal))
			{
				return [$"#ifndef {head[7..]}"];
			}
			if (head.StartsWith("#ifndef ", StringComparison.Ordinal))
			{
				return [$"#ifdef {head[8..]}"];
			}
			if (!head.StartsWith("#if ", StringComparison.Ordinal))
			{
				return directives;
			}
			string condition = head[4..];
			if (condition.StartsWith('!') && IsSimpleCondition(condition[1..].TrimStart()))
			{
				return [$"#if {condition[1..].TrimStart()}"];
			}
			return [IsSimpleCondition(condition) ? $"#if !{condition}" : $"#if !({condition})"];
		}

		/// <summary>
		/// Whether a normalized #if condition is one name or one defined(name), which a leading ! negates as a whole.
		/// </summary>
		static bool IsSimpleCondition(string condition)
		{
			string name = condition.StartsWith("defined(", StringComparison.Ordinal) && condition.EndsWith(')') ? condition[8..^1].Trim() : condition;
			return name.Length != 0 && (Char.IsLetter(name[0]) || name[0] == '_') && name.All(c => Char.IsLetterOrDigit(c) || c == '_');
		}

		/// <summary>
		/// The text two condition chains share exactly when they select the same branches.
		/// </summary>
		internal static string GetConditionChainKey(IEnumerable<ConditionElement> chain)
		{
			return String.Join('\n', chain.SelectMany(element => element.Directives));
		}

		/// <summary>
		/// Whether a condition chain written after line index anchor reads the same macro state as at its last condition line: no
		/// #include, nor #define or #undef of its names, in between
		/// </summary>
		internal static bool IsConditionChainStableFrom(IReadOnlyList<string> lines, ConditionElement[] chain, int anchor, int lastConditionLine, bool includesKeepMacros = false)
		{
			HashSet<string> names = [];
			foreach (string directive in chain.SelectMany(element => element.Directives))
			{
				for (int start = 0; start < directive.Length; ++start)
				{
					if (Char.IsLetter(directive[start]) || directive[start] == '_')
					{
						int end = start + 1;
						while (end < directive.Length && (Char.IsLetterOrDigit(directive[end]) || directive[end] == '_'))
						{
							++end;
						}
						names.Add(directive[start..end]);
						start = end;
					}
				}
			}

			for (int index = Math.Max(anchor + 1, 0); index < lastConditionLine - 1 && index < lines.Count; ++index)
			{
				ReadOnlySpan<char> span = lines[index].AsSpan().TrimStart();
				if (span.Length == 0 || span[0] != '#')
				{
					continue;
				}
				span = span[1..].TrimStart();
				if (span.StartsWith("include", StringComparison.Ordinal))
				{
					if (includesKeepMacros)
					{
						continue;
					}
					return false;
				}
				int keyword = span.StartsWith("define", StringComparison.Ordinal) ? "define".Length : span.StartsWith("undef", StringComparison.Ordinal) ? "undef".Length : 0;
				if (keyword != 0)
				{
					ReadOnlySpan<char> name = span[keyword..].TrimStart();
					int length = 0;
					while (length < name.Length && (Char.IsLetterOrDigit(name[length]) || name[length] == '_'))
					{
						++length;
					}
					if (names.Contains(name[..length].ToString()))
					{
						return false;
					}
				}
			}
			return true;
		}

		/// <summary>
		/// The whole condition chain of a block the file opens, with its 1-based opening line; null for the top level or a block only an add opens
		/// </summary>
		internal static ConditionElement[]? GetBlockConditionChain(IReadOnlyList<string> lines, int[] conditionalBlocks, IReadOnlyList<int> parents, int block, out int openingLine)
		{
			openingLine = 0;
			if (block <= 0 || block >= parents.Count)
			{
				return null;
			}
			List<int> chainLines = [];
			for (int outer = block; outer != 0; outer = parents[outer])
			{
				int opening = Array.IndexOf(conditionalBlocks, outer) + 1;
				if (opening == 0)
				{
					return null;
				}
				chainLines.Insert(0, opening);
			}
			openingLine = chainLines[^1];
			return GetConditionChain(lines, conditionalBlocks, parents, 0, chainLines);
		}

		/// <summary>
		/// Whether an include in chain, opened at openingLine, is active wherever a use under useChain needs it: every conjunct of chain
		/// is one of useChain's, with no #define or #undef of its names in between
		/// </summary>
		internal static bool IsConditionImpliedByUse(IReadOnlyList<string> lines, ConditionElement[] chain, int openingLine, ConditionElement[] useChain, int lastConditionLine)
		{
			return chain.Length != 0 && useChain.Length != 0 && openingLine > 0 && openingLine < lastConditionLine
				&& GetConditionConjuncts(chain).IsSubsetOf(GetConditionConjuncts(useChain))
				&& IsConditionChainStableFrom(lines, chain, openingLine - 1, lastConditionLine, includesKeepMacros: true);
		}

		/// <summary>
		/// IsConditionImpliedByUse for each of the separate use chains conditionChains; an unconditional use's empty chain is never implied
		/// </summary>
		internal static bool IsConditionImpliedByEveryUse(IReadOnlyList<string> lines, int[] conditionalBlocks, IReadOnlyList<int> parents, ConditionElement[] chain, int openingLine, int[][] conditionChains)
		{
			return conditionChains.Length > 1 && conditionChains.All(chainLines => chainLines.Length != 0
				&& GetConditionChain(lines, conditionalBlocks, parents, 0, chainLines) is { } useChain
				&& IsConditionImpliedByUse(lines, chain, openingLine, useChain, chainLines.Max()));
		}

		/// <summary>
		/// The conjuncts a chain requires: each #if split at top-level &amp;&amp; unless it has a top-level ||, #ifdef/#ifndef X as
		/// (!)defined(X), and an #elif or #else branch as its whole directive list
		/// </summary>
		internal static HashSet<string> GetConditionConjuncts(IEnumerable<ConditionElement> chain)
		{
			HashSet<string> result = [];
			foreach (ConditionElement element in chain)
			{
				string? directive = element.Directives.Length == 1 ? element.Directives[0] : null;
				if (directive != null && directive.StartsWith("#if ", StringComparison.Ordinal))
				{
					string condition = directive[4..];
					List<int> ands = [];
					bool hasOr = false;
					int depth = 0;
					for (int index = 0; index + 1 < condition.Length; ++index)
					{
						char c = condition[index];
						depth += c == '(' ? 1 : c == ')' ? -1 : 0;
						if (depth == 0 && (c == '&' || c == '|') && condition[index + 1] == c)
						{
							hasOr |= c == '|';
							ands.Add(index);
							++index;
						}
					}
					int start = 0;
					foreach (int and in hasOr ? [] : ands)
					{
						result.Add(GetConditionConjunct(condition[start..and]));
						start = and + 2;
					}
					result.Add(GetConditionConjunct(condition[start..]));
				}
				else if (directive != null && directive.StartsWith("#ifdef ", StringComparison.Ordinal))
				{
					result.Add($"defined({directive[7..].Trim()})");
				}
				else if (directive != null && directive.StartsWith("#ifndef ", StringComparison.Ordinal))
				{
					result.Add($"!defined({directive[8..].Trim()})");
				}
				else
				{
					result.Add(String.Join('\n', element.Directives));
				}
			}
			return result;
		}

		static string GetConditionConjunct(string term)
		{
			string conjunct = String.Concat(term.Where(c => !Char.IsWhiteSpace(c)));
			while (conjunct.Length > 1 && conjunct[0] == '(' && conjunct[^1] == ')')
			{
				int depth = 0;
				int index = 0;
				for (; index < conjunct.Length - 1; ++index)
				{
					depth += conjunct[index] == '(' ? 1 : conjunct[index] == ')' ? -1 : 0;
					if (depth == 0)
					{
						break;
					}
				}
				if (index != conjunct.Length - 1)
				{
					break;
				}
				conjunct = conjunct[1..^1];
			}
			return conjunct;
		}

		/// <summary>
		/// Per condition chain key, the first branch with #include lines outside braces above includeBlockCodeLine, with its last one;
		/// .generated.h/.gen.h includes and blocks enclosing all code mark none
		/// </summary>
		internal static Dictionary<string, ConditionalIncludeBranch> GetConditionalIncludeBranches(IReadOnlyList<string> lines, int[] conditionalBlocks, IReadOnlyList<int> parents, int codeBlock, int includeBlockCodeLine)
		{
			Dictionary<string, ConditionalIncludeBranch> branches = [];
			int[] openingLines = new int[parents.Count];
			for (int index = conditionalBlocks.Length - 1; index >= 0; --index)
			{
				openingLines[conditionalBlocks[index]] = index + 1;
			}

			Dictionary<int, string?> keys = [];
			int[] braceDepths = GetBraceDepths(lines);
			for (int index = 0; index < lines.Count && index + 1 < includeBlockCodeLine; ++index)
			{
				ReadOnlySpan<char> span = lines[index].AsSpan().Trim();
				if (span.Length == 0 || span[0] != '#' || braceDepths[index] > 0)
				{
					continue;
				}
				span = span.Slice(1).TrimStart();
				if (!span.StartsWith("include", StringComparison.Ordinal))
				{
					continue;
				}
				span = span.Slice("include".Length).TrimStart();
				int block = conditionalBlocks[index];
				if (span.Length == 0 || (span[0] != '"' && span[0] != '<') || span.Contains(".generated.h", StringComparison.Ordinal) || span.Contains(".gen.h", StringComparison.Ordinal)
					|| IsSameOrNestedBlock(codeBlock, block, parents))
				{
					continue;
				}

				if (!keys.TryGetValue(block, out string? key))
				{
					List<int> chainLines = [];
					for (int outer = block; outer != 0; outer = parents[outer])
					{
						chainLines.Insert(0, openingLines[outer]);
					}
					ConditionElement[]? chain = GetConditionChain(lines, conditionalBlocks, parents, codeBlock, chainLines);
					keys[block] = key = chain is { Length: > 0 } ? GetConditionChainKey(chain) : null;
				}
				if (key != null && (!branches.TryGetValue(key, out ConditionalIncludeBranch branch) || branch.Block == block))
				{
					branches[key] = new ConditionalIncludeBranch(block, index);
				}
			}
			return branches;
		}

		/// <summary>
		/// Where a conditional add goes: after the last #include of the branch with the same chain, else as a new group after the first
		/// include block. One with a required line uses that branch only when its last #include is above the line, else a new group at its anchor.
		/// </summary>
		internal static ConditionalIncludePlacement GetConditionalIncludePlacement(IReadOnlyList<string> lines, int[] conditionalBlocks, IReadOnlyList<int> parents, ConditionElement[] chain, IReadOnlyDictionary<string, ConditionalIncludeBranch> branches, int requiredBeforeLine, int addedBlock)
		{
			string key = GetConditionChainKey(chain);
			if (branches.TryGetValue(key, out ConditionalIncludeBranch branch) && (requiredBeforeLine <= 0 || branch.LastInclude + 1 < requiredBeforeLine))
			{
				return new ConditionalIncludePlacement(branch.LastInclude, branch.Block, key, chain, []);
			}
			if (requiredBeforeLine <= 0)
			{
				return new ConditionalIncludePlacement(AfterIncludeBlockAnchor, addedBlock, key, chain, chain);
			}
			return GetAnchoredConditionalIncludePlacement(conditionalBlocks, parents, chain, key, GetRequiredIncludeAnchor(lines, requiredBeforeLine));
		}

		/// <summary>
		/// A conditional add written after old line index anchor, opening the elements of its chain that do not already enclose the anchor.
		/// </summary>
		internal static ConditionalIncludePlacement GetAnchoredConditionalIncludePlacement(int[] conditionalBlocks, IReadOnlyList<int> parents, ConditionElement[] chain, string key, int anchor)
		{
			int anchorBlock = anchor >= 0 && anchor < conditionalBlocks.Length ? conditionalBlocks[anchor] : 0;
			int opened = 0;
			while (opened < chain.Length && IsSameOrNestedBlock(anchorBlock, chain[opened].Block, parents))
			{
				++opened;
			}
			return new ConditionalIncludePlacement(anchor, anchorBlock, key, chain, chain[opened..]);
		}

		/// <summary>
		/// The lines conditional adds write after each anchor: the adds into existing branches, then per chain one group of directives, includes and #endifs
		/// </summary>
		internal static Dictionary<int, List<string>> GetConditionalIncludeLines(IEnumerable<(string Line, ConditionalIncludePlacement Placement)> adds)
		{
			Dictionary<int, List<string>> result = [];
			foreach (IGrouping<int, (string Line, ConditionalIncludePlacement Placement)> anchored in adds.GroupBy(add => add.Placement.Anchor))
			{
				List<string> lines = [];
				foreach (IGrouping<string, (string Line, ConditionalIncludePlacement Placement)> group in anchored.GroupBy(add => add.Placement.Opened.Length == 0 ? "" : add.Placement.Key).OrderBy(group => group.Key, StringComparer.Ordinal))
				{
					ConditionElement[] opened = group.First().Placement.Opened;
					if (opened.Length != 0)
					{
						lines.Add("");
						lines.AddRange(opened.SelectMany(element => element.Directives));
					}
					lines.AddRange(group.Select(add => add.Line).Distinct().Order(StringComparer.Ordinal));
					lines.AddRange(Enumerable.Repeat("#endif", opened.Length));
				}
				result[anchored.Key] = lines;
			}
			return result;
		}

		/// <summary>
		/// Inserts the forward declarations after an existing forward declaration, else as their own block after the last include before code
		/// </summary>
		internal static void InsertForwardDeclarations(List<string> newLines, int lastSeenIncludeBeforeCode, int firstForwardDeclareLineIndex, IEnumerable<string> forwardDeclarationsToAdd)
		{
			int insertPos;
			if (firstForwardDeclareLineIndex == -1)
			{
				insertPos = lastSeenIncludeBeforeCode + 1;
				if (insertPos >= newLines.Count || !String.IsNullOrEmpty(newLines[insertPos]))
				{
					newLines.Insert(insertPos, "");
				}
				newLines.Insert(insertPos + 1, "");
			}
			else
			{
				insertPos = firstForwardDeclareLineIndex;
			}
			newLines.InsertRange(insertPos + 1, forwardDeclarationsToAdd);
		}

		/// <summary>
		/// True if the seen closure of a kept include reaches the include target or supplies the forward declaration target. Unplaced
		/// includes (after code or in a conditional) supply no forward declaration.
		/// </summary>
		internal static bool IsSuppliedByKeptInclude(IWYUInfo info, string target, bool forwardDeclaration, IReadOnlySet<string>? unplaced = null)
		{
			foreach (IWYUIncludeEntry include in info.Includes)
			{
				if (unplaced != null && unplaced.Contains(include.Full))
				{
					continue;
				}
				if (SeenClosureOf(include, forwardDeclaration)?.Contains(target) == true)
				{
					return true;
				}
			}
			return false;
		}

		/// <summary>
		/// The seen includes or forward declarations a kept include supplies: its record's seen closure, else its include graph closure
		/// </summary>
		internal static HashSet<string>? SeenClosureOf(IWYUIncludeEntry include, bool forwardDeclaration)
		{
			if (include.Resolved != null)
			{
				return forwardDeclaration ? include.Resolved.SeenTransitiveForwardDeclarations : include.Resolved.SeenTransitiveIncludes;
			}
			return forwardDeclaration ? include.UnrecordedSeenClosure?.ForwardDeclarations : include.UnrecordedSeenClosure?.Includes;
		}

		/// <summary>
		/// The needs in decision order: a need whose closure supplies another comes first, so the result never depends on record order
		/// </summary>
		internal static List<IWYUIncludeEntry> ExcusersFirst(List<IWYUIncludeEntry> needs)
		{
			return [.. needs.OrderByDescending(need => SeenClosureOf(need, false)?.Count ?? 0)];
		}

		/// <summary>
		/// The unplaced includes that cannot supply a forward declaration used under useChains: a spelled one above the code in a branch whose
		/// condition holds for every use does
		/// </summary>
		internal static IReadOnlySet<string> GetUnplacedForForward(IReadOnlyList<string> lines, int[] conditionalBlocks, IReadOnlyList<int> parents, IReadOnlyDictionary<string, int> spelledLines, int firstCodeLine, IReadOnlySet<string> unplaced, int[][]? useChains)
		{
			if (useChains is not { Length: > 0 } || useChains.Any(chainLines => chainLines.Length == 0))
			{
				return unplaced;
			}
			HashSet<string>? result = null;
			foreach (string full in unplaced)
			{
				if (!spelledLines.TryGetValue(full, out int line) || line >= firstCodeLine
					|| GetBlockConditionChain(lines, conditionalBlocks, parents, conditionalBlocks[line - 1], out int openingLine) is not { } chain)
				{
					continue;
				}
				if (useChains.All(chainLines => GetConditionChain(lines, conditionalBlocks, parents, 0, chainLines) is { } useChain
					&& IsConditionImpliedByUse(lines, chain, openingLine, useChain, chainLines.Max())))
				{
					(result ??= [.. unplaced]).Remove(full);
				}
			}
			return (IReadOnlySet<string>?)result ?? unplaced;
		}

		/// <summary>
		/// True if a kept include of the file is, or reaches in its seen closure, a file that declares the forward declaration's entity before the use.
		/// </summary>
		internal static bool IsProvidedByKeptInclude(IWYUInfo info, IWYUForwardEntry forwardDeclaration, IReadOnlySet<string>? unplaced = null)
		{
			if (forwardDeclaration.Providers == null)
			{
				return false;
			}
			foreach (string provider in forwardDeclaration.Providers)
			{
				if (info.Includes.Exists(include => include.Full == provider && (unplaced == null || !unplaced.Contains(include.Full))) || IsSuppliedByKeptInclude(info, provider, false, unplaced))
				{
					return true;
				}
			}
			return false;
		}

		/// <summary>
		/// Keeps the first seen include that is or reaches, after this pass's removals, a file declaring the forward declaration's entity; false if none
		/// </summary>
		internal static bool KeepSeenProvider(IWYUInfo info, IWYUForwardEntry forwardDeclaration, SortedSet<string> cleanedupIncludes, Dictionary<string, string> cleanedupIncludePaths, IReadOnlySet<string>? unplaced = null)
		{
			if (forwardDeclaration.Providers == null)
			{
				return false;
			}
			foreach (string provider in forwardDeclaration.Providers)
			{
				IWYUIncludeEntry? seen = info.IncludesSeenInFile.Find(entry => entry.Full == provider && (unplaced == null || !unplaced.Contains(entry.Full)));
				if (seen != null)
				{
					string quotedPrintable = seen.System ? $"<{seen.Printable}>" : $"\"{seen.Printable}\"";
					cleanedupIncludes.Add(quotedPrintable);
					cleanedupIncludePaths.TryAdd(quotedPrintable, seen.Full);
					return true;
				}
				if (KeepSeenCarrier(info, provider, false, cleanedupIncludes, cleanedupIncludePaths, unplaced))
				{
					return true;
				}
			}
			return false;
		}

		/// <summary>
		/// Keeps the first seen include whose closure, after this pass's removals, reaches the include target or supplies the forward declaration; false if none
		/// </summary>
		internal static bool KeepSeenCarrier(IWYUInfo info, string target, bool forwardDeclaration, SortedSet<string> cleanedupIncludes, Dictionary<string, string> cleanedupIncludePaths, IReadOnlySet<string>? unplaced = null)
		{
			HashSet<object> visited = [info];
			foreach (IWYUIncludeEntry seen in info.IncludesSeenInFile)
			{
				if (unplaced != null && unplaced.Contains(seen.Full))
				{
					continue;
				}
				if ((seen.Resolved != null && CarriesThroughSeen(seen.Resolved, target, forwardDeclaration, visited)) ||
					(seen.UnrecordedIncludes != null && CarriesThroughUnrecorded(seen.UnrecordedIncludes, target, forwardDeclaration, visited)))
				{
					string quotedPrintable = seen.System ? $"<{seen.Printable}>" : $"\"{seen.Printable}\"";
					cleanedupIncludes.Add(quotedPrintable);
					cleanedupIncludePaths.TryAdd(quotedPrintable, seen.Full);
					return true;
				}
			}
			return false;
		}

		/// <summary>
		/// A kept ThirdParty/toolchain include the file does not spell keeps the seen include it arrives through. One arriving through a
		/// header without a .wio is added once such a header is no longer reached.
		/// </summary>
		internal static void KeepUnspelledExternalInclude(IWYUInfo info, IWYUIncludeEntry external, SortedSet<string> cleanedupIncludes, Dictionary<string, string> cleanedupIncludePaths)
		{
			if (IsSuppliedByKeptInclude(info, external.Full, false) || KeepSeenCarrier(info, external.Full, false, cleanedupIncludes, cleanedupIncludePaths))
			{
				return;
			}

			HashSet<string> before = [];
			CollectHeadersWithoutWio(info.IncludesSeenInFile, false, before, [info]);
			HashSet<string> after = [];
			HashSet<IWYUInfo> visited = [info];
			CollectHeadersWithoutWio(info.Includes, true, after, visited);
			CollectHeadersWithoutWio(info.IncludesSeenInFile.FindAll(seen => cleanedupIncludePaths.ContainsValue(seen.Full)), true, after, visited);
			if (before.IsSubsetOf(after))
			{
				return;
			}

			string quotedPrintable = external.System ? $"<{external.Printable}>" : $"\"{external.Printable}\"";
			cleanedupIncludes.Add(quotedPrintable);
			cleanedupIncludePaths.TryAdd(quotedPrintable, external.Full);
		}

		private static void CollectHeadersWithoutWio(List<IWYUIncludeEntry> includes, bool afterPass, HashSet<string> headers, HashSet<IWYUInfo> visited)
		{
			foreach (IWYUIncludeEntry include in includes)
			{
				if (include.Resolved == null)
				{
					headers.Add(include.Full);
				}
				else if (visited.Add(include.Resolved))
				{
					IWYUInfo included = include.Resolved;
					List<IWYUIncludeEntry> next = afterPass && included.RewrittenThisPass ? [.. included.IncludesSeenInFile.Where(entry => included.RecommendedIncludePaths.Contains(entry.Full)), .. included.Includes] : included.IncludesSeenInFile;
					CollectHeadersWithoutWio(next, afterPass, headers, visited);
				}
			}
		}

		private static bool CarriesThroughSeen(IWYUInfo info, string target, bool forwardDeclaration, HashSet<object> visited)
		{
			if (!visited.Add(info))
			{
				return false;
			}
			if (forwardDeclaration && info.ForwardDeclarations.Exists(entry => (entry.Present || info.RewrittenThisPass) && entry.Printable == target))
			{
				return true;
			}
			IEnumerable<IWYUIncludeEntry> walked = info.RewrittenThisPass ? info.IncludesSeenInFile.Concat(info.Includes) : info.IncludesSeenInFile;
			foreach (IWYUIncludeEntry include in walked)
			{
				if (info.RewrittenThisPass && !info.RecommendedIncludePaths.Contains(include.Full))
				{
					continue;
				}
				if ((!forwardDeclaration && include.Full == target) || (include.Resolved != null && CarriesThroughSeen(include.Resolved, target, forwardDeclaration, visited)) ||
					(include.UnrecordedIncludes != null && CarriesThroughUnrecorded(include.UnrecordedIncludes, target, forwardDeclaration, visited)))
				{
					return true;
				}
			}
			return false;
		}

		private static bool CarriesThroughUnrecorded(List<IWYUIncludeEntry> includes, string target, bool forwardDeclaration, HashSet<object> visited)
		{
			if (!visited.Add(includes))
			{
				return false;
			}
			foreach (IWYUIncludeEntry include in includes)
			{
				if ((!forwardDeclaration && include.Full == target) || (include.Resolved != null && CarriesThroughSeen(include.Resolved, target, forwardDeclaration, visited)) ||
					(include.UnrecordedIncludes != null && CarriesThroughUnrecorded(include.UnrecordedIncludes, target, forwardDeclaration, visited)))
				{
					return true;
				}
			}
			return false;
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
