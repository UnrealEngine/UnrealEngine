// Copyright Epic Games, Inc. All Rights Reserved.

using System.Reflection;
using System.Runtime.Loader;

namespace UnrealBuildTool
{
	/// <summary>
	/// WhyInclude.Ubt.dll reads the .wio records WhyInclude writes, writes the target's WhyInclude.json that WhyIncludeService loads and
	/// tells a service serving it which records changed. It ships in Engine/Extras/WhyInclude next to WhyIncludeService, built from the same
	/// WhyInclude source as Engine/Binaries/&lt;HostPlatform&gt;/WhyInclude/WhyInclude.exe. UnrealBuildTool does not compile against it: it is
	/// loaded when IWYU mode starts and its entry points are bound by name to the delegates below; a missing or mismatched dll stops IWYU mode
	/// with <see cref="LoadError"/>. Only BCL types cross; the dll logs through (level, text) callbacks, level 0 information, 1 warning.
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
		/// An entry point bound only when the dll has it (WriteManifestWithPch, WriteManifestWithPchDependencies) comes without a new version; without
		/// them the manifest has no PCH decisions, without the second no PCH dependency files.
		/// </summary>
		public const int ApiVersion = 3;

		const string EntryTypeName = "WhyInclude.Ubt.UbtEntry";

		/// <summary>
		/// A file of a .wio record, with the number of includes, forward declarations, seen and missing includes that follow it, and whether
		/// the record marks it a monolithic header (FILES flag MonolithicHeader: it expands a macro the project option monolithicHeaderMacros lists)
		/// </summary>
		public readonly record struct WioFile(string file, int includeCount, int forwardCount, int seenCount, int missingCount, bool bMonolithicHeader);

		/// <summary>
		/// An include of the last WioFile: List is 0 for its includes and 1 for the includes seen in it. Paths are spelled as on disk; an include
		/// is angled as the including file writes it.
		/// </summary>
		public readonly record struct WioInclude(int list, string fullPath, string printable, bool bAngled, bool bInsideDeclaration);

		/// <summary>
		/// A forward declaration of the last WioFile
		/// </summary>
		public readonly record struct WioForward(string printable, bool bPresent);

		/// <summary>
		/// A manifest FindReusableManifest found: its path, length, last write ticks, module count and unresolved unit count
		/// </summary>
		public record ReusableManifest(string manifest, long length, long lastWriteTicks, int modules, int unresolved);

		/// <summary>
		/// The target a manifest describes
		/// </summary>
		public record ManifestTarget(string target, string targetType, string platform, string configuration, string architecture, int wioFormat, string rootDirectory, string engineDirectory, string? project, bool bMonolithic, bool bMergeModules);

		/// <summary>
		/// A binary of the target and the modules linked into it
		/// </summary>
		public record ManifestBinary(string file, string type, bool bAllowExports, string[] modules);

		/// <summary>
		/// A module of the target. Dependencies are the public, public include path, private, private include path and dynamically loaded modules.
		/// UnrecordedSources are the source files the module compiles in a normal build that IWYU mode does not compile, so no .wio records them
		/// (a module without IWYU support).
		/// </summary>
		public record ManifestModule(string name, string type, string? hostType, string? plugin, string directory, string intermediateDirectory, string[] apiMacros, string? generatedCodeDirectory, string? binary, bool bCPlusPlus, string[][] dependencies, string[] circularlyReferenced, string[] unrecordedSources);

		/// <summary>
		/// A module's precompiled header decisions in a normal build of the target: its PCH usage mode, the private PCH header it compiles with, the shared
		/// PCH header it provides, the module whose shared PCH it compiles with and that instance's variant suffix (eg. ".Cpp20"), the dependency files
		/// a normal build in PCHDependenciesConfiguration wrote for the private PCH and for the provided shared PCH. Null when there is none.
		/// </summary>
		public record ManifestPch(string module, string? pchUsage, string? privatePCH, string? sharedPCH, string? usesSharedPCH, string? pchVariant,
			string? privatePCHDependencies, string? sharedPCHDependencies, string? pchDependenciesConfiguration);

		/// <summary>
		/// A compile unit: its .wio, its source file if known, and whether it is a header check
		/// </summary>
		public record Unit(string wio, string? source, bool bHeaderCheck);

		// The dll's entry points. Only BCL types cross, so records travel as tuples and the ReadWio callbacks as positional arguments.
		delegate void ReadWioEntry(string path, Action<string, int, int, int, int, bool> onFile, Action<int, string, string, bool, bool> onInclude, Action<string> onReason, Action<string, bool> onForward, Action<string> onMissing);
		delegate Task<double?> NotifyAsyncEntry(string manifest, string[] changedWio, bool bManifestChanged, double timeoutSeconds, Action<int, string> log);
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

		static ReadWioEntry s_boundReadWio = null!;
		static NotifyAsyncEntry s_boundNotifyAsync = null!;
		static FindReusableManifestEntry s_boundFindReusableManifest = null!;
		static IsManifestUnchangedEntry s_boundIsManifestUnchanged = null!;
		static WriteManifestEntry s_boundWriteManifest = null!;
		static WriteManifestWithPchEntry? s_boundWriteManifestWithPch;
		static WriteManifestWithPchDependenciesEntry? s_boundWriteManifestWithPchDependencies;

		/// <summary>
		/// Whether the manifest can carry the modules' precompiled header decisions
		/// </summary>
		public static bool bWritesPch => s_boundWriteManifestWithPch != null || s_boundWriteManifestWithPchDependencies != null;

		/// <summary>
		/// Reads a .wio: every file in order, each followed by its includes (each followed by its reasons), forward declarations and missing
		/// includes (full paths). Throws InvalidDataException naming the file and both versions when the record cannot be read.
		/// </summary>
		public static void ReadWio(string path, Action<WioFile> onFile, Action<WioInclude> onInclude, Action<string> onReason, Action<WioForward> onForward, Action<string> onMissing)
		{
			s_boundReadWio(path,
				(file, includeCount, forwardCount, seenCount, missingCount, bMonolithicHeader) => onFile(new WioFile(file, includeCount, forwardCount, seenCount, missingCount, bMonolithicHeader)),
				(list, fullPath, printable, bAngled, bInsideDeclaration) => onInclude(new WioInclude(list, fullPath, printable, bAngled, bInsideDeclaration)),
				onReason,
				(printable, bPresent) => onForward(new WioForward(printable, bPresent)),
				onMissing);
		}

		/// <summary>
		/// Tells a WhyIncludeService serving the manifest which .wio changed. Returns the seconds the service spent building its answer, null
		/// without a reply. Never throws for a missing, slow or failing service.
		/// </summary>
		public static Task<double?> NotifyAsync(string manifest, string[] changedWio, bool bManifestChanged, double timeoutSeconds, Action<int, string> log)
		{
			return s_boundNotifyAsync(manifest, changedWio, bManifestChanged, timeoutSeconds, log);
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
			return s_boundIsManifestUnchanged((found.manifest, found.length, found.lastWriteTicks, found.modules, found.unresolved), unitCount, log);
		}

		/// <summary>
		/// Writes the manifest if its bytes differ, then the key file beside it, and logs where it is. Paths may use either separator and lists
		/// any order but the dependency lists'; the dll sorts. A unit belongs to the module whose intermediate directory is nearest above its .wio.
		/// Returns whether the manifest's bytes changed.
		/// </summary>
		/// <param name="manifest">Path of the manifest</param>
		/// <param name="keyHeader">UnrealBuildTool's part of the key</param>
		/// <param name="target">The target</param>
		/// <param name="binaries">The target's binaries</param>
		/// <param name="modules">Every module of the target</param>
		/// <param name="units">Every compile unit of the target</param>
		/// <param name="pch">The modules' precompiled header decisions, written when the dll can (bWritesPch); null when not known</param>
		/// <param name="log">Where the dll logs</param>
		public static bool WriteManifest(string manifest, string keyHeader, ManifestTarget target, IEnumerable<ManifestBinary> binaries, IEnumerable<ManifestModule> modules, IEnumerable<Unit> units, IEnumerable<ManifestPch>? pch, Action<int, string> log)
		{
			(string, string, string, string, string, int, string, string, string?, bool, bool) targetTuple = (target.target, target.targetType, target.platform, target.configuration, target.architecture, target.wioFormat, target.rootDirectory, target.engineDirectory, target.project, target.bMonolithic, target.bMergeModules);
			(string, string, bool, string[])[] binaryTuples = [.. binaries.Select(x => (x.file, x.type, x.bAllowExports, x.modules))];
			(string, string, string?, string?, string, string, string[], string?, string?, bool, string[][], string[], string[])[] moduleTuples = [.. modules.Select(x => (x.name, x.type, x.hostType, x.plugin, x.directory, x.intermediateDirectory, x.apiMacros, x.generatedCodeDirectory, x.binary, x.bCPlusPlus, x.dependencies, x.circularlyReferenced, x.unrecordedSources))];
			(string, string?, bool)[] unitTuples = [.. units.Select(x => (x.wio, x.source, x.bHeaderCheck))];
			if (pch != null && s_boundWriteManifestWithPchDependencies != null)
			{
				return s_boundWriteManifestWithPchDependencies(manifest, keyHeader, targetTuple, binaryTuples, moduleTuples, unitTuples,
					[.. pch.Select(x => (x.module, x.pchUsage, x.privatePCH, x.sharedPCH, x.usesSharedPCH, x.pchVariant, x.privatePCHDependencies, x.sharedPCHDependencies, x.pchDependenciesConfiguration))], log);
			}
			if (pch != null && s_boundWriteManifestWithPch != null)
			{
				return s_boundWriteManifestWithPch(manifest, keyHeader, targetTuple, binaryTuples, moduleTuples, unitTuples, [.. pch.Select(x => (x.module, x.pchUsage, x.privatePCH, x.sharedPCH, x.usesSharedPCH, x.pchVariant))], log);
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
			s_boundNotifyAsync = notifyAsyncMethod!;
			s_boundFindReusableManifest = findReusableManifestMethod!;
			s_boundIsManifestUnchanged = isManifestUnchangedMethod!;
			s_boundWriteManifest = writeManifestMethod!;
			s_boundWriteManifestWithPch = writeManifestWithPchMethod;
			s_boundWriteManifestWithPchDependencies = writeManifestWithPchDependenciesMethod;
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
