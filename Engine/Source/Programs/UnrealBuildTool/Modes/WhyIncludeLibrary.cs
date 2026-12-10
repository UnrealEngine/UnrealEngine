// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Reflection;
using System.Runtime.Loader;

namespace UnrealBuildTool
{
	/// <summary>
	/// WhyInclude.Ubt.dll reads .wio records, writes the target's WhyInclude.json for WhyIncludeService and notifies a running service.
	/// It ships in Engine/Extras/WhyInclude and is loaded by IWYU mode, its entry points bound by name; only BCL types cross.
	/// </summary>
	static class WhyIncludeLibrary
	{
		/// <summary>
		/// Name of the dll in Engine/Extras/WhyInclude
		/// </summary>
		public const string FileName = "WhyInclude.Ubt.dll";

		/// <summary>
		/// Version of the dll's API the delegates below match; the dll states its own as WhyInclude.Ubt.UbtEntry.ApiVersion.
		/// 2: ReadWio's OnFile states whether the file is a monolithic header (.wio schema revision 56)
		/// 3: WriteManifest's modules carry UnrecordedSources
		/// Entry points the dll may lack are bound when present, without a version bump; without one, the facts it reads stay empty or 0.
		/// </summary>
		public const int ApiVersion = 3;

		const string EntryTypeName = "WhyInclude.Ubt.UbtEntry";

		/// <summary>
		/// A file of a .wio record, with the number of includes, forward declarations, seen and missing includes that follow it, and whether
		/// it is a monolithic header
		/// </summary>
		public readonly record struct WioFile(string File, int IncludeCount, int ForwardCount, int SeenCount, int MissingCount, bool MonolithicHeader);

		/// <summary>
		/// An include of the last WioFile: List is 0 for its includes and 1 for its seen includes. RequiredBeforeLine, ConditionLines and
		/// ConditionChains are as in IWYUIncludeEntry; Line is its own #include's line, 0 when not stated. CoverageProviders are the exact
		/// providers whose demands the include covers (full paths, sorted, unique; empty when it covers none, null from a dll without them);
		/// PolicyKept states that a keep rule (a direct .inl, a pragma keep, a project policy) keeps it whatever it covers.
		/// </summary>
		public readonly record struct WioInclude(int List, string FullPath, string Printable, bool Angled, bool InsideDeclaration, int RequiredBeforeLine = 0, int[]? ConditionLines = null, int Line = 0, int[][]? ConditionChains = null, string[]? CoverageProviders = null, bool PolicyKept = false);

		/// <summary>
		/// A full dependency of the last WioFile's own text: the header, its spelling, its placement facts as in WioInclude, the facades,
		/// the needs that export it and the needs it must precede. AfterLine is the last line of the file's own text that the header's text
		/// reads, so its include stays below it; 0 when there is no such bound.
		/// </summary>
		public readonly record struct WioNeed(string FullPath, string Printable, bool Angled, int RequiredBeforeLine, int[] ConditionLines, string[] Facades, int[][]? ConditionChains = null, string[]? Before = null, int AfterLine = 0);

		/// <summary>
		/// A forward declaration of the last WioFile. Providers are the translation unit's files declaring the entity before the use;
		/// ConditionChains and UseLine are as in IWYUForwardEntry.
		/// </summary>
		public readonly record struct WioForward(string Printable, bool Present, string[] Providers, int[][]? ConditionChains = null, int UseLine = 0);

		/// <summary>
		/// An identifier the text of the last WioInclude or of a file it enters spelled while it was not a macro when the unit first parsed it, with
		/// the file of the unit whose text bounds that state, "" when none: one that #defines it later, or with Undefiner one whose #undef ended its
		/// definition before. SpelledBy is the sorted files of that closure, the include itself included, whose own text spelled it; null from a dll
		/// or .wio without it.
		/// </summary>
		public readonly record struct WioEntryUndefined(string Name, string Definer, bool Undefiner, string[]? SpelledBy = null);

		/// <summary>
		/// A manifest FindReusableManifest found: its path, length, last write ticks, module count and unresolved unit count
		/// </summary>
		public record ReusableManifest(string Manifest, long Length, long LastWriteTicks, int Modules, int Unresolved);

		/// <summary>
		/// The target a manifest describes
		/// </summary>
		public record ManifestTarget(string Target, string TargetType, string Platform, string Configuration, string Architecture, int WioFormat, string RootDirectory, string EngineDirectory, string? Project, bool Monolithic, bool MergeModules);

		/// <summary>
		/// A binary of the target and the modules linked into it
		/// </summary>
		public record ManifestBinary(string File, string Type, bool AllowExports, string[] Modules);

		/// <summary>
		/// A module of the target. UnrecordedSources are the sources a normal build compiles that IWYU mode does not, so no .wio records them.
		/// Directories are every directory UBT folds into the module, its own Directory first; VniGeneratedCodeDirectory is where VNI writes
		/// the module's Verse glue, null for a module without Verse.
		/// </summary>
		public record ManifestModule(string Name, string Type, string? HostType, string? Plugin, string Directory, string IntermediateDirectory, string[] ApiMacros, string? GeneratedCodeDirectory, string? Binary, bool CPlusPlus, string[][] Dependencies, string[] CircularlyReferenced, string[] UnrecordedSources,
			string[] Directories, string? VniGeneratedCodeDirectory);

		/// <summary>
		/// A module's precompiled header decisions in a normal build: PCH usage, private and shared PCH headers, the shared PCH it uses and
		/// its variant suffix, and the dependency files of both PCHs. Null when there is none.
		/// </summary>
		public record ManifestPch(string Module, string? PchUsage, string? PrivatePCH, string? SharedPCH, string? UsesSharedPCH, string? PchVariant,
			string? PrivatePCHDependencies, string? SharedPCHDependencies, string? PchDependenciesConfiguration);

		/// <summary>
		/// A compile unit: its .wio, its source file if known, and whether it is a header check
		/// </summary>
		public record Unit(string Wio, string? Source, bool HeaderCheck);

		// The dll's entry points. Only BCL types cross, so records travel as tuples and the ReadWio callbacks as positional arguments.
		delegate void ReadWioEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool> onInclude, Action<string> onReason, Action<string, bool> onForward, Action<string> onMissing);
		delegate void ReadWioWithoutReasonsEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool> onInclude, Action<string, bool> onForward, Action<string> onMissing);
		delegate void ReadWioWithRequiredBeforeLinesEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int> onInclude, Action<string> onReason, Action<string, bool> onForward, Action<string> onMissing);
		delegate void ReadWioWithoutReasonsWithRequiredBeforeLinesEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int> onInclude, Action<string, bool> onForward, Action<string> onMissing);
		delegate void ReadWioWithProvidersAndEdgesEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int> onInclude, Action<string> onReason, Action<string, bool, string[]> onForward, Action<string> onMissing, Action<string, string> onEdge);
		delegate void ReadWioWithoutReasonsWithProvidersAndEdgesEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int> onInclude, Action<string, bool, string[]> onForward, Action<string> onMissing, Action<string, string> onEdge);
		delegate void ReadWioWithConditionLinesEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[]> onInclude, Action<string> onReason, Action<string, bool, string[]> onForward, Action<string> onMissing, Action<string, string> onEdge);
		delegate void ReadWioWithoutReasonsWithConditionLinesEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[]> onInclude, Action<string, bool, string[]> onForward, Action<string> onMissing, Action<string, string> onEdge);
		delegate void ReadWioWithNeedsEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[], int> onInclude, Action<string> onReason, Action<string, bool, string[]> onForward, Action<string> onMissing, Action<string, string, bool, int, int[], string[]> onNeed, Action<string, string> onEdge);
		delegate void ReadWioWithNeedRowsEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[][], int> onInclude, Action<string> onReason, Action<string, bool, string[]> onForward, Action<string> onMissing, Action<string, string, bool, int, int[][], string[], string[]> onNeed, Action<string, string> onEdge);
		delegate void ReadWioWithoutReasonsWithNeedRowsEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[][], int> onInclude, Action<string, bool, string[]> onForward, Action<string> onMissing, Action<string, string, bool, int, int[][], string[], string[]> onNeed, Action<string, string> onEdge);
		delegate void ReadWioWithForwardRowsEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[][], int> onInclude, Action<string> onReason, Action<string, bool, string[], int[][]> onForward, Action<string> onMissing, Action<string, string, bool, int, int[][], string[], string[]> onNeed, Action<string, string> onEdge);
		delegate void ReadWioWithoutReasonsWithForwardRowsEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[][], int> onInclude, Action<string, bool, string[], int[][]> onForward, Action<string> onMissing, Action<string, string, bool, int, int[][], string[], string[]> onNeed, Action<string, string> onEdge);
		delegate void ReadWioWithEntryUndefinedSpellingsEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[][], int> onInclude, Action<string> onReason, Action<string, bool, string[], int[][]> onForward, Action<string> onMissing, Action<string, string, bool, int, int[][], string[], string[]> onNeed, Action<string, string> onEdge, Action<string, string, bool> onEntryUndefined);
		delegate void ReadWioWithoutReasonsWithEntryUndefinedSpellingsEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[][], int> onInclude, Action<string, bool, string[], int[][]> onForward, Action<string> onMissing, Action<string, string, bool, int, int[][], string[], string[]> onNeed, Action<string, string> onEdge, Action<string, string, bool> onEntryUndefined);
		delegate void ReadWioWithForwardUseLinesEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[][], int> onInclude, Action<string> onReason, Action<string, bool, string[], int[][], int> onForward, Action<string> onMissing, Action<string, string, bool, int, int[][], string[], string[]> onNeed, Action<string, string> onEdge, Action<string, string, bool> onEntryUndefined);
		delegate void ReadWioWithoutReasonsWithForwardUseLinesEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[][], int> onInclude, Action<string, bool, string[], int[][], int> onForward, Action<string> onMissing, Action<string, string, bool, int, int[][], string[], string[]> onNeed, Action<string, string> onEdge, Action<string, string, bool> onEntryUndefined);
		delegate void ReadWioWithNeedAfterLinesEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[][], int> onInclude, Action<string> onReason, Action<string, bool, string[], int[][], int> onForward, Action<string> onMissing, Action<string, string, bool, int, int[][], string[], string[], int> onNeed, Action<string, string> onEdge, Action<string, string, bool> onEntryUndefined);
		delegate void ReadWioWithoutReasonsWithNeedAfterLinesEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[][], int> onInclude, Action<string, bool, string[], int[][], int> onForward, Action<string> onMissing, Action<string, string, bool, int, int[][], string[], string[], int> onNeed, Action<string, string> onEdge, Action<string, string, bool> onEntryUndefined);
		delegate void ReadWioWithSpelledByEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[][], int> onInclude, Action<string> onReason, Action<string, bool, string[], int[][], int> onForward, Action<string> onMissing, Action<string, string, bool, int, int[][], string[], string[], int> onNeed, Action<string, string> onEdge, Action<string, string, bool, string[]> onEntryUndefined);
		delegate void ReadWioWithoutReasonsWithSpelledByEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[][], int> onInclude, Action<string, bool, string[], int[][], int> onForward, Action<string> onMissing, Action<string, string, bool, int, int[][], string[], string[], int> onNeed, Action<string, string> onEdge, Action<string, string, bool, string[]> onEntryUndefined);
		delegate void ReadWioWithRequiredBeforeByEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[][], int> onInclude, Action<string> onReason, Action<string, bool, string[], int[][], int> onForward, Action<string> onMissing, Action<string, string, bool, int, int[][], string[], string[], int> onNeed, Action<string, string> onEdge, Action<string, string, bool, string[]> onEntryUndefined, Action<string, int> onRequiredBeforeBy);
		delegate void ReadWioWithoutReasonsWithRequiredBeforeByEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[][], int> onInclude, Action<string, bool, string[], int[][], int> onForward, Action<string> onMissing, Action<string, string, bool, int, int[][], string[], string[], int> onNeed, Action<string, string> onEdge, Action<string, string, bool, string[]> onEntryUndefined, Action<string, int> onRequiredBeforeBy);
		delegate void ReadWioWithIncludeCoverageEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[][], int, string[], bool> onInclude, Action<string> onReason, Action<string, bool, string[], int[][], int> onForward, Action<string> onMissing, Action<string, string, bool, int, int[][], string[], string[], int> onNeed, Action<string, string> onEdge, Action<string, string, bool, string[]> onEntryUndefined, Action<string, int>? onRequiredBeforeBy);
		delegate void ReadWioWithoutReasonsWithIncludeCoverageEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[][], int, string[], bool> onInclude, Action<string, bool, string[], int[][], int> onForward, Action<string> onMissing, Action<string, string, bool, int, int[][], string[], string[], int> onNeed, Action<string, string> onEdge, Action<string, string, bool, string[]> onEntryUndefined, Action<string, int>? onRequiredBeforeBy);
		delegate void ReadWioWithoutReasonsWithNeedsEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool, int, int[], int> onInclude, Action<string, bool, string[]> onForward, Action<string> onMissing, Action<string, string, bool, int, int[], string[]> onNeed, Action<string, string> onEdge);
		delegate Task<double?> NotifyAsyncEntry(string manifest, string[] changedWio, bool manifestChanged, double timeoutSeconds, Action<int, string> log);
		delegate (string Manifest, long Length, long LastWriteTicks, int Modules, int Unresolved)? FindReusableManifestEntry(string directory, string keyHeader);
		delegate bool IsManifestUnchangedEntry((string Manifest, long Length, long LastWriteTicks, int Modules, int Unresolved) found, int unitCount, Action<int, string> log);
		delegate bool WriteManifestEntry(string manifest, string keyHeader,
			(string Target, string TargetType, string Platform, string Configuration, string Architecture, int WioFormat, string RootDirectory, string EngineDirectory, string? Project, bool bMonolithic, bool bMergeModules) target,
			(string File, string Type, bool bAllowExports, string[] Modules)[] binaries,
			(string Name, string Type, string? HostType, string? Plugin, string Directory, string IntermediateDirectory, string[] ApiMacros, string? GeneratedCodeDirectory, string? Binary, bool bCPlusPlus, string[][] Dependencies, string[] CircularlyReferenced, string[] UnrecordedSources)[] modules,
			(string Wio, string? Source, bool bHeaderCheck)[] units,
			Action<int, string> log);
		delegate bool WriteManifestWithPchEntry(string manifest, string keyHeader,
			(string Target, string TargetType, string Platform, string Configuration, string Architecture, int WioFormat, string RootDirectory, string EngineDirectory, string? Project, bool bMonolithic, bool bMergeModules) target,
			(string File, string Type, bool bAllowExports, string[] Modules)[] binaries,
			(string Name, string Type, string? HostType, string? Plugin, string Directory, string IntermediateDirectory, string[] ApiMacros, string? GeneratedCodeDirectory, string? Binary, bool bCPlusPlus, string[][] Dependencies, string[] CircularlyReferenced, string[] UnrecordedSources)[] modules,
			(string Wio, string? Source, bool bHeaderCheck)[] units,
			(string Module, string? PCHUsage, string? PrivatePCH, string? SharedPCH, string? UsesSharedPCH, string? PCHVariant)[] pch,
			Action<int, string> log);
		delegate bool WriteManifestWithPchDependenciesEntry(string manifest, string keyHeader,
			(string Target, string TargetType, string Platform, string Configuration, string Architecture, int WioFormat, string RootDirectory, string EngineDirectory, string? Project, bool bMonolithic, bool bMergeModules) target,
			(string File, string Type, bool bAllowExports, string[] Modules)[] binaries,
			(string Name, string Type, string? HostType, string? Plugin, string Directory, string IntermediateDirectory, string[] ApiMacros, string? GeneratedCodeDirectory, string? Binary, bool bCPlusPlus, string[][] Dependencies, string[] CircularlyReferenced, string[] UnrecordedSources)[] modules,
			(string Wio, string? Source, bool bHeaderCheck)[] units,
			(string Module, string? PCHUsage, string? PrivatePCH, string? SharedPCH, string? UsesSharedPCH, string? PCHVariant, string? PrivatePCHDependencies, string? SharedPCHDependencies, string? PCHDependenciesConfiguration)[] pch,
			Action<int, string> log);
		delegate bool WriteManifestWithModuleDirectoriesEntry(string manifest, string keyHeader,
			(string Target, string TargetType, string Platform, string Configuration, string Architecture, int WioFormat, string RootDirectory, string EngineDirectory, string? Project, bool bMonolithic, bool bMergeModules) target,
			(string File, string Type, bool bAllowExports, string[] Modules)[] binaries,
			(string Name, string Type, string? HostType, string? Plugin, string Directory, string IntermediateDirectory, string[] ApiMacros, string? GeneratedCodeDirectory, string? Binary, bool bCPlusPlus, string[][] Dependencies, string[] CircularlyReferenced, string[] UnrecordedSources)[] modules,
			(string Wio, string? Source, bool bHeaderCheck)[] units,
			(string Module, string? PCHUsage, string? PrivatePCH, string? SharedPCH, string? UsesSharedPCH, string? PCHVariant, string? PrivatePCHDependencies, string? SharedPCHDependencies, string? PCHDependenciesConfiguration)[]? pch,
			(string Module, string? VniGeneratedCodeDirectory, string[] Directories)[] moduleDirectories,
			Action<int, string> log);
		delegate int[] OrderByDurationEntry(string historyFile, string?[] actionKeys, Action<int, string> log);
		delegate void RecordDurationsEntry(string historyFile, (string Key, double Milliseconds, string? ExecutingHost, bool bSucceeded)[] rows, Action<int, string> log);
		delegate void SetVfsRootsEntry(string[] vfs, string[] local);
		delegate void SetManifestWorkingDirectoryEntry(string? workingDirectory);

		static ReadWioEntry s_boundReadWio = null!;
		static ReadWioWithoutReasonsEntry? s_boundReadWioWithoutReasons;
		static ReadWioWithRequiredBeforeLinesEntry? s_boundReadWioWithRequiredBeforeLines;
		static ReadWioWithoutReasonsWithRequiredBeforeLinesEntry? s_boundReadWioWithoutReasonsWithRequiredBeforeLines;
		static ReadWioWithProvidersAndEdgesEntry? s_boundReadWioWithProvidersAndEdges;
		static ReadWioWithoutReasonsWithProvidersAndEdgesEntry? s_boundReadWioWithoutReasonsWithProvidersAndEdges;
		static ReadWioWithConditionLinesEntry? s_boundReadWioWithConditionLines;
		static ReadWioWithoutReasonsWithConditionLinesEntry? s_boundReadWioWithoutReasonsWithConditionLines;
		static ReadWioWithNeedsEntry? s_boundReadWioWithNeeds;
		static ReadWioWithoutReasonsWithNeedsEntry? s_boundReadWioWithoutReasonsWithNeeds;
		static ReadWioWithNeedRowsEntry? s_boundReadWioWithNeedRows;
		static ReadWioWithoutReasonsWithNeedRowsEntry? s_boundReadWioWithoutReasonsWithNeedRows;
		static ReadWioWithForwardRowsEntry? s_boundReadWioWithForwardRows;
		static ReadWioWithoutReasonsWithForwardRowsEntry? s_boundReadWioWithoutReasonsWithForwardRows;
		static ReadWioWithEntryUndefinedSpellingsEntry? s_boundReadWioWithEntryUndefinedSpellings;
		static ReadWioWithoutReasonsWithEntryUndefinedSpellingsEntry? s_boundReadWioWithoutReasonsWithEntryUndefinedSpellings;
		static ReadWioWithForwardUseLinesEntry? s_boundReadWioWithForwardUseLines;
		static ReadWioWithoutReasonsWithForwardUseLinesEntry? s_boundReadWioWithoutReasonsWithForwardUseLines;
		static ReadWioWithNeedAfterLinesEntry? s_boundReadWioWithNeedAfterLines;
		static ReadWioWithoutReasonsWithNeedAfterLinesEntry? s_boundReadWioWithoutReasonsWithNeedAfterLines;
		static ReadWioWithSpelledByEntry? s_boundReadWioWithSpelledBy;
		static ReadWioWithoutReasonsWithSpelledByEntry? s_boundReadWioWithoutReasonsWithSpelledBy;
		static ReadWioWithRequiredBeforeByEntry? s_boundReadWioWithRequiredBeforeBy;
		static ReadWioWithoutReasonsWithRequiredBeforeByEntry? s_boundReadWioWithoutReasonsWithRequiredBeforeBy;
		static ReadWioWithIncludeCoverageEntry? s_boundReadWioWithIncludeCoverage;
		static ReadWioWithoutReasonsWithIncludeCoverageEntry? s_boundReadWioWithoutReasonsWithIncludeCoverage;
		static NotifyAsyncEntry s_boundNotifyAsync = null!;
		static FindReusableManifestEntry s_boundFindReusableManifest = null!;
		static IsManifestUnchangedEntry s_boundIsManifestUnchanged = null!;
		static WriteManifestEntry s_boundWriteManifest = null!;
		static WriteManifestWithPchEntry? s_boundWriteManifestWithPch;
		static WriteManifestWithPchDependenciesEntry? s_boundWriteManifestWithPchDependencies;
		static WriteManifestWithModuleDirectoriesEntry? s_boundWriteManifestWithModuleDirectories;
		static OrderByDurationEntry? s_boundOrderByDuration;
		static RecordDurationsEntry? s_boundRecordDurations;
		static SetVfsRootsEntry? s_boundSetVfsRoots;
		static SetManifestWorkingDirectoryEntry? s_boundSetManifestWorkingDirectory;

		/// <summary>
		/// Whether the manifest can carry the modules' precompiled header decisions
		/// </summary>
		public static bool WritesPch => s_boundWriteManifestWithPch != null || s_boundWriteManifestWithPchDependencies != null || s_boundWriteManifestWithModuleDirectories != null;

		/// <summary>
		/// Whether the dll can order actions by their past durations and record them
		/// </summary>
		public static bool OrdersByDuration => s_boundOrderByDuration != null && s_boundRecordDurations != null;

		/// <summary>
		/// The run order of actions by past local duration (Foreman's: known-long first, then the unmeasured, then the rest longest first),
		/// as indexes into actionKeys. A key is the action's .wio, null for an action without one. Needs OrdersByDuration.
		/// </summary>
		public static int[] OrderByDuration(string historyFile, string?[] actionKeys, Action<int, string> log)
		{
			return s_boundOrderByDuration!(historyFile, actionKeys, log);
		}

		/// <summary>
		/// Folds a build's action timings into the history: local ones are averaged, the longest untimed remote one is seeded. Needs
		/// OrdersByDuration.
		/// </summary>
		public static void RecordDurations(string historyFile, (string Key, double Milliseconds, string? ExecutingHost, bool bSucceeded)[] rows, Action<int, string> log)
		{
			s_boundRecordDurations!(historyFile, rows, log);
		}

		/// <summary>
		/// Whether the dll can map the virtual paths a VFS build writes into its .wio back to local ones
		/// </summary>
		public static bool MapsVfsRoots => s_boundSetVfsRoots != null;

		/// <summary>
		/// Gives the dll the build's VFS roots (vfs[i] is the virtual spelling of local[i]), so every path ReadWio reports is local. Needs
		/// MapsVfsRoots.
		/// </summary>
		public static void SetVfsRoots(string[] vfs, string[] local)
		{
			s_boundSetVfsRoots!(vfs, local);
		}

		/// <summary>
		/// Whether the dll writes the compile actions' working directory into the manifest
		/// </summary>
		public static bool WritesWorkingDirectory => s_boundSetManifestWorkingDirectory != null;

		/// <summary>
		/// Gives the dll the directory the compile actions ran in (the virtual spelling under VFS), written into the manifest as
		/// WorkingDirectory so relative response file and dependency file paths resolve. A dll without the entry writes none.
		/// </summary>
		public static void SetManifestWorkingDirectory(string? workingDirectory)
		{
			s_boundSetManifestWorkingDirectory?.Invoke(workingDirectory);
		}

		/// <summary>
		/// The condition lines every chain starts with, outermost first; empty when there is no chain or one is unconditional
		/// </summary>
		internal static int[] GetCommonConditionPrefix(int[][]? conditionChains)
		{
			if (conditionChains == null || conditionChains.Length == 0)
			{
				return [];
			}
			int length = conditionChains[0].Length;
			for (int chain = 1; chain < conditionChains.Length; chain++)
			{
				int common = 0;
				while (common < length && common < conditionChains[chain].Length && conditionChains[chain][common] == conditionChains[0][common])
				{
					common++;
				}
				length = common;
			}
			return length == conditionChains[0].Length ? conditionChains[0] : conditionChains[0][..length];
		}

		/// <summary>
		/// Reads a .wio: every file in order with its includes (and reasons unless onReason is null), forward declarations, missing includes
		/// and needs (when onNeed is set), and the include graph edges. With onEntryUndefined set, each include's entry-undefined spellings follow it
		/// when the dll reads them; with onRequiredBeforeBy also set, each include's RequiredBeforeBy entries (header, use line) follow it before
		/// those. With onEntryUndefined set, each WioInclude also carries its CoverageProviders and PolicyKept when the dll reads them.
		/// Throws InvalidDataException when the record cannot be read.
		/// </summary>
		public static void ReadWio(string path, Action<WioFile> onFile, Action<WioInclude> onInclude, Action<string>? onReason, Action<WioForward> onForward, Action<string> onMissing, Action<string, string> onEdge, Action<WioNeed>? onNeed = null, Action<WioEntryUndefined>? onEntryUndefined = null, Action<string, int>? onRequiredBeforeBy = null)
		{
			Action<string, int, int, int, int, bool> onFileEntry = (file, includeCount, forwardCount, seenCount, missingCount, monolithicHeader) => onFile(new WioFile(file, includeCount, forwardCount, seenCount, missingCount, monolithicHeader));
			if (s_boundReadWioWithForwardRows != null)
			{
				Action<int, string, string, bool, bool, int, int[][], int> onIncludeRowsEntry = (list, fullPath, printable, angled, insideDeclaration, requiredBeforeLine, conditionChains, line) => onInclude(new WioInclude(list, fullPath, printable, angled, insideDeclaration, requiredBeforeLine, GetCommonConditionPrefix(conditionChains), line, conditionChains));
				Action<string, bool, string[], int[][]> onForwardRowsEntry = (printable, present, providers, conditionChains) => onForward(new WioForward(printable, present, providers, conditionChains));
				Action<string, string, bool, int, int[][], string[], string[]> onNeedRowsEntry = onNeed != null ? (fullPath, printable, angled, requiredBeforeLine, conditionChains, facades, before) => onNeed(new WioNeed(fullPath, printable, angled, requiredBeforeLine, GetCommonConditionPrefix(conditionChains), facades, conditionChains, before)) : (_, _, _, _, _, _, _) => { };
				if (onEntryUndefined != null && s_boundReadWioWithEntryUndefinedSpellings != null)
				{
					Action<string, string, bool> onEntryUndefinedEntry = (name, definer, undefiner) => onEntryUndefined(new WioEntryUndefined(name, definer, undefiner));
					Action<string, bool, string[], int[][], int> onForwardUseLinesEntry = (printable, present, providers, conditionChains, useLine) => onForward(new WioForward(printable, present, providers, conditionChains, useLine));
					Action<string, string, bool, int, int[][], string[], string[], int> onNeedAfterLinesEntry = onNeed != null ? (fullPath, printable, angled, requiredBeforeLine, conditionChains, facades, before, afterLine) => onNeed(new WioNeed(fullPath, printable, angled, requiredBeforeLine, GetCommonConditionPrefix(conditionChains), facades, conditionChains, before, afterLine)) : (_, _, _, _, _, _, _, _) => { };
					Action<string, string, bool, string[]> onSpelledByEntry = (name, definer, undefiner, spelledBy) => onEntryUndefined(new WioEntryUndefined(name, definer, undefiner, spelledBy));
					Action<int, string, string, bool, bool, int, int[][], int, string[], bool> onIncludeCoverageEntry = (list, fullPath, printable, angled, insideDeclaration, requiredBeforeLine, conditionChains, line, coverageProviders, policyKept) => onInclude(new WioInclude(list, fullPath, printable, angled, insideDeclaration, requiredBeforeLine, GetCommonConditionPrefix(conditionChains), line, conditionChains, coverageProviders, policyKept));
					if (onReason == null && s_boundReadWioWithoutReasonsWithIncludeCoverage != null)
					{
						s_boundReadWioWithoutReasonsWithIncludeCoverage(path, onFileEntry, onIncludeCoverageEntry, onForwardUseLinesEntry, onMissing, onNeedAfterLinesEntry, onEdge, onSpelledByEntry, onRequiredBeforeBy);
					}
					else if (s_boundReadWioWithIncludeCoverage != null)
					{
						s_boundReadWioWithIncludeCoverage(path, onFileEntry, onIncludeCoverageEntry, onReason ?? (_ => { }), onForwardUseLinesEntry, onMissing, onNeedAfterLinesEntry, onEdge, onSpelledByEntry, onRequiredBeforeBy);
					}
					else if (onRequiredBeforeBy != null && onReason == null && s_boundReadWioWithoutReasonsWithRequiredBeforeBy != null)
					{
						s_boundReadWioWithoutReasonsWithRequiredBeforeBy(path, onFileEntry, onIncludeRowsEntry, onForwardUseLinesEntry, onMissing, onNeedAfterLinesEntry, onEdge, onSpelledByEntry, onRequiredBeforeBy);
					}
					else if (onRequiredBeforeBy != null && s_boundReadWioWithRequiredBeforeBy != null)
					{
						s_boundReadWioWithRequiredBeforeBy(path, onFileEntry, onIncludeRowsEntry, onReason ?? (_ => { }), onForwardUseLinesEntry, onMissing, onNeedAfterLinesEntry, onEdge, onSpelledByEntry, onRequiredBeforeBy);
					}
					else if (onReason == null && s_boundReadWioWithoutReasonsWithSpelledBy != null)
					{
						s_boundReadWioWithoutReasonsWithSpelledBy(path, onFileEntry, onIncludeRowsEntry, onForwardUseLinesEntry, onMissing, onNeedAfterLinesEntry, onEdge, onSpelledByEntry);
					}
					else if (s_boundReadWioWithSpelledBy != null)
					{
						s_boundReadWioWithSpelledBy(path, onFileEntry, onIncludeRowsEntry, onReason ?? (_ => { }), onForwardUseLinesEntry, onMissing, onNeedAfterLinesEntry, onEdge, onSpelledByEntry);
					}
					else if (onReason == null && s_boundReadWioWithoutReasonsWithNeedAfterLines != null)
					{
						s_boundReadWioWithoutReasonsWithNeedAfterLines(path, onFileEntry, onIncludeRowsEntry, onForwardUseLinesEntry, onMissing, onNeedAfterLinesEntry, onEdge, onEntryUndefinedEntry);
					}
					else if (s_boundReadWioWithNeedAfterLines != null)
					{
						s_boundReadWioWithNeedAfterLines(path, onFileEntry, onIncludeRowsEntry, onReason ?? (_ => { }), onForwardUseLinesEntry, onMissing, onNeedAfterLinesEntry, onEdge, onEntryUndefinedEntry);
					}
					else if (onReason == null && s_boundReadWioWithoutReasonsWithForwardUseLines != null)
					{
						s_boundReadWioWithoutReasonsWithForwardUseLines(path, onFileEntry, onIncludeRowsEntry, onForwardUseLinesEntry, onMissing, onNeedRowsEntry, onEdge, onEntryUndefinedEntry);
					}
					else if (s_boundReadWioWithForwardUseLines != null)
					{
						s_boundReadWioWithForwardUseLines(path, onFileEntry, onIncludeRowsEntry, onReason ?? (_ => { }), onForwardUseLinesEntry, onMissing, onNeedRowsEntry, onEdge, onEntryUndefinedEntry);
					}
					else if (onReason == null && s_boundReadWioWithoutReasonsWithEntryUndefinedSpellings != null)
					{
						s_boundReadWioWithoutReasonsWithEntryUndefinedSpellings(path, onFileEntry, onIncludeRowsEntry, onForwardRowsEntry, onMissing, onNeedRowsEntry, onEdge, onEntryUndefinedEntry);
					}
					else
					{
						s_boundReadWioWithEntryUndefinedSpellings(path, onFileEntry, onIncludeRowsEntry, onReason ?? (_ => { }), onForwardRowsEntry, onMissing, onNeedRowsEntry, onEdge, onEntryUndefinedEntry);
					}
				}
				else if (onReason == null && s_boundReadWioWithoutReasonsWithForwardRows != null)
				{
					s_boundReadWioWithoutReasonsWithForwardRows(path, onFileEntry, onIncludeRowsEntry, onForwardRowsEntry, onMissing, onNeedRowsEntry, onEdge);
				}
				else
				{
					s_boundReadWioWithForwardRows(path, onFileEntry, onIncludeRowsEntry, onReason ?? (_ => { }), onForwardRowsEntry, onMissing, onNeedRowsEntry, onEdge);
				}
				return;
			}
			if (s_boundReadWioWithNeedRows != null)
			{
				Action<int, string, string, bool, bool, int, int[][], int> onIncludeRowsEntry = (list, fullPath, printable, angled, insideDeclaration, requiredBeforeLine, conditionChains, line) => onInclude(new WioInclude(list, fullPath, printable, angled, insideDeclaration, requiredBeforeLine, GetCommonConditionPrefix(conditionChains), line, conditionChains));
				Action<string, bool, string[]> onForwardRowsEntry = (printable, present, providers) => onForward(new WioForward(printable, present, providers));
				Action<string, string, bool, int, int[][], string[], string[]> onNeedRowsEntry = onNeed != null ? (fullPath, printable, angled, requiredBeforeLine, conditionChains, facades, before) => onNeed(new WioNeed(fullPath, printable, angled, requiredBeforeLine, GetCommonConditionPrefix(conditionChains), facades, conditionChains, before)) : (_, _, _, _, _, _, _) => { };
				if (onReason == null && s_boundReadWioWithoutReasonsWithNeedRows != null)
				{
					s_boundReadWioWithoutReasonsWithNeedRows(path, onFileEntry, onIncludeRowsEntry, onForwardRowsEntry, onMissing, onNeedRowsEntry, onEdge);
				}
				else
				{
					s_boundReadWioWithNeedRows(path, onFileEntry, onIncludeRowsEntry, onReason ?? (_ => { }), onForwardRowsEntry, onMissing, onNeedRowsEntry, onEdge);
				}
				return;
			}
			if (s_boundReadWioWithNeeds != null)
			{
				Action<int, string, string, bool, bool, int, int[], int> onIncludeNeedsEntry = (list, fullPath, printable, angled, insideDeclaration, requiredBeforeLine, conditionLines, line) => onInclude(new WioInclude(list, fullPath, printable, angled, insideDeclaration, requiredBeforeLine, conditionLines, line));
				Action<string, bool, string[]> onForwardEntry2 = (printable, present, providers) => onForward(new WioForward(printable, present, providers));
				Action<string, string, bool, int, int[], string[]> onNeedEntry = onNeed != null ? (fullPath, printable, angled, requiredBeforeLine, conditionLines, facades) => onNeed(new WioNeed(fullPath, printable, angled, requiredBeforeLine, conditionLines, facades)) : (_, _, _, _, _, _) => { };
				if (onReason == null && s_boundReadWioWithoutReasonsWithNeeds != null)
				{
					s_boundReadWioWithoutReasonsWithNeeds(path, onFileEntry, onIncludeNeedsEntry, onForwardEntry2, onMissing, onNeedEntry, onEdge);
				}
				else
				{
					s_boundReadWioWithNeeds(path, onFileEntry, onIncludeNeedsEntry, onReason ?? (_ => { }), onForwardEntry2, onMissing, onNeedEntry, onEdge);
				}
				return;
			}
			Action<int, string, string, bool, bool> onIncludeEntry = (list, fullPath, printable, angled, insideDeclaration) => onInclude(new WioInclude(list, fullPath, printable, angled, insideDeclaration));
			Action<string, bool> onForwardEntry = (printable, present) => onForward(new WioForward(printable, present, []));
			Action<int, string, string, bool, bool, int> onIncludeLineEntry = (list, fullPath, printable, angled, insideDeclaration, requiredBeforeLine) => onInclude(new WioInclude(list, fullPath, printable, angled, insideDeclaration, requiredBeforeLine));
			Action<string, bool, string[]> onForwardProvidersEntry = (printable, present, providers) => onForward(new WioForward(printable, present, providers));
			Action<int, string, string, bool, bool, int, int[]> onIncludeConditionEntry = (list, fullPath, printable, angled, insideDeclaration, requiredBeforeLine, conditionLines) => onInclude(new WioInclude(list, fullPath, printable, angled, insideDeclaration, requiredBeforeLine, conditionLines));
			if (onReason == null && s_boundReadWioWithoutReasonsWithConditionLines != null)
			{
				s_boundReadWioWithoutReasonsWithConditionLines(path, onFileEntry, onIncludeConditionEntry, onForwardProvidersEntry, onMissing, onEdge);
				return;
			}
			if (s_boundReadWioWithConditionLines != null)
			{
				s_boundReadWioWithConditionLines(path, onFileEntry, onIncludeConditionEntry, onReason ?? (_ => { }), onForwardProvidersEntry, onMissing, onEdge);
				return;
			}
			if (onReason == null && s_boundReadWioWithoutReasonsWithProvidersAndEdges != null)
			{
				s_boundReadWioWithoutReasonsWithProvidersAndEdges(path, onFileEntry, onIncludeLineEntry, onForwardProvidersEntry, onMissing, onEdge);
				return;
			}
			if (s_boundReadWioWithProvidersAndEdges != null)
			{
				s_boundReadWioWithProvidersAndEdges(path, onFileEntry, onIncludeLineEntry, onReason ?? (_ => { }), onForwardProvidersEntry, onMissing, onEdge);
				return;
			}
			if (onReason == null && s_boundReadWioWithoutReasonsWithRequiredBeforeLines != null)
			{
				s_boundReadWioWithoutReasonsWithRequiredBeforeLines(path, onFileEntry, onIncludeLineEntry, onForwardEntry, onMissing);
				return;
			}
			if (s_boundReadWioWithRequiredBeforeLines != null)
			{
				s_boundReadWioWithRequiredBeforeLines(path, onFileEntry, onIncludeLineEntry, onReason ?? (_ => { }), onForwardEntry, onMissing);
				return;
			}
			if (onReason == null && s_boundReadWioWithoutReasons != null)
			{
				s_boundReadWioWithoutReasons(path, onFileEntry, onIncludeEntry, onForwardEntry, onMissing);
				return;
			}
			s_boundReadWio(path, onFileEntry, onIncludeEntry, onReason ?? (_ => { }), onForwardEntry, onMissing);
		}

		/// <summary>
		/// Tells a WhyIncludeService serving the manifest which .wio changed. Returns the seconds the service spent building its answer, null
		/// without a reply. Never throws for a missing, slow or failing service.
		/// </summary>
		public static Task<double?> NotifyAsync(string manifest, string[] changedWio, bool manifestChanged, double timeoutSeconds, Action<int, string> log)
		{
			return s_boundNotifyAsync(manifest, changedWio, manifestChanged, timeoutSeconds, log);
		}

		/// <summary>
		/// The manifest the key file in a directory names when writing it again would give the same bytes, or null
		/// </summary>
		/// <param name="directory">Directory holding the key file</param>
		/// <param name="keyHeader">UnrealBuildTool's part of the key</param>
		public static ReusableManifest? FindReusableManifest(string directory, string keyHeader)
		{
			(string Manifest, long Length, long LastWriteTicks, int Modules, int Unresolved)? found = s_boundFindReusableManifest(directory, keyHeader);
			return found is { } f ? new ReusableManifest(f.Manifest, f.Length, f.LastWriteTicks, f.Modules, f.Unresolved) : null;
		}

		/// <summary>
		/// Whether the manifest FindReusableManifest found is still that file, logging it as up to date
		/// </summary>
		public static bool IsManifestUnchanged(ReusableManifest found, int unitCount, Action<int, string> log)
		{
			return s_boundIsManifestUnchanged((found.Manifest, found.Length, found.LastWriteTicks, found.Modules, found.Unresolved), unitCount, log);
		}

		/// <summary>
		/// Writes the manifest if its bytes differ, then the key file beside it. A unit belongs to the module whose intermediate directory
		/// is nearest above its .wio. Returns whether the manifest changed.
		/// </summary>
		/// <param name="manifest">Path of the manifest</param>
		/// <param name="keyHeader">UnrealBuildTool's part of the key</param>
		/// <param name="target">The target</param>
		/// <param name="binaries">The target's binaries</param>
		/// <param name="modules">Every module of the target</param>
		/// <param name="units">Every compile unit of the target</param>
		/// <param name="pch">The modules' precompiled header decisions, written when the dll can (WritesPch); null when not known</param>
		/// <param name="log">Where the dll logs</param>
		public static bool WriteManifest(string manifest, string keyHeader, ManifestTarget target, IEnumerable<ManifestBinary> binaries, IEnumerable<ManifestModule> modules, IEnumerable<Unit> units, IEnumerable<ManifestPch>? pch, Action<int, string> log)
		{
			(string, string, string, string, string, int, string, string, string?, bool, bool) targetTuple = (target.Target, target.TargetType, target.Platform, target.Configuration, target.Architecture, target.WioFormat, target.RootDirectory, target.EngineDirectory, target.Project, target.Monolithic, target.MergeModules);
			(string, string, bool, string[])[] binaryTuples = [.. binaries.Select(x => (x.File, x.Type, x.AllowExports, x.Modules))];
			(string, string, string?, string?, string, string, string[], string?, string?, bool, string[][], string[], string[])[] moduleTuples = [.. modules.Select(x => (x.Name, x.Type, x.HostType, x.Plugin, x.Directory, x.IntermediateDirectory, x.ApiMacros, x.GeneratedCodeDirectory, x.Binary, x.CPlusPlus, x.Dependencies, x.CircularlyReferenced, x.UnrecordedSources))];
			(string, string?, bool)[] unitTuples = [.. units.Select(x => (x.Wio, x.Source, x.HeaderCheck))];
			if (s_boundWriteManifestWithModuleDirectories != null)
			{
				return s_boundWriteManifestWithModuleDirectories(manifest, keyHeader, targetTuple, binaryTuples, moduleTuples, unitTuples,
					pch?.Select(x => (x.Module, x.PchUsage, x.PrivatePCH, x.SharedPCH, x.UsesSharedPCH, x.PchVariant, x.PrivatePCHDependencies, x.SharedPCHDependencies, x.PchDependenciesConfiguration)).ToArray(),
					[.. modules.Select(x => (x.Name, x.VniGeneratedCodeDirectory, x.Directories))], log);
			}
			if (pch != null && s_boundWriteManifestWithPchDependencies != null)
			{
				return s_boundWriteManifestWithPchDependencies(manifest, keyHeader, targetTuple, binaryTuples, moduleTuples, unitTuples,
					[.. pch.Select(x => (x.Module, x.PchUsage, x.PrivatePCH, x.SharedPCH, x.UsesSharedPCH, x.PchVariant, x.PrivatePCHDependencies, x.SharedPCHDependencies, x.PchDependenciesConfiguration))], log);
			}
			if (pch != null && s_boundWriteManifestWithPch != null)
			{
				return s_boundWriteManifestWithPch(manifest, keyHeader, targetTuple, binaryTuples, moduleTuples, unitTuples, [.. pch.Select(x => (x.Module, x.PchUsage, x.PrivatePCH, x.SharedPCH, x.UsesSharedPCH, x.PchVariant))], log);
			}
			return s_boundWriteManifest(manifest, keyHeader, targetTuple, binaryTuples, moduleTuples, unitTuples, log);
		}

		/// <summary>
		/// Why the dll could not be used, when TryLoad failed
		/// </summary>
		public static string? LoadError { get; private set; }

		/// <summary>
		/// Loads the dll and binds its entry points. On failure nothing is bound and LoadError says what is wrong.
		/// </summary>
		/// <param name="dllPath">Full path of WhyInclude.Ubt.dll</param>
		/// <returns>Whether every entry point was bound</returns>
		public static bool TryLoad(string dllPath)
		{
			LoadError = Load(dllPath);
			return LoadError == null;
		}

		static string? Load(string dllPath)
		{
			if (!File.Exists(dllPath))
			{
				return $"{dllPath} does not exist";
			}

			Type? entryType;
			try
			{
				Assembly library = new AssemblyLoadContext("WhyInclude.Ubt").LoadFromAssemblyPath(Path.GetFullPath(dllPath));
				entryType = library.GetType(EntryTypeName);
			}
			catch (Exception ex) when (ex is IOException or BadImageFormatException or UnauthorizedAccessException or TypeLoadException or ArgumentException)
			{
				return $"cannot load {dllPath}: {ex.Message}";
			}
			if (entryType == null)
			{
				return $"{dllPath} has no {EntryTypeName}";
			}

			string built = entryType.Assembly.GetCustomAttribute<AssemblyInformationalVersionAttribute>()?.InformationalVersion ?? "unknown build";
			object? version = entryType.GetField(nameof(ApiVersion), BindingFlags.Public | BindingFlags.Static)?.GetValue(null);
			if (version is not int dllApiVersion)
			{
				return $"{dllPath} ({built}) states no {EntryTypeName}.{nameof(ApiVersion)}";
			}
			if (dllApiVersion != ApiVersion)
			{
				return $"{dllPath} ({built}) has API version {dllApiVersion} and UnrealBuildTool needs version {ApiVersion}; use the Engine/Extras/WhyInclude that matches this UnrealBuildTool";
			}

			string? error = null;
			ReadWioEntry? readWioMethod = Bind<ReadWioEntry>(entryType, nameof(ReadWio), ref error);
			ReadWioWithoutReasonsEntry? readWioWithoutReasonsMethod = BindOptional<ReadWioWithoutReasonsEntry>(entryType, "ReadWioWithoutReasons", ref error);
			NotifyAsyncEntry? notifyAsyncMethod = Bind<NotifyAsyncEntry>(entryType, nameof(NotifyAsync), ref error);
			FindReusableManifestEntry? findReusableManifestMethod = Bind<FindReusableManifestEntry>(entryType, nameof(FindReusableManifest), ref error);
			IsManifestUnchangedEntry? isManifestUnchangedMethod = Bind<IsManifestUnchangedEntry>(entryType, nameof(IsManifestUnchanged), ref error);
			WriteManifestEntry? writeManifestMethod = Bind<WriteManifestEntry>(entryType, nameof(WriteManifest), ref error);
			WriteManifestWithPchEntry? writeManifestWithPchMethod = BindOptional<WriteManifestWithPchEntry>(entryType, "WriteManifestWithPch", ref error);
			WriteManifestWithPchDependenciesEntry? writeManifestWithPchDependenciesMethod = BindOptional<WriteManifestWithPchDependenciesEntry>(entryType, "WriteManifestWithPchDependencies", ref error);
			if (error != null)
			{
				return $"{dllPath} ({built}) states API version {ApiVersion} but {error}";
			}

			s_boundReadWio = readWioMethod!;
			s_boundReadWioWithoutReasons = readWioWithoutReasonsMethod;
			s_boundReadWioWithRequiredBeforeLines = BindOptional<ReadWioWithRequiredBeforeLinesEntry>(entryType, "ReadWioWithRequiredBeforeLines", ref error);
			s_boundReadWioWithoutReasonsWithRequiredBeforeLines = BindOptional<ReadWioWithoutReasonsWithRequiredBeforeLinesEntry>(entryType, "ReadWioWithoutReasonsWithRequiredBeforeLines", ref error);
			s_boundReadWioWithProvidersAndEdges = BindOptional<ReadWioWithProvidersAndEdgesEntry>(entryType, "ReadWioWithProvidersAndEdges", ref error);
			s_boundReadWioWithoutReasonsWithProvidersAndEdges = BindOptional<ReadWioWithoutReasonsWithProvidersAndEdgesEntry>(entryType, "ReadWioWithoutReasonsWithProvidersAndEdges", ref error);
			s_boundReadWioWithConditionLines = BindOptional<ReadWioWithConditionLinesEntry>(entryType, "ReadWioWithConditionLines", ref error);
			s_boundReadWioWithoutReasonsWithConditionLines = BindOptional<ReadWioWithoutReasonsWithConditionLinesEntry>(entryType, "ReadWioWithoutReasonsWithConditionLines", ref error);
			s_boundReadWioWithNeeds = BindOptional<ReadWioWithNeedsEntry>(entryType, "ReadWioWithNeeds", ref error);
			s_boundReadWioWithoutReasonsWithNeeds = BindOptional<ReadWioWithoutReasonsWithNeedsEntry>(entryType, "ReadWioWithoutReasonsWithNeeds", ref error);
			s_boundReadWioWithNeedRows = BindOptional<ReadWioWithNeedRowsEntry>(entryType, "ReadWioWithNeedRows", ref error);
			s_boundReadWioWithoutReasonsWithNeedRows = BindOptional<ReadWioWithoutReasonsWithNeedRowsEntry>(entryType, "ReadWioWithoutReasonsWithNeedRows", ref error);
			s_boundReadWioWithForwardRows = BindOptional<ReadWioWithForwardRowsEntry>(entryType, "ReadWioWithForwardRows", ref error);
			s_boundReadWioWithoutReasonsWithForwardRows = BindOptional<ReadWioWithoutReasonsWithForwardRowsEntry>(entryType, "ReadWioWithoutReasonsWithForwardRows", ref error);
			s_boundReadWioWithEntryUndefinedSpellings = BindOptional<ReadWioWithEntryUndefinedSpellingsEntry>(entryType, "ReadWioWithEntryUndefinedSpellings", ref error);
			s_boundReadWioWithoutReasonsWithEntryUndefinedSpellings = BindOptional<ReadWioWithoutReasonsWithEntryUndefinedSpellingsEntry>(entryType, "ReadWioWithoutReasonsWithEntryUndefinedSpellings", ref error);
			s_boundReadWioWithForwardUseLines = BindOptional<ReadWioWithForwardUseLinesEntry>(entryType, "ReadWioWithForwardUseLines", ref error);
			s_boundReadWioWithoutReasonsWithForwardUseLines = BindOptional<ReadWioWithoutReasonsWithForwardUseLinesEntry>(entryType, "ReadWioWithoutReasonsWithForwardUseLines", ref error);
			s_boundReadWioWithNeedAfterLines = BindOptional<ReadWioWithNeedAfterLinesEntry>(entryType, "ReadWioWithNeedAfterLines", ref error);
			s_boundReadWioWithoutReasonsWithNeedAfterLines = BindOptional<ReadWioWithoutReasonsWithNeedAfterLinesEntry>(entryType, "ReadWioWithoutReasonsWithNeedAfterLines", ref error);
			s_boundReadWioWithSpelledBy = BindOptional<ReadWioWithSpelledByEntry>(entryType, "ReadWioWithSpelledBy", ref error);
			s_boundReadWioWithoutReasonsWithSpelledBy = BindOptional<ReadWioWithoutReasonsWithSpelledByEntry>(entryType, "ReadWioWithoutReasonsWithSpelledBy", ref error);
			s_boundReadWioWithRequiredBeforeBy = BindOptional<ReadWioWithRequiredBeforeByEntry>(entryType, "ReadWioWithRequiredBeforeBy", ref error);
			s_boundReadWioWithoutReasonsWithRequiredBeforeBy = BindOptional<ReadWioWithoutReasonsWithRequiredBeforeByEntry>(entryType, "ReadWioWithoutReasonsWithRequiredBeforeBy", ref error);
			s_boundReadWioWithIncludeCoverage = BindOptional<ReadWioWithIncludeCoverageEntry>(entryType, "ReadWioWithIncludeCoverage", ref error);
			s_boundReadWioWithoutReasonsWithIncludeCoverage = BindOptional<ReadWioWithoutReasonsWithIncludeCoverageEntry>(entryType, "ReadWioWithoutReasonsWithIncludeCoverage", ref error);
			s_boundNotifyAsync = notifyAsyncMethod!;
			s_boundFindReusableManifest = findReusableManifestMethod!;
			s_boundIsManifestUnchanged = isManifestUnchangedMethod!;
			s_boundWriteManifest = writeManifestMethod!;
			s_boundWriteManifestWithPch = writeManifestWithPchMethod;
			s_boundWriteManifestWithPchDependencies = writeManifestWithPchDependenciesMethod;
			s_boundWriteManifestWithModuleDirectories = BindOptional<WriteManifestWithModuleDirectoriesEntry>(entryType, "WriteManifestWithModuleDirectories", ref error);
			s_boundOrderByDuration = BindOptional<OrderByDurationEntry>(entryType, "OrderByDuration", ref error);
			s_boundRecordDurations = BindOptional<RecordDurationsEntry>(entryType, "RecordDurations", ref error);
			s_boundSetVfsRoots = BindOptional<SetVfsRootsEntry>(entryType, "SetVfsRoots", ref error);
			s_boundSetManifestWorkingDirectory = BindOptional<SetManifestWorkingDirectoryEntry>(entryType, "SetManifestWorkingDirectory", ref error);
			return null;
		}

		/// <param name="entryType">The dll's entry type</param>
		/// <param name="name">Name of the entry point</param>
		/// <param name="error">Set to what is wrong when the entry point does not bind, and left as it is when it does</param>
		static T? Bind<T>(Type entryType, string name, ref string? error) where T : Delegate
		{
			try
			{
				MethodInfo? method = entryType.GetMethod(name, BindingFlags.Public | BindingFlags.Static);
				if (method != null)
				{
					return method.CreateDelegate<T>();
				}
			}
			catch (Exception ex) when (ex is ArgumentException or AmbiguousMatchException)
			{
			}
			error ??= $"its {name} does not match {typeof(T).GetMethod("Invoke")}";
			return null;
		}

		/// <summary>
		/// As Bind, for an entry point the dll may not have: null without setting Error when it has none by that name
		/// </summary>
		static T? BindOptional<T>(Type entryType, string name, ref string? error) where T : Delegate
		{
			return entryType.GetMember(name, BindingFlags.Public | BindingFlags.Static).Length == 0 ? null : Bind<T>(entryType, name, ref error);
		}
	}
}
