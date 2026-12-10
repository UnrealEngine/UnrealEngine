// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Reflection;
using EpicGames.Core;
using EpicGames.Core.Pools;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;
using UnrealBuildTool.DependencyGraphs;

namespace UnrealBuildTool
{
	/// <summary>
	/// A unit of code compilation and linking.
	/// </summary>
	abstract class UEBuildModule
	{
		/// <summary>
		/// The rules for this module
		/// </summary>
		public readonly ModuleRules Rules;

		/// <summary>
		/// The directory for this module's object files
		/// </summary>
		public readonly DirectoryReference IntermediateDirectory;

		/// <summary>
		/// The directory for this module's generated files that are architecture independent
		/// </summary>
		public readonly DirectoryReference IntermediateDirectoryNoArch;

		/// <summary>
		/// The name that uniquely identifies the module.
		/// </summary>
		public string Name => Rules.Name;

		/// <summary>
		/// Path to the module directory
		/// </summary>
		public DirectoryReference ModuleDirectory => Rules.Directory;

		/// <summary>
		/// Paths to all potential module source directories (with platform extension directories added in)
		/// </summary>
		public DirectoryItem[] ModuleDirectories;

		/// <summary>
		/// The name of the .Build.cs file this module was created from, if any
		/// </summary>
		public FileReference RulesFile => Rules.File;

		/// <summary>
		/// The binary the module will be linked into for the current target.  Only set after UEBuildBinary.BindModules is called.
		/// </summary>
		public UEBuildBinary Binary = null!;

		/// <summary>
		/// Set when RecursivelyCreateModules logs an unsupported-module error for this module, so ValidateModule fails the build for it
		/// </summary>
		private bool _loggedUnsupportedError;

		/// <summary>
		/// The name of the _API define for this module (for functions)
		/// </summary>
		protected readonly string ModuleApiDefine;

		/// <summary>
		/// The name of the _NON_ATTRIBUTED_API define for this module (for variables)
		/// </summary>
		protected readonly string ModuleNonAttributedDefine;

		/// <summary>
		/// Set of all the public definitions
		/// </summary>
		public readonly HashSet<string> PublicDefinitions;

		/// <summary>
		/// Set of all public include paths
		/// </summary>
		public readonly HashSet<DirectoryReference> PublicIncludePaths;

		/// <summary>
		/// Set of all internal include paths
		/// </summary>
		public readonly HashSet<DirectoryReference> InternalIncludePaths;

		/// <summary>
		/// Nested public include paths which used to be added automatically, but are now only added for modules with bNestedPublicIncludePaths set.
		/// </summary>
		public readonly HashSet<DirectoryReference> LegacyPublicIncludePaths = [];

		/// <summary>
		/// Parent include paths which used to be added automatically, but are now only added for modules with bLegacyParentIncludePaths set.
		/// </summary>
		public readonly HashSet<DirectoryReference> LegacyParentIncludePaths = [];

		/// <summary>
		/// Set of all private include paths
		/// </summary>
		public readonly HashSet<DirectoryReference> PrivateIncludePaths;

		/// <summary>
		/// Set of all system include paths
		/// </summary>
		public readonly HashSet<DirectoryReference> PublicSystemIncludePaths;

		/// <summary>
		/// Set of all additional libraries
		/// </summary>
		public readonly HashSet<FileReference> PublicLibraries = [];

		/// <summary>
		/// Set of all system libraries
		/// </summary>
		public readonly HashSet<string> PublicSystemLibraries = [];

		/// <summary>
		/// Set of all public system library paths
		/// </summary>
		public readonly HashSet<DirectoryReference> PublicSystemLibraryPaths;

		/// <summary>
		/// Set of additional frameworks
		/// </summary>
		public readonly HashSet<string> PublicFrameworks;

		/// <summary>
		/// 
		/// </summary>
		public readonly HashSet<string> PublicWeakFrameworks;

		/// <summary>
		/// 
		/// </summary>
		protected readonly HashSet<UEBuildFramework> PublicAdditionalFrameworks;

		/// <summary>
		/// 
		/// </summary>
		protected readonly HashSet<UEBuildBundleResource> PublicAdditionalBundleResources;

		/// <summary>
		/// Names of modules with header files that this module's public interface needs access to.
		/// </summary>
		public List<UEBuildModule>? PublicIncludePathModules;

		/// <summary>
		/// Names of modules that this module's public interface depends on.
		/// </summary>
		public List<UEBuildModule>? PublicDependencyModules;

		/// <inheritdoc cref="ModuleRules.PublicDelayLoadDLLs"/>
		public HashSet<string> PublicDelayLoadDLLs;

		/// <summary>
		/// Names of modules with header files that this module's private implementation needs access to.
		/// </summary>
		public List<UEBuildModule>? PrivateIncludePathModules;

		/// <summary>
		/// Names of modules that this module's private implementation depends on.
		/// </summary>
		public List<UEBuildModule>? PrivateDependencyModules;

		/// <summary>
		/// Extra modules this module may require at run time
		/// </summary>
		public List<UEBuildModule>? DynamicallyLoadedModules;

		/// <summary>
		/// Set of modules that have referenced this module
		/// </summary>
		public SortedSet<UEBuildModule>? ReferenceStackParentModules;

		/// <summary>
		/// Set of all allowed restricted folder references
		/// </summary>
		private readonly HashSet<DirectoryReference> _restrictedFoldersAllowList;

		/// <summary>
		/// Set of aliased restricted folder references
		/// </summary>
		public readonly Dictionary<string, string> AliasRestrictedFolders;

		/// <summary>
		/// Per-architecture lists of dependencies for linking to ignore (useful when building for multiple architectures, and a lib only is needed for one architecture), it's up to the Toolchain to use this
		/// </summary>
		public Dictionary<string, List<UnrealArch>> DependenciesToSkipPerArchitecture;

		/// <summary>
		/// The Verse source code directory associated with this module if any
		/// </summary>
		public virtual DirectoryReference? VerseDirectory => null;

		/// <summary>
		/// If this module has Verse code associated with it (convenience function)
		/// </summary>
		public bool HasVerse => VerseDirectory != null;

		/// <summary>
		/// If this module or any of its dependencies has Verse code associated with it
		/// </summary>
		public bool DependsOnVerse = false;

		/// <summary>
		/// Set of resource file paths
		/// </summary>
		public HashSet<FileItem> ResourceFiles = [];

		/// <summary>
		/// Set of debug visualizer paths
		/// </summary>
		public HashSet<FileItem> NatvisFiles = [];

		/// <summary>
		/// AutoRTFM function-map definition files
		/// </summary>
		public HashSet<FileItem> PublicAutoRTFMExternalMappingFiles = [];

		public HashSet<UEBuildModule>? DependenciesForStableTopologicalSort { get; private set; }

		static readonly string[] s_apiDefinitions = ["", "DLLEXPORT", "DLLIMPORT"];

		private readonly string[] _moduleApiDefinitionStrings;
		private readonly string[] _moduleNonAttributedApiDefinitionStrings;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="rules">Rules for this module</param>
		/// <param name="intermediateDirectory">Intermediate directory for this module</param>
		/// <param name="intermediateDirectoryNoArch">Intermediate directory for this module for files that are architecture independent</param>
		/// <param name="logger">Logger for output</param>
		public UEBuildModule(ModuleRules rules, DirectoryReference intermediateDirectory, DirectoryReference intermediateDirectoryNoArch, ILogger logger)
		{
			Rules = rules;
			IntermediateDirectory = intermediateDirectory;
			IntermediateDirectoryNoArch = intermediateDirectoryNoArch;

			ModuleApiDefine = Name.ToUpperInvariant() + "_API";
			ModuleNonAttributedDefine = Name.ToUpperInvariant() + "_NON_ATTRIBUTED_API";

			HashSet<string> publicPreBuildLibraries = HashSetFromOptionalEnumerableStringParameter(rules.PublicPreBuildLibraries);
			PublicDefinitions = [.. HashSetFromOptionalEnumerableStringParameter(rules.PublicDefinitions).Select(TrimDefinition)];
			PublicIncludePaths = CreateDirectoryHashSet(rules.PublicIncludePaths);
			InternalIncludePaths = CreateDirectoryHashSet(rules.InternalIncludePaths);
			PublicSystemIncludePaths = CreateDirectoryHashSet(rules.PublicSystemIncludePaths);
			PublicSystemLibraryPaths = CreateDirectoryHashSet(rules.PublicSystemLibraryPaths);
			HashSet<string> publicAdditionalLibraries = HashSetFromOptionalEnumerableStringParameter(rules.PublicAdditionalLibraries.Union(publicPreBuildLibraries));
			PublicSystemLibraries = HashSetFromOptionalEnumerableStringParameter(rules.PublicSystemLibraries);
			PublicFrameworks = HashSetFromOptionalEnumerableStringParameter(rules.PublicFrameworks);
			PublicWeakFrameworks = HashSetFromOptionalEnumerableStringParameter(rules.PublicWeakFrameworks);
			PublicAutoRTFMExternalMappingFiles = [.. rules.AutoRTFM.ExternalMappingFiles.Select(FileItem.GetItemByPath)];

			foreach (string libraryName in publicAdditionalLibraries)
			{
				FileItem library = FileItem.GetItemByPath(libraryName);
				if (library.Exists)
				{
					// if the library path is fully qualified we just add it, this is the preferred method of adding a library
					FileReference location = library.Location;
					PublicLibraries.Add(location);
				}
				else if (publicPreBuildLibraries.Contains(libraryName))
				{
					logger.LogDebug("Library '{LibraryName}' was not resolvable to a file when used in Module '{Name}'.  Be sure to add either a TargetRules.PreBuildSteps entry or a TargetRules.PreBuildTargets entry to assure it is built for your target.", libraryName, Name);
					PublicLibraries.Add(library.Location);
				}
				else
				{
					// the library path does not seem to be resolvable as is, lets warn about it as dependency checking will not work for it
					LogWarningOrThrowError(logger, rules.Target.DefaultWarningLevel, "Library '{0}' was not resolvable to a file when used in Module '{1}', assuming it is a filename and will search library paths for it. This is slow and dependency checking will not work for it. Please update reference to be fully qualified alternatively use PublicSystemLibraryPaths if you do intended to use this slow path to suppress this warning. ", libraryName, Name);
					PublicSystemLibraries.Add(libraryName);
				}
			}

			PublicAdditionalFrameworks = [];
			if (rules.PublicAdditionalFrameworks != null)
			{
				foreach (ModuleRules.Framework frameworkRules in rules.PublicAdditionalFrameworks)
				{
					bool linkFramework = frameworkRules.Mode == ModuleRules.Framework.FrameworkMode.Link || frameworkRules.Mode == ModuleRules.Framework.FrameworkMode.LinkAndCopy;
					bool copyFramework = frameworkRules.Mode == ModuleRules.Framework.FrameworkMode.Copy || frameworkRules.Mode == ModuleRules.Framework.FrameworkMode.LinkAndCopy;

					UEBuildFramework framework;
					if (frameworkRules.IsZipFile())
					{
						if (frameworkRules.ConfigurationDirectories.Count > 0)
						{
							// a zipped framework is extracted to a path that doesn't depend on the configuration
							logger.LogWarning("Framework {Framework} in module {Module} sets ConfigurationDirectories, which is ignored for a zipped framework.", frameworkRules.Name, Name);
						}

						FileReference zipFile = FileReference.Combine(ModuleDirectory, frameworkRules.Path);
						// If FrameworkPath ends in .zip, it needs to be extracted
						framework = new UEBuildFramework(
							name: frameworkRules.Name,
							zipFile: zipFile,
							outputDirectory: DirectoryReference.Combine(Unreal.EngineDirectory, "Intermediate", "UnzippedFrameworks", frameworkRules.Name, zipFile.GetFileNameWithoutExtension()),
							copyBundledAssets: frameworkRules.CopyBundledAssets,
							linkFramework, copyFramework, logger);
					}
					else
					{
						// Framework on disk
						framework = new UEBuildFramework(
							name: frameworkRules.Name,
							frameworkDirectory: DirectoryReference.Combine(ModuleDirectory, frameworkRules.Path),
							copyBundledAssets: frameworkRules.CopyBundledAssets,
							linkFramework, copyFramework, logger,
							// resolved the same way as Path, so a module can declare these relative to itself
							configurationDirectories: frameworkRules.ConfigurationDirectories.ToDictionary(x => x.Key, x => DirectoryReference.Combine(ModuleDirectory, x.Value)));
					}
					PublicAdditionalFrameworks.Add(framework);
				}
			}

			PublicAdditionalBundleResources = rules.AdditionalBundleResources == null ? [] : [.. rules.AdditionalBundleResources.Select(x => new UEBuildBundleResource(x))];
			PublicDelayLoadDLLs = HashSetFromOptionalEnumerableStringParameter(rules.PublicDelayLoadDLLs);
			if (rules.bUsePrecompiled)
			{
				PrivateIncludePaths = [];
			}
			else
			{
				PrivateIncludePaths = CreateDirectoryHashSet(rules.PrivateIncludePaths);
			}

			_restrictedFoldersAllowList = [.. rules.AllowedRestrictedFolders.Select(x => DirectoryReference.Combine(ModuleDirectory, x))];

			AliasRestrictedFolders = new Dictionary<string, string>(rules.AliasRestrictedFolders);

			DependenciesToSkipPerArchitecture = rules.DependenciesToSkipPerArchitecture;

			// get the module directories from the module
			ModuleDirectories = [.. rules.GetAllModuleDirectories().Select(dirRef => DirectoryItem.GetItemByDirectoryReference(dirRef))];

			// Add any additional debug visualizers 
			foreach (string natVisPath in HashSetFromOptionalEnumerableStringParameter(rules.PublicDebugVisualizerPaths))
			{
				FileItem natVisItem = FileItem.GetItemByPath(natVisPath);
				if (!natVisItem.HasExtension(".natvis") && !natVisItem.HasExtension(".natstepfilter") && !natVisItem.HasExtension(".natjmc"))
				{
					Log.TraceWarningTask(RulesFile, $"Referenced Debug Visualizer '{natVisItem}' is not a .natvis, .natstepfilter, or .natjmc file");
				}
				else if (!natVisItem.Exists)
				{
					Log.TraceWarningTask(RulesFile, $"Referenced Debug Visualizer '{natVisItem}' does not exist");
				}
				else
				{
					NatvisFiles.Add(natVisItem);
				}
			}

			// Add any debug visualizers found in the module directories
			foreach (DirectoryItem directory in ModuleDirectories)
			{
				NatvisFiles.UnionWith(directory.EnumerateFiles().Where(x => x.HasExtension(".natvis") || x.HasExtension(".natstepfilter") || x.HasExtension(".natjmc")));
			}

			_moduleApiDefinitionStrings = new string[3];
			_moduleNonAttributedApiDefinitionStrings = new string[3];

			// We use a C-style attribute here because of where these macros are defined in UE. C++ attributes must come at the beginning of the function
			// definition, like `[[my_attr]] void Foo();`, but these macros are used like `void FOO_API Foo();`, and if we used the C++ attribute name to
			// disable AutoRTFM on this function the compiler would spit nails. But it'll happily consume the C-style attribute at that location and do
			// the right thing, so we use that instead.
			// Caution: Hard coded constant '1' in this string must be kept in sync with Engine/Source/Runtime/AutoRTFM/Public/AutoRTFM/Constants.h.
			Debug.Assert(rules.Target.StaticAnalyzer == StaticAnalyzer.None || rules.Target.StaticAnalyzer == StaticAnalyzer.Default || rules.Target.StaticAnalyzer == StaticAnalyzer.PVSStudio || rules.Target.StaticAnalyzer == StaticAnalyzer.ClangTidy);
			bool nonClangSA = rules.Target.StaticAnalyzer != StaticAnalyzer.None && rules.Target.Platform.IsInGroup(UnrealPlatformGroup.Microsoft) && !rules.Target.WindowsPlatform.Compiler.IsClang();
			// Under AutoRTFM.EnableModuleDefaults the module's .adm file publishes the default instead, which
			// covers everything the module declares rather than only what it exports.
			string autoRTFMDisable = (rules.Target.bUseAutoRTFMCompiler && !rules.Target.AutoRTFM.EnableModuleDefaults && rules.AutoRTFM.DefaultMode == AutoRTFMMode.Disabled && !nonClangSA) ?
				"__attribute__((autortfm(/*autortfm_mode_disable*/ 1)))" : String.Empty;

			// We precalculate these because they are reused over and over again and causing tons of allocations
			for (int i=0; i!=3; ++i)
			{
				string apiDefinition = s_apiDefinitions[i];

				// Add a spacer if and only if we've actually used import/export above.
				string spacer = apiDefinition.Length == 0 ? String.Empty : " ";
				// Add the import or export declaration for the module
				_moduleApiDefinitionStrings[i] = $"{ModuleApiDefine}={apiDefinition}{spacer}{autoRTFMDisable}";
				_moduleNonAttributedApiDefinitionStrings[i] = $"{ModuleNonAttributedDefine}={apiDefinition}";
			}
		}

		/// <summary>
		/// Returns the source directories "owned" by the module.
		/// These are used to apply the module's AutoRTFM default mode to definitions in files
		/// under these directories.
		/// Not all of them need exist.
		/// </summary>
		public virtual IEnumerable<DirectoryReference> GetModuleOwnedDirectories()
		{
			foreach (DirectoryItem moduleDir in ModuleDirectories)
			{
				yield return moduleDir.Location;
			}
			yield return IntermediateDirectory;
			yield return IntermediateDirectoryNoArch;
		}

		/// <summary>
		/// Every module whose headers this module's translation units can include, including its transitive
		/// dependencies.
		/// </summary>
		public IReadOnlyCollection<UEBuildModule> GetModulesInPrivateCompileEnvironment()
		{
			// Referenced only for its include paths, so it has no private dependency lists to walk and no
			// translation units that would ask.
			if (PrivateDependencyModules == null || PrivateIncludePathModules == null)
			{
				return [];
			}

			Dictionary<UEBuildModule, bool> moduleToIncludePathsOnlyFlag = [];
			FindModulesInPrivateCompileEnvironment(moduleToIncludePathsOnlyFlag);
			return moduleToIncludePathsOnlyFlag.Keys;
		}

		/// <summary>
		/// Log a warning or throw an error message
		/// </summary>
		/// <param name="logger"></param>
		/// <param name="level"></param>
		/// <param name="format"></param>
		/// <param name="args"></param>
		static void LogWarningOrThrowError(ILogger logger, WarningLevel level, string format, params object[] args)
		{
			if (level == WarningLevel.Error)
			{
				throw new BuildException(format, args);
			}
			else if (level == WarningLevel.Warning)
			{
				logger.LogWarning("{Message}", String.Format(format, args));
			}
		}

		/// <summary>
		/// Determines if a file is part of the given module
		/// </summary>
		/// <param name="location">Path to the file</param>
		/// <returns>True if the file is part of this module</returns>
		public virtual bool ContainsFile(FileReference location)
		{
			return ModuleDirectories.Any(x => location.IsUnderDirectory(x.Location));
		}

		/// <summary>
		/// Returns a list of this module's dependencies.
		/// </summary>
		/// <returns>An enumerable containing the dependencies of the module.</returns>
		public HashSet<UEBuildModule> GetDependencies(bool withIncludePathModules, bool withDynamicallyLoadedModules)
		{
			HashSet<UEBuildModule> modules = [];
			modules.UnionWith(PublicDependencyModules ?? []);
			modules.UnionWith(PrivateDependencyModules ?? []);
			if (withIncludePathModules)
			{
				modules.UnionWith(PublicIncludePathModules ?? []);
				modules.UnionWith(PrivateIncludePathModules ?? []);
			}
			if (withDynamicallyLoadedModules)
			{
				modules.UnionWith(DynamicallyLoadedModules ?? []);
			}
			return modules;
		}

		/// <summary>
		/// Returns a list of this module's frameworks.
		/// </summary>
		/// <returns>A List containing the frameworks this module requires.</returns>
		public List<string> GetPublicFrameworks()
		{
			return [.. PublicFrameworks];
		}

		/// <summary>
		/// Returns a list of this module's immediate dependencies.
		/// </summary>
		/// <returns>An enumerable containing the dependencies of the module.</returns>
		public IEnumerable<UEBuildModule> GetDirectDependencyModules()
		{
			return [
				.. PublicDependencyModules ?? [],
				.. PrivateDependencyModules ?? [],
				.. DynamicallyLoadedModules ?? []
			];
		}

		/// <summary>
		/// Converts an optional string list parameter to a well-defined hash set.
		/// </summary>
		protected HashSet<DirectoryReference> CreateDirectoryHashSet(List<string> inEnumerableStrings)
		{
			HashSet<DirectoryReference> directories = new (inEnumerableStrings.Count);
			foreach (string inputString in inEnumerableStrings)
			{
				DirectoryReference dir = new(ExpandPathVariables(inputString, null, null));
				if (DirectoryLookupCache.DirectoryExists(dir))
				{
					directories.Add(dir);
				}
				else
				{
					Log.TraceWarningTask(RulesFile, $"Referenced directory '{dir}' does not exist.");
				}
			}
			return directories;
		}

		/// <summary>
		/// Converts an optional string list parameter to a well-defined hash set.
		/// </summary>
		protected HashSet<string> HashSetFromOptionalEnumerableStringParameter(IEnumerable<string> inEnumerableStrings)
		{
			_ = inEnumerableStrings.TryGetNonEnumeratedCount(out int estimatedCount);
			HashSet<string> hashSet = new(estimatedCount);
			foreach (string s in inEnumerableStrings.Where(str => !String.IsNullOrWhiteSpace(str)))
			{
				hashSet.Add(ExpandPathVariables(s, null, null));
			}
			return hashSet;
		}

		/// <summary>
		/// Determines whether this module has a circular dependency on the given module
		/// </summary>
		public bool HasCircularDependencyOn(UEBuildModule module)
		{
			return Rules.CircularlyReferencedDependentModules.Contains(module.Name);
		}

		/// <summary>
		/// Add precompile build products from this module to the target
		/// </summary>
		/// <param name="toolChain"></param>
		/// <param name="buildProducts"></param>
		public virtual void GetBuildProducts(UEToolChain toolChain, Dictionary<FileReference, BuildProductType> buildProducts)
		{
			if (Rules.bPrecompile)
			{
				foreach (FileItem natvisSourceFile in NatvisFiles)
				{
					FileItem? item = toolChain.LinkDebuggerVisualizer(natvisSourceFile, IntermediateDirectory);
					if (item != null)
					{
						buildProducts.Add(item.Location, BuildProductType.BuildResource);
					}
				}
			}
		}

		/// <summary>
		/// Enumerates additional build products which may be produced by this module. Some platforms (eg. Mac, Linux) can link directly against .so/.dylibs, but they 
		/// are also copied to the output folder by the toolchain.
		/// </summary>
		/// <param name="libraries">List to which libraries required by this module are added</param>
		/// <param name="bundleResources">List of bundle resources required by this module</param>
		public void GatherAdditionalResources(List<string> libraries, List<UEBuildBundleResource> bundleResources)
		{
			libraries.AddRange(PublicLibraries.Select(x => x.FullName));
			libraries.AddRange(PublicSystemLibraries);
			bundleResources.AddRange(PublicAdditionalBundleResources);
		}

		/// <summary>
		/// Determines the distribution level of a module based on its directory and includes.
		/// </summary>
		/// <param name="rootDirectories">The set of additional paths to check, if available</param>
		/// <returns>Map of the restricted folder types to the first found instance</returns>
		public Dictionary<RestrictedFolder, DirectoryReference> FindRestrictedFolderReferences(List<DirectoryReference> rootDirectories)
		{
			Dictionary<RestrictedFolder, DirectoryReference> references = [];
			if (!Rules.bLegalToDistributeObjectCode)
			{
				// Find all the directories that this module references
				HashSet<DirectoryReference> referencedDirs = [];
				GetReferencedDirectories(referencedDirs);

				// Remove all the allow listed folders
				referencedDirs.ExceptWith(_restrictedFoldersAllowList);
				referencedDirs.ExceptWith(PublicDependencyModules!.SelectMany(x => x._restrictedFoldersAllowList));
				referencedDirs.ExceptWith(PrivateDependencyModules!.SelectMany(x => x._restrictedFoldersAllowList));

				// Add flags for each of them
				foreach (DirectoryReference referencedDir in referencedDirs)
				{
					// Find the base directory containing this reference
					DirectoryReference? baseDir = rootDirectories.FirstOrDefault(x => referencedDir.IsUnderDirectory(x));
					// @todo platplug does this need to check platform extension engine directories? what are ReferencedDir's here?
					if (baseDir == null)
					{
						continue;
					}

					// Add references to each of the restricted folders
					List<RestrictedFolder> folders = RestrictedFolders.FindRestrictedFolders(baseDir, referencedDir);
					foreach (RestrictedFolder folder in folders)
					{
						references.TryAdd(folder, referencedDir);
					}
				}
			}
			return references;
		}

		/// <summary>
		/// Finds all the directories that this folder references when building
		/// </summary>
		/// <param name="directories">Set of directories to add to</param>
		protected virtual void GetReferencedDirectories(HashSet<DirectoryReference> directories)
		{
			directories.Add(ModuleDirectory);

			foreach (DirectoryReference publicIncludePath in PublicIncludePaths)
			{
				directories.Add(publicIncludePath);
			}
			foreach (DirectoryReference internalIncludePath in InternalIncludePaths)
			{
				directories.Add(internalIncludePath);
			}
			foreach (DirectoryReference privateIncludePath in PrivateIncludePaths)
			{
				directories.Add(privateIncludePath);
			}
			foreach (DirectoryReference publicSystemIncludePath in PublicSystemIncludePaths)
			{
				directories.Add(publicSystemIncludePath);
			}
			foreach (DirectoryReference publicSystemLibraryPath in PublicSystemLibraryPaths)
			{
				directories.Add(publicSystemLibraryPath);
			}
		}

		/// <summary>
		/// Find all the modules which affect the private compile environment.
		/// </summary>
		/// <param name="moduleToIncludePathsOnlyFlag"></param>
		protected void FindModulesInPrivateCompileEnvironment(Dictionary<UEBuildModule, bool> moduleToIncludePathsOnlyFlag)
		{
			// Add in all the modules that are only in the private compile environment
			foreach (UEBuildModule privateDependencyModule in PrivateDependencyModules!)
			{
				privateDependencyModule.FindModulesInPublicCompileEnvironment(moduleToIncludePathsOnlyFlag);
			}
			foreach (UEBuildModule privateIncludePathModule in PrivateIncludePathModules!)
			{
				privateIncludePathModule.FindIncludePathModulesInPublicCompileEnvironment(moduleToIncludePathsOnlyFlag);
			}

			// Add the modules in the public compile environment
			FindModulesInPublicCompileEnvironment(moduleToIncludePathsOnlyFlag);
		}

		/// <summary>
		/// Find all the modules which affect the public compile environment. 
		/// </summary>
		/// <param name="moduleToIncludePathsOnlyFlag"></param>
		protected void FindModulesInPublicCompileEnvironment(Dictionary<UEBuildModule, bool> moduleToIncludePathsOnlyFlag)
		{
			//
			bool moduleIncludePathsOnly;
			if (moduleToIncludePathsOnlyFlag.TryGetValue(this, out moduleIncludePathsOnly) && !moduleIncludePathsOnly)
			{
				return;
			}

			moduleToIncludePathsOnlyFlag[this] = false;

			foreach (UEBuildModule dependencyModule in PublicDependencyModules!)
			{
				dependencyModule.FindModulesInPublicCompileEnvironment(moduleToIncludePathsOnlyFlag);
			}

			// Now add an include paths from modules with header files that we need access to, but won't necessarily be importing
			foreach (UEBuildModule includePathModule in PublicIncludePathModules!)
			{
				includePathModule.FindIncludePathModulesInPublicCompileEnvironment(moduleToIncludePathsOnlyFlag);
			}
		}

		/// <summary>
		/// Find all the modules which affect the public compile environment. Searches through 
		/// </summary>
		/// <param name="moduleToIncludePathsOnlyFlag"></param>
		protected void FindIncludePathModulesInPublicCompileEnvironment(Dictionary<UEBuildModule, bool> moduleToIncludePathsOnlyFlag)
		{
			// Add this module to the list
			if (moduleToIncludePathsOnlyFlag.TryAdd(this, true))
			{
				// Include any of its public include path modules in the compile environment too
				foreach (UEBuildModule includePathModule in PublicIncludePathModules!)
				{
					includePathModule.FindIncludePathModulesInPublicCompileEnvironment(moduleToIncludePathsOnlyFlag);
				}
			}
		}

		private static void AddIncludePaths(HashSet<DirectoryReference> includePaths, HashSet<DirectoryReference> includePathsToAdd)
		{
			// Need to check whether directories exist to avoid bloating compiler command line with generated code directories
			includePaths.UnionWith(includePathsToAdd);
		}

		/// <summary>
		/// Trims whitespace from a definition to match strict rules which does not allow space before and after '='.
		/// </summary>
		/// <param name="def"></param>
		/// <returns>Trimmed string, or the current instance if unchanged</returns>
		private static string TrimDefinition(string def)
		{
			int indexOfAssign = def.IndexOf('=', StringComparison.Ordinal);
			if (indexOfAssign != -1)
			{
				ReadOnlySpan<char> defSpan = def.AsSpan();
				ReadOnlySpan<char> name = defSpan[..indexOfAssign];
				ReadOnlySpan<char> nameTrim = name.Trim();
				ReadOnlySpan<char> value = defSpan[(indexOfAssign + 1)..];
				ReadOnlySpan<char> valueTrim = value.Trim();
				return name.Length != nameTrim.Length || value.Length != valueTrim.Length
					? $"{nameTrim}={valueTrim}"
					: def;
			}
			return def.Trim();
		}

		/// <summary>
		/// Add definitions from source to target. TrimDefinition is called in the constructor to match strict rules which does not allow space before and after '='.
		/// </summary>
		protected static void AddDefinitions(List<string> target, HashSet<string> source)
		{
			target.AddRange(source);
		}

		/// <summary>
		/// Sets up the environment for compiling any module that includes the public interface of this module.
		/// </summary>
		public virtual void AddModuleToCompileEnvironment(
			UEBuildModule? sourceModule,
			UEBuildBinary? sourceBinary,
			HashSet<DirectoryReference> includePaths,
			HashSet<DirectoryReference> systemIncludePaths,
			HashSet<DirectoryReference> moduleInterfacePaths,
			List<string> definitions,
			List<UEBuildFramework> additionalFrameworks,
			HashSet<FileItem> autoRTFMExternalMappingFiles,
			List<FileItem> additionalPrerequisites,
			bool legacyPublicIncludePaths,
			bool legacyParentIncludePaths
			)
		{
			// Add this module's public include paths and definitions
			AddIncludePaths(includePaths, PublicIncludePaths);

			// Add the module's parent directory to the include path, so we can root #includes from generated source files to it. Not recommended (Use BuildSetting.V3 or later)
			if (legacyParentIncludePaths)
			{
				AddIncludePaths(includePaths, LegacyParentIncludePaths);
				includePaths.Add(ModuleDirectory.ParentDirectory!);
			}

			// Add this module's legacy public include paths. Not recommended (Use BuildSetting.V2 or later)
			if (legacyPublicIncludePaths)
			{
				AddIncludePaths(includePaths, LegacyPublicIncludePaths);
			}

			// Add this module's internal include paths, only if the scope is the same as the SourceModule's scope or if the source module is an engine module
			if (sourceModule != null && (Rules.Context.Scope == sourceModule.Rules.Context.Scope || sourceModule.Rules.bTreatAsEngineModule))
			{
				AddIncludePaths(includePaths, InternalIncludePaths);
			}

			// Add this module's public system include paths
			systemIncludePaths.UnionWith(PublicSystemIncludePaths);

			// Add this module's public definitions
			AddDefinitions(definitions, PublicDefinitions);

			if (Rules.Type == ModuleRules.ModuleType.CPlusPlus)
			{
				int apiDefinitionIndex = 0;

				if (Rules.Target.LinkType == TargetLinkType.Monolithic)
				{
					if (Rules.Target.bShouldCompileAsDLL && (Rules.Target.bHasExports || Rules.ModuleSymbolVisibility == ModuleRules.SymbolVisibility.VisibileForDll))
					{
						apiDefinitionIndex = 1;
					}
				}
				else if (Binary == null || (Rules.Target.bMergeModules ? (sourceBinary == null || sourceModule != this) : sourceBinary != Binary))
				{
					apiDefinitionIndex = 2;
				}
				else if (!(!Binary.AllowExports || Rules.Target.bMergeModules)
					|| (Rules.Target.bMergeModules && Rules.ModuleSymbolVisibility == ModuleRules.SymbolVisibility.VisibileForDll))
				{
					apiDefinitionIndex = 1;
				}

				// Add the import or export declaration for the module
				definitions.Add(_moduleApiDefinitionStrings[apiDefinitionIndex]);
				definitions.Add(_moduleNonAttributedApiDefinitionStrings[apiDefinitionIndex]);
			}

			// Add the additional frameworks so that the compiler can know about their #include paths
			additionalFrameworks.AddRange(PublicAdditionalFrameworks);

			// Add any generated type library headers
			if (Rules.TypeLibraries.Count > 0)
			{
				includePaths.Add(IntermediateDirectory);
				foreach (ModuleRules.TypeLibrary typeLibrary in Rules.TypeLibraries)
				{
					additionalPrerequisites.Add(FileItem.GetItemByFileReference(FileReference.Combine(IntermediateDirectory, typeLibrary.Header)));
					if (!String.IsNullOrEmpty(typeLibrary.Include))
					{
						additionalPrerequisites.Add(FileItem.GetItemByFileReference(FileReference.Combine(IntermediateDirectory, typeLibrary.Include)));
					}
				}
			}

			autoRTFMExternalMappingFiles.UnionWith(PublicAutoRTFMExternalMappingFiles);
		}

		/// <summary>
		/// Sets up the environment for compiling this module.
		/// </summary>
		protected virtual void SetupPrivateCompileEnvironment(
			HashSet<DirectoryReference> includePaths,
			HashSet<DirectoryReference> systemIncludePaths,
			HashSet<DirectoryReference> moduleInterfacePaths,
			List<string> definitions,
			List<UEBuildFramework> additionalFrameworks,
			HashSet<FileItem> autoRTFMExternalMappingFiles,
			List<FileItem> additionalPrerequisites,
			bool withLegacyPublicIncludePaths,
			bool withLegacyParentIncludePaths
			)
		{
			// Add this module's private include paths and definitions.
			includePaths.UnionWith(PrivateIncludePaths);

			// Find all the modules that are part of the public compile environment for this module.
			Dictionary<UEBuildModule, bool> moduleToIncludePathsOnlyFlag = [];
			FindModulesInPrivateCompileEnvironment(moduleToIncludePathsOnlyFlag);

			// Now set up the compile environment for the modules in the original order that we encountered them
			foreach (UEBuildModule module in moduleToIncludePathsOnlyFlag.Keys)
			{
				module.AddModuleToCompileEnvironment(this, Binary, includePaths, systemIncludePaths, moduleInterfacePaths, definitions, additionalFrameworks, autoRTFMExternalMappingFiles, additionalPrerequisites, withLegacyPublicIncludePaths, withLegacyParentIncludePaths);
			}
		}

		/// <summary>
		/// Expand path variables within the context of this module
		/// </summary>
		/// <param name="path">Path to expand variables within</param>
		/// <param name="binaryOutputDir">Directory containing the binary that links this module. May be mull.</param>
		/// <param name="targetOutputDir">Directory containing the output executable. May be null.</param>
		/// <returns>The path with variables expanded</returns>
		public string ExpandPathVariables(string path, DirectoryReference? binaryOutputDir, DirectoryReference? targetOutputDir)
		{
			if (path.StartsWith("$(", StringComparison.Ordinal))
			{
				int startIdx = 2;
				for (int endIdx = startIdx; endIdx < path.Length; endIdx++)
				{
					if (path[endIdx] == ')')
					{
						if (MatchVariableName(path, startIdx, endIdx, "EngineDir"))
						{
							path = Unreal.EngineDirectory + path.Substring(endIdx + 1);
						}
						else if (MatchVariableName(path, startIdx, endIdx, "ProjectDir"))
						{
							if (Rules.Target.ProjectFile == null)
							{
								path = Unreal.EngineDirectory + path.Substring(endIdx + 1);
							}
							else
							{
								path = Rules.Target.ProjectFile.Directory + path.Substring(endIdx + 1);
							}
						}
						else if (MatchVariableName(path, startIdx, endIdx, "ModuleDir"))
						{
							path = String.Concat(Rules.ModuleDirectory, path.AsSpan(endIdx + 1));
						}
						else if (MatchVariableName(path, startIdx, endIdx, "PluginDir"))
						{
							path = String.Concat(Rules.PluginDirectory, path.AsSpan(endIdx + 1));
						}
						else if (binaryOutputDir != null && MatchVariableName(path, startIdx, endIdx, "BinaryOutputDir"))
						{
							path = String.Concat(binaryOutputDir.FullName, path.AsSpan(endIdx + 1));
						}
						else if (targetOutputDir != null && MatchVariableName(path, startIdx, endIdx, "TargetOutputDir"))
						{
							path = String.Concat(targetOutputDir.FullName, path.AsSpan(endIdx + 1));
						}
						else
						{
							string name = path.Substring(startIdx, endIdx - startIdx);
							string? value = Environment.GetEnvironmentVariable(name);
							if (String.IsNullOrEmpty(value))
							{
								throw new BuildException("Environment variable '{0}' is not defined (referenced by {1})", name, Rules.File);
							}
							path = String.Concat(value, path.AsSpan(endIdx + 1));
						}
						break;
					}
				}
			}
			return path;
		}

		/// <summary>
		/// Match a variable name within a path
		/// </summary>
		/// <param name="path">The path variable</param>
		/// <param name="startIdx">Start index of the substring to match</param>
		/// <param name="endIdx">End index of the substring to match</param>
		/// <param name="name">Variable name to compare against</param>
		/// <returns>True if the variable name matches</returns>
		private static bool MatchVariableName(string path, int startIdx, int endIdx, string name)
		{
			return name.Length == endIdx - startIdx && String.Compare(path, startIdx, name, 0, endIdx - startIdx, StringComparison.Ordinal) == 0;
		}

		/// <summary>
		/// Expand path variables within the context of this module
		/// </summary>
		/// <param name="paths">Path to expand variables within</param>
		/// <param name="binaryDir">Directory containing the binary that links this module. May be mull.</param>
		/// <param name="exeDir">Directory containing the output executable. May be null.</param>
		/// <returns>The path with variables expanded</returns>
		private IEnumerable<string> ExpandPathVariables(IEnumerable<string> paths, DirectoryReference? binaryDir, DirectoryReference? exeDir)
		{
			foreach (string path in paths)
			{
				yield return ExpandPathVariables(path, binaryDir, exeDir);
			}
		}

		/// <summary>
		/// Sets up the environment for linking any module that includes the public interface of this module.
		/// </summary>
		protected virtual void SetupPublicLinkEnvironment(
			UEBuildBinary? sourceBinary,
			List<FileReference> libraries,
			List<DirectoryReference> systemLibraryPaths,
			List<string> systemLibraries,
			List<string> runtimeLibraryPaths,
			List<string> frameworks,
			List<string> weakFrameworks,
			List<UEBuildFramework> additionalFrameworks,
			List<UEBuildBundleResource> additionalBundleResources,
			List<string> delayLoadDLLs,
			List<UEBuildBinary> binaryDependencies,
			Dictionary<string, HashSet<UnrealArch>> dependenciesToSkip,
			HashSet<UEBuildModule> visitedModules,
			DirectoryReference exeDir,
			CppRootPaths rootPaths,
			ILogger logger
			)
		{
			// There may be circular dependencies in compile dependencies, so we need to avoid reentrance.
			if (visitedModules.Add(this))
			{
				// Add this module's binary to the binary dependencies.
				if (Binary != null
					&& Binary != sourceBinary
					&& !binaryDependencies.Contains(Binary))
				{
					binaryDependencies.Add(Binary);
				}

				rootPaths.AddExtraPath(Rules.ExtraRootPath);

				// If this module belongs to a static library that we are not currently building, recursively add the link environment settings for all of its dependencies too.
				// Keep doing this until we reach a module that is not part of a static library (or external module, since they have no associated binary).
				// Static libraries do not contain the symbols for their dependencies, so we need to recursively gather them to be linked into other binary types.
				bool isBuildingAStaticLibrary = (sourceBinary != null && sourceBinary.Type == UEBuildBinaryType.StaticLibrary);
				bool isModuleBinaryAStaticLibrary = (Binary != null && Binary.Type == UEBuildBinaryType.StaticLibrary);
				if (!isBuildingAStaticLibrary && isModuleBinaryAStaticLibrary)
				{
					// Gather all dependencies and recursively call SetupPublicLinkEnvironmnet
					foreach (UEBuildModule dependencyModule in PrivateDependencyModules!.Concat(PublicDependencyModules!))
					{
						bool isExternalModule = (dependencyModule as UEBuildModuleExternal != null);
						bool isInStaticLibrary = (dependencyModule.Binary != null && dependencyModule.Binary.Type == UEBuildBinaryType.StaticLibrary);
						if (isExternalModule || isInStaticLibrary)
						{
							dependencyModule.SetupPublicLinkEnvironment(sourceBinary, libraries, systemLibraryPaths, systemLibraries, runtimeLibraryPaths, frameworks, weakFrameworks,
								additionalFrameworks, additionalBundleResources, delayLoadDLLs, binaryDependencies, dependenciesToSkip, visitedModules, exeDir, rootPaths, logger);
						}
					}
				}

				// Compatibility escape hatch: forward selected public dependencies to binaries that link against this module.
				if (Binary != sourceBinary && Rules.PublicLinkDependencyModuleNames.Count > 0)
				{
					foreach (UEBuildModule dependencyModule in PublicDependencyModules!)
					{
						if (Rules.PublicLinkDependencyModuleNames.Contains(dependencyModule.Name))
						{
							dependencyModule.SetupPublicLinkEnvironment(sourceBinary, libraries, systemLibraryPaths, systemLibraries, runtimeLibraryPaths, frameworks, weakFrameworks,
								additionalFrameworks, additionalBundleResources, delayLoadDLLs, binaryDependencies, dependenciesToSkip, visitedModules, exeDir, rootPaths, logger);
						}
					}
				}

				// Add this module's public include library paths and additional libraries.
				libraries.AddRange(PublicLibraries);
				systemLibraryPaths.AddRange(PublicSystemLibraryPaths);
				systemLibraries.AddRange(PublicSystemLibraries);
				runtimeLibraryPaths.AddRange(ExpandPathVariables(Rules.PublicRuntimeLibraryPaths, sourceBinary?.OutputDir, exeDir));
				frameworks.AddRange(PublicFrameworks);
				weakFrameworks.AddRange(PublicWeakFrameworks);
				additionalBundleResources.AddRange(PublicAdditionalBundleResources);
				additionalFrameworks.AddRange(PublicAdditionalFrameworks);
				delayLoadDLLs.AddRange(PublicDelayLoadDLLs);

				// merge in to the outgoing dictionary
				lock (DependenciesToSkipPerArchitecture)
				{
					foreach (KeyValuePair<string, List<UnrealArch>> pair in DependenciesToSkipPerArchitecture)
					{
						dependenciesToSkip[pair.Key] = dependenciesToSkip.TryGetValue(pair.Key, out HashSet<UnrealArch>? existing) ? [.. existing.Union(pair.Value)] : [.. pair.Value];
					}
				}
			}
		}

		/// <summary>
		/// Sets up the environment for linking this module.
		/// </summary>
		public virtual void SetupPrivateLinkEnvironment(
			UEBuildBinary sourceBinary,
			LinkEnvironment linkEnvironment,
			List<UEBuildBinary> binaryDependencies,
			HashSet<UEBuildModule> visitedModules,
			DirectoryReference exeDir,
			ILogger logger
			)
		{
			// Add the private rpaths
			linkEnvironment.RuntimeLibraryPaths.AddRange(ExpandPathVariables(Rules.PrivateRuntimeLibraryPaths, sourceBinary.OutputDir, exeDir));

			// Allow the module's public dependencies to add library paths and additional libraries to the link environment.
			SetupPublicLinkEnvironment(sourceBinary, linkEnvironment.Libraries, linkEnvironment.SystemLibraryPaths, linkEnvironment.SystemLibraries, linkEnvironment.RuntimeLibraryPaths, linkEnvironment.Frameworks, linkEnvironment.WeakFrameworks,
				linkEnvironment.AdditionalFrameworks, linkEnvironment.AdditionalBundleResources, linkEnvironment.DelayLoadDLLs, binaryDependencies, linkEnvironment.DependenciesToSkipPerArchitecture, visitedModules, exeDir, linkEnvironment.RootPaths, logger);

			// Also allow the module's public and private dependencies to modify the link environment.
			foreach (UEBuildModule dependencyModule in PrivateDependencyModules!.Concat(PublicDependencyModules!))
			{
				dependencyModule.SetupPublicLinkEnvironment(sourceBinary, linkEnvironment.Libraries, linkEnvironment.SystemLibraryPaths, linkEnvironment.SystemLibraries, linkEnvironment.RuntimeLibraryPaths, linkEnvironment.Frameworks, linkEnvironment.WeakFrameworks,
					linkEnvironment.AdditionalFrameworks, linkEnvironment.AdditionalBundleResources, linkEnvironment.DelayLoadDLLs, binaryDependencies, linkEnvironment.DependenciesToSkipPerArchitecture, visitedModules, exeDir, linkEnvironment.RootPaths, logger);
			}

			// Add all the additional properties
			linkEnvironment.AdditionalProperties.AddRange(Rules.AdditionalPropertiesForReceipt.Inner);

			// this is a link-time property that needs to be accumulated (if any modules contributing to this module is ignoring, all are ignoring)
			linkEnvironment.IgnoreUnresolvedSymbols |= Rules.bIgnoreUnresolvedSymbols;
		}

		/// <summary>
		/// Merges the project root paths into the root paths of a compile environment for this module if the build environment is unique, or if the module's intermediate directory or one of its include paths is under one of them
		/// </summary>
		/// <param name="compileEnvironment">The compile environment to merge the project root paths into</param>
		/// <param name="includePaths">The include paths the module compiles with</param>
		protected void AddProjectRootPaths(CppCompileEnvironment compileEnvironment, IEnumerable<DirectoryReference> includePaths)
		{
			// Project root paths should only be added if the module needs them, to prevent violating shared environment actions
			if (!compileEnvironment.UseSharedBuildEnvironment || compileEnvironment.ProjectRootPaths.Any(x => IntermediateDirectory.IsUnderDirectory(x.local) || includePaths.Any(y => y.IsUnderDirectory(x.local))))
			{
				compileEnvironment.RootPaths.Merge(compileEnvironment.ProjectRootPaths);
			}
		}

		/// <summary>
		/// Compiles the module, and returns a list of files output by the compiler.
		/// </summary>
		public virtual List<FileItem> Compile(ReadOnlyTargetRules target, UEToolChain toolChain, CppCompileEnvironment compileEnvironment, ISourceFileWorkingSet workingSet, IActionGraphBuilder graph, ILogger logger)
		{
			if (Rules.TypeLibraries.Count == 0)
			{
				return [];
			}

			CppCompileEnvironment moduleCompileEnvironment = new(compileEnvironment);
			IEnumerable<DirectoryReference> allIncludePaths = [.. moduleCompileEnvironment.UserIncludePaths, .. moduleCompileEnvironment.SystemIncludePaths];
			AddProjectRootPaths(moduleCompileEnvironment, allIncludePaths);

			moduleCompileEnvironment.RootPaths.AddExtraPath(Rules.ExtraRootPath);
			moduleCompileEnvironment.RootPaths.AddExtraPath(("System32", Environment.SystemDirectory)); // Needed for cmd.exe

			// Generate type libraries for Windows
			foreach (ModuleRules.TypeLibrary typeLibrary in Rules.TypeLibraries)
			{
				FileReference outputFile = FileReference.Combine(IntermediateDirectory, typeLibrary.Header);
				FileReference? outputInclude = typeLibrary.Include != null ? FileReference.Combine(IntermediateDirectory, typeLibrary.Include) : null;
				toolChain.GenerateTypeLibraryHeader(moduleCompileEnvironment, typeLibrary, outputFile, outputInclude, graph);
			}

			return [];
		}

		public IEnumerable<FileItem> CopyDebuggerVisualizers(UEToolChain toolChain, IActionGraphBuilder graph)
		{
			List<FileItem> results = [];
			foreach (FileItem natvisSourceFile in NatvisFiles)
			{
				FileItem? item = toolChain.CopyDebuggerVisualizer(natvisSourceFile, IntermediateDirectory, graph);
				if (item != null)
				{
					results.Add(item);
				}
			}
			return results;
		}

		public void LinkDebuggerVisualizers(List<FileItem> outFiles, UEToolChain toolChain)
		{
			foreach (FileItem natvisSourceFile in NatvisFiles)
			{
				FileItem? item = toolChain.LinkDebuggerVisualizer(natvisSourceFile, IntermediateDirectory);
				if (item != null)
				{
					outFiles.Add(item);
				}
			}
		}

		// Object interface.
		public override string ToString()
		{
			return Name;
		}

		/// <summary>
		/// Finds the modules referenced by this module which have not yet been bound to a binary
		/// </summary>
		/// <returns>List of unbound modules</returns>
		public List<UEBuildModule> GetUnboundReferences()
		{
			List<UEBuildModule> modules = [.. PrivateDependencyModules!.Where(x => x.Binary == null), .. PublicDependencyModules!.Where(x => x.Binary == null)];
			return modules;
		}

		/// <summary>
		/// Gets all of the modules referenced by this module
		/// </summary>
		/// <param name="referencedModules">Hash of all referenced modules with their addition index.</param>
		/// <param name="ignoreReferencedModules">Hashset used to ignore modules which are already added to the list</param>
		/// <param name="includeDynamicallyLoaded">True if dynamically loaded modules (and all of their dependent modules) should be included.</param>
		/// <param name="forceCircular">True if circular dependencies should be processed</param>
		/// <param name="onlyDirectDependencies">True to return only this module's direct dependencies</param>
		public void GetAllDependencyModules(List<UEBuildModule> referencedModules, HashSet<UEBuildModule> ignoreReferencedModules, bool includeDynamicallyLoaded, bool forceCircular, bool onlyDirectDependencies)
		{
			Stack<UEBuildModule> stack = new();
			stack.Push(this);

			void QueueReferencedModules(List<UEBuildModule> modules)
			{
				foreach (UEBuildModule dependencyModule in modules)
				{
					// Don't follow circular back-references!
					if (forceCircular || !HasCircularDependencyOn(dependencyModule))
					{
						if (ignoreReferencedModules.Add(dependencyModule))
						{
							if (!onlyDirectDependencies)
							{
								stack.Push(dependencyModule);
							}

							referencedModules.Add(dependencyModule);
						}
					}
				}
			}

			while (stack.Count != 0)
			{
				UEBuildModule module = stack.Pop();

				QueueReferencedModules(module.PrivateDependencyModules!);
				QueueReferencedModules(module.PublicDependencyModules!);
				if (includeDynamicallyLoaded)
				{
					QueueReferencedModules(module.DynamicallyLoadedModules!);
				}
			}
		}

		/// <summary>
		/// Gathers all the module dependencies a PCH would have
		/// </summary>
		/// <param name="outReferenced">The collected modules</param>
		/// <param name="includePrivateModules">Whether to include private modules.</param>
		public void GetAllDependencyModulesForPCH(HashSet<UEBuildModule> outReferenced, bool includePrivateModules)
		{
			using ObjectPooled<HashSet<UEBuildModule>> rented = HashSetPool<UEBuildModule>.Rent();
			HashSet<UEBuildModule> ignoreReferencedModules = rented.Value;
			ignoreReferencedModules.Add(this);
			InternalGetAllDependencyModulesForPCH(outReferenced, ignoreReferencedModules, includePrivateModules);
		}

		/// <summary>
		/// Internal function that gathers all the module dependencies a PCH would have
		/// </summary>
		/// <param name="referencedModules">Hash of all referenced modules with their addition index.</param>
		/// <param name="ignoreReferencedModules">Hashset used to ignore modules which are already added to the list</param>
		/// <param name="includePrivateModules">Whether to include private modules.</param>
		private void InternalGetAllDependencyModulesForPCH(HashSet<UEBuildModule> referencedModules, HashSet<UEBuildModule> ignoreReferencedModules, bool includePrivateModules)
		{
			//HashSet<UEBuildModule> AllDependencyModules = new(
			//	((bIncludePrivateModules && PrivateDependencyModules != null) ? PrivateDependencyModules.Count : 0) +
			//	(PublicDependencyModules != null ? PublicDependencyModules.Count : 0) +
			//	(PublicIncludePathModules != null ? PublicIncludePathModules!.Count : 0)
			//	);

			using ObjectPooled<HashSet<UEBuildModule>> rented = HashSetPool<UEBuildModule>.Rent(((includePrivateModules && PrivateDependencyModules != null) ? PrivateDependencyModules.Count : 0) +
				(PublicDependencyModules != null ? PublicDependencyModules.Count : 0) +
				(PublicIncludePathModules != null ? PublicIncludePathModules!.Count : 0));
			HashSet<UEBuildModule> allDependencyModules = rented.Value;

			if (includePrivateModules && PrivateDependencyModules != null)
			{
				allDependencyModules.UnionWith(PrivateDependencyModules);
			}
			if (PublicDependencyModules != null)
			{
				allDependencyModules.UnionWith(PublicDependencyModules!);
			}
			if (PublicIncludePathModules != null)
			{
				allDependencyModules.UnionWith(PublicIncludePathModules);
			}

			foreach (UEBuildModule dependencyModule in allDependencyModules)
			{
				// Don't follow circular back-references!
				if (!HasCircularDependencyOn(dependencyModule))
				{
					if (ignoreReferencedModules.Add(dependencyModule))
					{
						// Recurse into dependent modules first
						dependencyModule.InternalGetAllDependencyModulesForPCH(referencedModules, ignoreReferencedModules, false);

						referencedModules.Add(dependencyModule);
					}
				}
			}
		}

		public delegate UEBuildModule CreateModuleDelegate(string name, ReferenceChain referenceChain);

		/// <summary>
		/// Creates all the modules required for this target
		/// </summary>
		/// <param name="createModule">Delegate to create a module with a given name</param>
		/// <param name="referenceChain">Chain of references before reaching this module</param>
		/// <param name="logger">Logger for output</param>
		public void RecursivelyCreateModules(CreateModuleDelegate createModule, ReferenceChain referenceChain, ILogger logger)
		{
			// Name of this reference
			string thisRefName = (RulesFile == null) ? Name : RulesFile.GetFileName();

			// Set the reference chain for anything referenced by this module
			ReferenceChain moduleReferenceChain = referenceChain.Add(thisRefName);

			// Check if this module is invalid for the current target, based on Module attributes
			WarningLevel moduleUnsupportedWarningLevel = CppCompileWarnings.GetRulesValidationLevel(Rules.CppCompileWarningSettings.ModuleUnsupportedWarningLevel, Rules.Target, Rules);
			if (moduleUnsupportedWarningLevel != WarningLevel.Off)
			{
				if (!ModuleRules.IsValidForTarget(Rules, Rules.Target, out string? invalidReason))
				{
					if (moduleUnsupportedWarningLevel == WarningLevel.Warning)
					{
						logger.LogWarning("Warning: Referenced module '{Module}' not supported '{InvalidReason}' via {ReferenceChain}", thisRefName, invalidReason, moduleReferenceChain.Format());
					}
					else if (moduleUnsupportedWarningLevel == WarningLevel.Error)
					{
						logger.LogError("Error: Referenced module '{Module}' not supported '{InvalidReason}' via {ReferenceChain}", thisRefName, invalidReason, moduleReferenceChain.Format());
						_loggedUnsupportedError = true;
					}
				}
			}

			// Check if this module is invalid for the current target, based on Plugin attributes
			WarningLevel pluginModuleUnsupportedWarningLevel = CppCompileWarnings.GetRulesValidationLevel(Rules.CppCompileWarningSettings.PluginModuleUnsupportedWarningLevel, Rules.Target, Rules);
			if (pluginModuleUnsupportedWarningLevel != WarningLevel.Off && Rules._plugin != null)
			{
				if (!Rules._plugin.Descriptor.IsModuleCompiledInConfiguration(Rules.Name, Rules.Target.Platform, Rules.Target.Configuration, Rules.Target.Name, Rules.Target.Type, Rules.Target.bBuildDeveloperTools, Rules.Target.bBuildRequiresCookedData, Rules.Target.Architectures, out string? invalidReason))
				{
					if (pluginModuleUnsupportedWarningLevel == WarningLevel.Warning)
					{
						logger.LogWarning("Warning: Referenced plugin '{Plugin}' module '{Module}' not supported '{InvalidReason}' via {ReferenceChain}", Rules._plugin.File.GetFileName(), thisRefName, invalidReason, moduleReferenceChain.Format());
					}
					else if (pluginModuleUnsupportedWarningLevel == WarningLevel.Error)
					{
						logger.LogError("Error: Referenced plugin '{Plugin}' module '{Module}' not supported '{InvalidReason}' via {ReferenceChain}", Rules._plugin.File.GetFileName(), thisRefName, invalidReason, moduleReferenceChain.Format());
						_loggedUnsupportedError = true;
					}
				}
			}

			// Create all the referenced modules. This path can be recursive, so we check against PublicDependencyModules to ensure we don't recurse through the 
			// same module twice (it produces better errors if something fails).
			if (PublicDependencyModules == null)
			{
				// Log dependencies if required
				if (logger.IsEnabled((LogLevel)LogEventType.VeryVerbose))
				{
					logger.LogTrace("Module {Name} dependencies:", Name);
					LogDependencyNameList("Public:", Rules.PublicDependencyModuleNames, logger);
					LogDependencyNameList("Private:", Rules.PrivateDependencyModuleNames, logger);
					LogDependencyNameList("Dynamic:", Rules.DynamicallyLoadedModuleNames, logger);
					LogDependencyNameList("Public Include Paths:", Rules.PublicIncludePathModuleNames, logger);
					LogDependencyNameList("Private Include Paths:", Rules.PrivateIncludePathModuleNames, logger);
				}

				ReferenceStackParentModules ??= new(Comparer<UEBuildModule>.Create(static (a, b) => String.Compare(a.Name, b.Name, StringComparison.Ordinal)));

				// Create all the dependency modules - pass through the reference stack so we can check for cycles
				RecursivelyCreateModulesByName(Rules.PublicDependencyModuleNames, ref PublicDependencyModules, ref DependsOnVerse, createModule, moduleReferenceChain, logger);
				if (Rules.Target.IsTestTarget)
				{
					// Move the test runner dependency to last position to give it the opportunity to build its special dependencies such as CoreUObject, ApplicationCore etc.
					if (Rules.PrivateDependencyModuleNames.Remove("LowLevelTestsRunner"))
					{
						Rules.PrivateDependencyModuleNames.Add("LowLevelTestsRunner");
					}
				}
				RecursivelyCreateModulesByName(Rules.PrivateDependencyModuleNames, ref PrivateDependencyModules, ref DependsOnVerse, createModule, moduleReferenceChain, logger);

				// Recursively create all the public include path modules
				HashSet<string> publicIncludePathModuleNames = [];
				publicIncludePathModuleNames.UnionWith(Rules.PublicIncludePathModuleNames!);
				publicIncludePathModuleNames.UnionWith(Rules.PublicDependencyModuleNames!);
				RecursivelyCreateIncludePathModulesByName(publicIncludePathModuleNames, ref PublicIncludePathModules, ref DependsOnVerse, createModule, moduleReferenceChain);

				// Create the private include path modules
				RecursivelyCreateIncludePathModulesByName(Rules.PrivateIncludePathModuleNames, ref PrivateIncludePathModules, ref DependsOnVerse, createModule, moduleReferenceChain);

				// Dynamic loads aren't considered a reference chain so start with an empty stack
				RecursivelyCreateModulesByName(Rules.DynamicallyLoadedModuleNames, ref DynamicallyLoadedModules, ref DependsOnVerse, createModule, moduleReferenceChain, logger);

				PublicDependencyModules?.ForEach(x => x.ReferenceStackParentModules?.Add(this));
				PrivateDependencyModules?.ForEach(x => x.ReferenceStackParentModules?.Add(this));
			}
		}

		record CircularReference
		{
			public List<UEBuildModule> ReferenceStack { get; }
			public Dictionary<UEBuildModule, UEBuildModule> GuiltyModules { get; } = [];
			public bool IsError => GuiltyModules.Count == 0;

			public CircularReference(List<UEBuildModule> referenceStack) => ReferenceStack = referenceStack;

			public void AddGuiltyModule(UEBuildModule guiltyModule, UEBuildModule victimModule) => GuiltyModules.TryAdd(guiltyModule, victimModule);
		}

		/// <summary>
		/// Public entry point to validate a module
		/// </summary>
		/// <param name="logger"></param>
		public virtual bool ValidateModule(ILogger logger)
		{
			bool anyErrors = false;

			// Report any [Obsolete("...")] messages from referenced modules.
			IEnumerable<ObsoleteAttribute> obsoleteAttributes = Rules.GetType().GetCustomAttributes<ObsoleteAttribute>();
			if (obsoleteAttributes.Any())
			{
				logger.LogWarning(KnownLogEvents.Validation, "Referenced Module '{Name}' is obsolete: '{Message}'", Name, String.Join(", ", obsoleteAttributes.Select(x => x.Message ?? "<unknown reason>")));
			}

			// Check if this module is invalid for the current target, based on Module attributes
			// RecursivelyCreateModules has already logged these, with the reference chain, for the modules it reached. Its module check also
			// includes the license checks, so a module it reported as unsupported fails here even if the attribute check below passes.
			// A module that is only referenced for its include paths isn't built for this target. Those modules never go through
			// RecursivelyCreateModules, so their dependency lists stay null, and C++ ones aren't bound into a binary.
			bool isBuiltForTarget = this is UEBuildModuleCPP ? Binary != null : PublicDependencyModules != null;
			if (_loggedUnsupportedError)
			{
				anyErrors = true;
			}
			else if (isBuiltForTarget)
			{
				if (CppCompileWarnings.GetRulesValidationLevel(Rules.CppCompileWarningSettings.ModuleUnsupportedWarningLevel, Rules.Target, Rules) == WarningLevel.Error && !ModuleRules.IsValidForTarget(Rules.GetType(), Rules.Target, out string? invalidReason))
				{
					logger.LogError(KnownLogEvents.Validation, "Module '{Module}' is not supported for this target: {InvalidReason}", Name, invalidReason);
					anyErrors = true;
				}
				if (CppCompileWarnings.GetRulesValidationLevel(Rules.CppCompileWarningSettings.PluginModuleUnsupportedWarningLevel, Rules.Target, Rules) == WarningLevel.Error && Rules._plugin != null)
				{
					if (!Rules._plugin.Descriptor.IsModuleCompiledInConfiguration(Rules.Name, Rules.Target.Platform, Rules.Target.Configuration, Rules.Target.Name, Rules.Target.Type, Rules.Target.bBuildDeveloperTools, Rules.Target.bBuildRequiresCookedData, Rules.Target.Architectures, out string? pluginInvalidReason))
					{
						logger.LogError(KnownLogEvents.Validation, "Plugin '{Plugin}' module '{Module}' is not supported for this target: {InvalidReason}", Rules._plugin.File.GetFileName(), Name, pluginInvalidReason);
						anyErrors = true;
					}
				}
			}

			anyErrors = ValidateCircularReferences(logger) || anyErrors;

			return anyErrors;
		}

		/// <summary>
		/// Validate a module for circular references
		/// </summary>
		/// <param name="logger"></param>
		/// <returns>If any circular references are found</returns>
		bool ValidateCircularReferences(ILogger logger)
		{
			LogLevel logLevel = CppCompileWarnings.GetRulesValidationLevel(Rules.CppCompileWarningSettings.CircularDependencyWarningLevel, Rules.Target, Rules) switch
			{
				WarningLevel.Off => LogLevel.None,
				WarningLevel.Error => LogLevel.Error,
				_ => LogLevel.Warning,
			};

			// Circular dependency diagnostics are disabled
			if (logLevel == LogLevel.None)
			{
				return false;
			}

			List<CircularReference> circularReferences = [];

			using ObjectPooled<HashSet<UEBuildModule>> rented = HashSetPool<UEBuildModule>.Rent();
			HashSet<UEBuildModule> processed = rented.Value;
			CheckForCircularReferences(this, processed, [], circularReferences);

			IEnumerable<CircularReference> allowed = circularReferences.Where(x => !x.IsError).OrderBy(x => x.ReferenceStack.Count);
			IEnumerable<CircularReference> errors = circularReferences.Where(x => x.IsError).OrderBy(x => x.ReferenceStack.Count);

			if (errors.Any())
			{
				logger.LogInformation(KnownLogEvents.Validation, "Circular dependency for '{RulesFile}' detected:", RulesFile.MakeRelativeTo(Unreal.EngineDirectory));
				foreach (CircularReference circularReference in errors)
				{
					logger.LogInformation(KnownLogEvents.Validation, "* {ReferenceStack}", String.Join(" -> ", circularReference.ReferenceStack));
				}
				foreach (FileReference rulesFile in errors.SelectMany(x => x.ReferenceStack).Select(x => x.RulesFile).Distinct())
				{
					logger.Log(logLevel, KnownLogEvents.CircularDependency, "Circular dependency in '{Module}' possibly due to '{RulesFile}'", Name, rulesFile);
				}
				logger.LogInformation(KnownLogEvents.Validation, "Break this loop by moving dependencies into a separate module or using Private/PublicIncludePathModuleNames to reference declarations");
			}

			if (allowed.Any())
			{
				logger.LogTrace(KnownLogEvents.Validation, "Allowed circular dependency for '{RulesFile}' detected:", RulesFile.MakeRelativeTo(Unreal.EngineDirectory));
				foreach (CircularReference circularReference in allowed)
				{
					logger.LogTrace(KnownLogEvents.Validation, "* {ReferenceStack} (allowed via {GuiltyModules})", String.Join(" -> ", circularReference.ReferenceStack), String.Join(", ", circularReference.GuiltyModules.Select(x => $"{x.Key} -> {x.Value}")));
				}
			}
			return logLevel == LogLevel.Error && errors.Any();
		}

		/// <summary>
		/// Recursively check a module for circular references
		/// </summary>
		/// <param name="module">The module currently being checked</param>
		/// <param name="processed">Set of modules already processed</param>
		/// <param name="parentStack">The current parent reference stack (in reverse order)</param>
		/// <param name="circularReferences">List of found circular reference stacks</param>
		void CheckForCircularReferences(UEBuildModule module, HashSet<UEBuildModule> processed, List<UEBuildModule> parentStack, List<CircularReference> circularReferences)
		{
			// If this module has no references or has been processed already, nothing to do
			if (ReferenceStackParentModules == null || !processed.Add(this))
			{
				return;
			}

			// Check for a circular reference
			if (ReferenceStackParentModules.Contains(module))
			{
				List<UEBuildModule> referenceStack = [.. parentStack, this, module];
				referenceStack.Reverse();

				CircularReference circularReference = new(referenceStack);

				for (int i = 0; i < referenceStack.Count - 1; i++)
				{
					UEBuildModule referringModule = referenceStack.ElementAt(i);
					UEBuildModule targetModule = referenceStack.ElementAt(i + 1);

					// If module has confessed its guilt this is not an error
					if (referringModule.HasCircularDependencyOn(targetModule))
					{
						circularReference.AddGuiltyModule(referringModule, targetModule);
					}
					else if (targetModule.HasCircularDependencyOn(referringModule))
					{
						circularReference.AddGuiltyModule(targetModule, referringModule);
					}
				}
				circularReferences.Add(circularReference);
				return;
			}

			// Push this module to the stack
			parentStack.Add(this);

			// Check very module that references this module until all are processed
			foreach (UEBuildModule parentModule in ReferenceStackParentModules)
			{
				parentModule.CheckForCircularReferences(module, processed, parentStack, circularReferences);
			}

			// Pop this module from the stack
			parentStack.RemoveAt(parentStack.Count - 1);
		}

		private static void LogDependencyNameList(string title, List<string> dependencyNameList, ILogger logger)
		{
			logger.LogTrace("  {Title}", title);
			foreach (string name in dependencyNameList)
			{
				logger.LogTrace("    {Name}", name);
			}
		}

		private static void RecursivelyCreateModulesByName(List<string> moduleNames, ref List<UEBuildModule>? modules, ref bool dependsOnVerse, CreateModuleDelegate createModule, ReferenceChain referenceChain, ILogger logger)
		{
			// Check whether the module list is already set. We set this immediately (via the ref) to avoid infinite recursion.
			if (modules == null)
			{
				modules = [];
				for (int i = 0; i < moduleNames.Count; i++)
				{
					string moduleName = moduleNames[i];
					UEBuildModule module = createModule(moduleName, referenceChain);
					if (!modules.Contains(module))
					{
						module.RecursivelyCreateModules(createModule, referenceChain, logger);
						modules.Add(module);
						dependsOnVerse |= module.DependsOnVerse;
					}
				}
			}
		}

		private static void RecursivelyCreateIncludePathModulesByName(IEnumerable<string> moduleNames, ref List<UEBuildModule>? modules, ref bool dependsOnVerse, CreateModuleDelegate createModule, ReferenceChain referenceChain)
		{
			// Check whether the module list is already set. We set this immediately (via the ref) to avoid infinite recursion.
			if (modules == null)
			{
				modules = [];
				foreach (string moduleName in moduleNames)
				{
					UEBuildModule module = createModule(moduleName, referenceChain);
					if (!modules.Contains(module))
					{
						// Name of this reference
						string moduleRefName = (module.RulesFile == null) ? module.Name : module.RulesFile.GetFileName();
						// Set the reference chain for anything referenced by this module
						ReferenceChain moduleRefChain = referenceChain.Add($"{moduleRefName} (public include)");

						HashSet<string> publicIncludePathModuleNames = [];
						publicIncludePathModuleNames.UnionWith(module.Rules.PublicIncludePathModuleNames);
						publicIncludePathModuleNames.UnionWith(module.Rules.PublicDependencyModuleNames);
						RecursivelyCreateIncludePathModulesByName(publicIncludePathModuleNames, ref module.PublicIncludePathModules, ref module.DependsOnVerse, createModule, moduleRefChain);
						modules.Add(module);
						dependsOnVerse |= module.DependsOnVerse;
					}
				}
			}
		}

		/// <summary>
		/// Returns valueless API defines (like MODULE_API)
		/// </summary>
		public IEnumerable<string> GetEmptyApiMacros()
		{
			if (Rules.Type == ModuleRules.ModuleType.CPlusPlus)
			{
				return [ModuleApiDefine + "="];
			}

			return [];
		}

		/// <summary>
		/// Write information about this binary to a JSON file
		/// </summary>
		/// <param name="binaryOutputDir">The output directory for the binary containing this module</param>
		/// <param name="targetOutputDir">The output directory for the target executable</param>
		/// <param name="writer">Writer for this binary's data</param>
		public virtual void ExportJson(DirectoryReference? binaryOutputDir, DirectoryReference? targetOutputDir, JsonWriter writer)
		{
			writer.WriteValue("Name", Name);
			writer.WriteValue("Type", Rules.Type.ToString());
			writer.WriteValue("Directory", ModuleDirectory.FullName);
			writer.WriteValue("Rules", RulesFile.FullName);
			writer.WriteValue("PCHUsage", Rules.PCHUsage.ToString());

			ExportJsonStringArray(writer, "ForceIncludeModules", Rules.ForceIncludeFiles);

			if (Rules.PrivatePCHHeaderFile != null)
			{
				writer.WriteValue("PrivatePCH", FileReference.Combine(ModuleDirectory, Rules.PrivatePCHHeaderFile).FullName);
			}

			if (Rules.SharedPCHHeaderFile != null)
			{
				writer.WriteValue("SharedPCH", FileReference.Combine(ModuleDirectory, Rules.SharedPCHHeaderFile).FullName);
			}
			writer.WriteValue("ChainSharedPCH", Rules.Target.bChainPCHs);

			ExportJsonModuleArray(writer, "PublicDependencyModules", PublicDependencyModules);
			ExportJsonModuleArray(writer, "PublicIncludePathModules", PublicIncludePathModules);
			ExportJsonModuleArray(writer, "PrivateDependencyModules", PrivateDependencyModules);
			ExportJsonModuleArray(writer, "PrivateIncludePathModules", PrivateIncludePathModules);
			ExportJsonModuleArray(writer, "DynamicallyLoadedModules", DynamicallyLoadedModules);

			ExportJsonStringArray(writer, "PublicSystemIncludePaths", PublicSystemIncludePaths.Select(x => x.FullName));
			ExportJsonStringArray(writer, "PublicIncludePaths", PublicIncludePaths.Select(x => x.FullName));
			ExportJsonStringArray(writer, "InternalIncludePaths", PublicIncludePaths.Select(x => x.FullName));
			ExportJsonStringArray(writer, "PrivateIncludePaths", PrivateIncludePaths.Select(x => x.FullName));
			ExportJsonStringArray(writer, "PublicLibraries", PublicLibraries.Select(x => x.FullName));
			ExportJsonStringArray(writer, "PublicSystemLibraries", PublicSystemLibraries);
			ExportJsonStringArray(writer, "PublicSystemLibraryPaths", PublicSystemLibraryPaths.Select(x => x.FullName));
			ExportJsonStringArray(writer, "PublicFrameworks", PublicFrameworks);
			ExportJsonStringArray(writer, "PublicWeakFrameworks", PublicWeakFrameworks);
			ExportJsonStringArray(writer, "PublicDelayLoadDLLs", PublicDelayLoadDLLs);
			ExportJsonStringArray(writer, "PublicDefinitions", PublicDefinitions);

			ExportJsonStringArray(writer, "AutoRTFMExternalMappingFiles", PublicAutoRTFMExternalMappingFiles.Select(x => x.FullName));

			writer.WriteArrayStart("CircularlyReferencedModules");
			foreach (string moduleName in Rules.CircularlyReferencedDependentModules)
			{
				writer.WriteValue(moduleName);
			}
			writer.WriteArrayEnd();

			// Don't add runtime dependencies for modules that aren't being linked in. They may reference BinaryOutputDir, which is invalid.
			if (Binary != null)
			{
				writer.WriteArrayStart("RuntimeDependencies");
				foreach (ModuleRules.RuntimeDependency runtimeDependency in Rules.RuntimeDependencies.Inner)
				{
					writer.WriteObjectStart();
					writer.WriteValue("Path", ExpandPathVariables(runtimeDependency.Path, binaryOutputDir, targetOutputDir));
					if (runtimeDependency.SourcePath != null)
					{
						writer.WriteValue("SourcePath", ExpandPathVariables(runtimeDependency.SourcePath, binaryOutputDir, targetOutputDir));
					}
					writer.WriteValue("Type", runtimeDependency.Type.ToString());
					writer.WriteObjectEnd();
				}
				writer.WriteArrayEnd();
			}
		}

		/// <summary>
		/// Write an array of module names to a JSON writer
		/// </summary>
		/// <param name="writer">Writer for the array data</param>
		/// <param name="arrayName">Name of the array property</param>
		/// <param name="modules">Sequence of modules to write. May be null.</param>
		private static void ExportJsonModuleArray(JsonWriter writer, string arrayName, IEnumerable<UEBuildModule>? modules)
		{
			writer.WriteArrayStart(arrayName);
			if (modules != null)
			{
				foreach (UEBuildModule module in modules)
				{
					writer.WriteValue(module.Name);
				}
			}
			writer.WriteArrayEnd();
		}

		/// <summary>
		/// Write an array of strings to a JSON writer
		/// </summary>
		/// <param name="writer">Writer for the array data</param>
		/// <param name="arrayName">Name of the array property</param>
		/// <param name="strings">Sequence of strings to write. May be null.</param>
		private static void ExportJsonStringArray(JsonWriter writer, string arrayName, IEnumerable<string>? strings)
		{
			writer.WriteArrayStart(arrayName);
			if (strings != null)
			{
				foreach (string value in strings)
				{
					writer.WriteValue(value);
				}
			}
			writer.WriteArrayEnd();
		}

		public static void CacheDependenciesForStableTopologicalSort(IEnumerable<UEBuildModule> modules)
		{
			Parallel2.ForEach(modules, module =>
			{
				if (module.DependenciesForStableTopologicalSort == null && module.PrivateDependencyModules != null)
				{
					HashSet<UEBuildModule> deps = [];
					module.GetAllDependencyModules([], deps, true, true, false);
					module.DependenciesForStableTopologicalSort = deps;
				}
			});
		}

		/// <summary>
		/// Returns a copy of Nodes sorted by dependency.  Independent or circularly-dependent nodes should
		/// remain in their same relative order within the original Nodes sequence.
		/// </summary>
		/// <param name="nodeList">The list of nodes to sort.</param>
		public static UEBuildModule[] StableTopologicalSort(List<UEBuildModule> nodeList)
		{
			int nodeCount = nodeList.Count;
			if (nodeCount <= 1)
			{
				return [.. nodeList];
			}

			// Use default equality (same as the old code)
			Dictionary<UEBuildModule, int> indexOf = new(nodeCount);
			for (int i = 0; i < nodeCount; i++)
			{
				indexOf[nodeList[i]] = i;
			}

			int words = (nodeCount + 63) >> 6;
			ulong[] depBits = new ulong[(long)nodeCount * words];

			for (int i = 0; i < nodeCount; i++)
			{
				int rowBase = i * words;
				foreach (UEBuildModule d in nodeList[i].DependenciesForStableTopologicalSort!)
				{
					if (indexOf.TryGetValue(d, out int j) && j != i)
					{
						depBits[rowBase + (j >> 6)] |= 1UL << (j & 63);
					}
				}
			}

			List<int> outIdx = new(nodeCount);
			for (int i = 0; i < nodeCount; i++)
			{
				int insertAt = outIdx.Count;

				// Precompute these once per i
				int baseI = i * words;
				int wordI = i >> 6;
				ulong maskI = 1UL << (i & 63);

				for (int pos = 0; pos < outIdx.Count; pos++)
				{
					int j = outIdx[pos];
					int baseJ = j * words;

					// earlierDependsOnNode? (does j depend on i)
					if ((depBits[baseJ + wordI] & maskI) != 0)
					{
						// Only if needed, check mutual dep (does i depend on j)
						int wordJ = j >> 6;
						ulong maskJ = 1UL << (j & 63);

						if ((depBits[baseI + wordJ] & maskJ) == 0)
						{
							insertAt = pos;
							break;
						}
					}
				}
				outIdx.Insert(insertAt, i);
			}

			UEBuildModule[] ordered = new UEBuildModule[nodeCount];
			int counter = 0;
			foreach (int idx in outIdx)
			{
				ordered[counter++] = nodeList[idx];
			}

			return ordered;
		}
	};
}
