// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json.Serialization;
using System.Threading;
using EpicGames.Core;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Types;
using UnrealBuildBase;

namespace EpicGames.UHT.Types
{

	/// <summary>
	/// This class takes the collection of .vmodule files and then for every directory contained
	/// within the verse directory, returns the Verse module path.
	/// </summary>
	internal class UhtVerseModuleLookup
	{
		record struct VerseModule(string Path, bool HasVModule);

		private readonly DirectoryReference? _verseBaseDirectory;

		private readonly Dictionary<DirectoryReference, string> _partials = [];

		private readonly Dictionary<DirectoryReference, VerseModule> _fulls = [];

		public UhtVerseModuleLookup(DirectoryReference verseBaseDirectory, IEnumerable<string> verseModuleFiles)
		{
			_verseBaseDirectory = verseBaseDirectory;
			foreach (string vmoduleFile in verseModuleFiles)
			{
				FileItem fi = FileItem.GetItemByPath(vmoduleFile);
				string moduleName = fi.Location.GetFileNameWithoutExtension();
				_partials.Add(fi.Directory.Location, moduleName);
			}
		}

		public string Lookup(DirectoryReference directory)
		{
			return GetVerseModuleFromDirectory(directory).Path;
		}

		private VerseModule GetVerseModuleFromDirectory(DirectoryReference directory)
		{
			if (_fulls.TryGetValue(directory, out VerseModule module))
			{
				return module;
			}

			module = new("", false);
			if (directory != _verseBaseDirectory && directory.ParentDirectory != null)
			{
				module = GetVerseModuleFromDirectory(directory.ParentDirectory);
			}

			if (_partials.TryGetValue(directory, out string? partial))
			{
				module.Path = module.HasVModule ? $"{module.Path}/{partial}" : partial;
				module.HasVModule = true;
			}
			else
			{
				if (directory != _verseBaseDirectory && !module.HasVModule)
				{
					string name = directory.GetDirectoryName();
					module.Path = module.Path.Length > 0 ? $"{module.Path}/{name}" : name;
				}
			}

			_fulls.Add(directory, module);
			return module;
		}
	}

	/// <summary>
	/// Represents a UHT module
	/// </summary>
	public class UhtModule : IUhtMessageSite
	{
		private readonly List<UhtHeaderFile> _headers = [];
		private readonly List<UhtVerseSourceFile> _verseFiles = [];
		private readonly SortedDictionary<string, UhtPackage> _packages = [];
		private readonly Lock _packagesLock = new();
		private readonly Lazy<UhtInputCache> _inputCache;
		private readonly List<UhtModule> _sortedReferencedModules = [];
		private readonly List<UhtType> _anonymousTypes = [];
		private int _sourceParsedCount = 0;

		/// <summary>
		/// The running session
		/// </summary>
		[JsonIgnore]
		public UhtSession Session { get; init; }

		/// <summary>
		/// UHT module from UBT (1 to 1 relationship)
		/// </summary>
		public UHTManifest.Module Module { get; init; }

		/// <summary>
		/// Index of the module in the manifest
		/// </summary>
		public int ModuleIndex { get; init; }

		/// <summary>
		/// Primary /Script/ package
		/// </summary>
		[JsonIgnore]
		public UhtPackage ScriptPackage { get; init; }

		/// <summary>
		/// If verse files were parsed, this will point to the verse vni package.
		/// Value is not set until after script parsing is complete.
		/// </summary>
		[JsonIgnore]
		public UhtPackage? VersePackage { get; internal set; }

		/// <summary>
		/// Name of the module based on the script package name with out the "/Script/" prefix
		/// </summary>
		public string ShortName { get; init; }

		/// <summary>
		/// C++ API name for the module with a trailing space
		/// </summary>
		[JsonIgnore]
		public string Api { get; init; }

		/// <summary>
		/// C++ API non-attributed name for the module with a trailing space
		/// </summary>
		[JsonIgnore]
		public string NonAttributedApi { get; init; }

		/// <summary>
		/// Collection of all dependent modules
		/// </summary>
		[JsonIgnore]
		public HashSet<UhtModule> ModuleDependencies { get; } = [];

		/// <summary>
		/// Collection of all verse dependent modules
		/// </summary>
		[JsonIgnore]
		public HashSet<UhtModule> VerseDependencies { get; } = [];

		/// <summary>
		/// The root verse module associated with the module.  This module tree
		/// is a rollup of all the module parts for each source file.  It will not
		/// be populated until after verse binding happens post source table 
		/// population but prior to engine table population.
		/// </summary>
		[JsonIgnore]
		public UhtVerseModule? VerseRootModule { get; internal set; } = null;

		/// <summary>
		/// Collection of all modules referenced by types in this module
		/// </summary>
		[JsonIgnore]
		public IReadOnlyList<UhtModule> SortedReferencedModules => _sortedReferencedModules;

		/// <summary>
		/// Enumeration of all the packages in the module.
		/// </summary>
		public IEnumerable<UhtPackage> Packages
		{
			get
			{
				// Snapshot under the lock; Lock.Scope can not live across yield boundaries and
				// holding the lock for the caller's whole enumeration was never desirable anyway.
				lock (_packagesLock)
				{
					return [ScriptPackage, .. _packages.Values];
				}
			}
		}

		/// <summary>
		/// Collection of headers owned by the module
		/// </summary>
		[JsonIgnore]
		public IReadOnlyList<UhtHeaderFile> Headers => _headers;

		/// <summary>
		/// Collection of native verse files (*.native.verse) owned by the module
		/// </summary>
		[JsonIgnore]
		public IReadOnlyList<UhtVerseSourceFile> VerseFiles => _verseFiles;

		/// <summary>
		/// Collection of all the references and exports for anonymous types
		/// </summary>
		[JsonIgnore]
		public UhtReferenceCollector AnonymousReferences { get; init; }

		/// <summary>
		/// If true, this is a built-in module and should not be included in normal source processing
		/// </summary>
		public bool IsBuiltInModule { get; set; } = false;

		/// <summary>
		/// If true, compile and apply verse types to matching UE types
		/// </summary>
		[System.Diagnostics.CodeAnalysis.SuppressMessage("Performance", "CA1822:Mark members as static", Justification = "Read from the module, so that it can become a per-module setting")]
		[JsonIgnore]
		public bool ApplyVerseTypes => !Module.VerseEnableVNI;

		/// <summary>
		/// If true, compile and verify verse types match the UE type settings
		/// </summary>

		[System.Diagnostics.CodeAnalysis.SuppressMessage("Performance", "CA1822:Mark members as static", Justification = "Read from the module, so that it can become a per-module setting")]
		[JsonIgnore]
		public bool ValidateVerseTypes => false;

		/// <summary>
		/// True if the package is part of the engine
		/// </summary>
		[JsonIgnore]
		public bool IsPartOfEngine
		{
			get
			{
				switch (Module.ModuleType)
				{
					case UHTModuleType.Program:
						return Module.BaseDirectory.Replace('\\', '/').StartsWith(Unreal.EngineDirectory.FullName.Replace('\\', '/'), StringComparison.Ordinal);
					case UHTModuleType.EngineRuntime:
					case UHTModuleType.EngineUncooked:
					case UHTModuleType.EngineDeveloper:
					case UHTModuleType.EngineEditor:
					case UHTModuleType.EngineThirdParty:
						return true;
					case UHTModuleType.GameRuntime:
					case UHTModuleType.GameUncooked:
					case UHTModuleType.GameDeveloper:
					case UHTModuleType.GameEditor:
					case UHTModuleType.GameThirdParty:
						return false;
					default:
						throw new UhtIceException("Invalid module type");
				}
			}
		}

		/// <summary>
		/// True if the package is a plugin
		/// </summary>
		[JsonIgnore]
		public bool IsPlugin => Module.BaseDirectory.Replace('\\', '/').Contains("/Plugins/", StringComparison.Ordinal);

		/// <summary>
		/// If true, force-keeps Comment/ToolTip metadata for this module in shipping-editor builds
		/// </summary>
		[JsonIgnore]
		public bool ForcePreserveMetaDataInShippingEditor => Module.ForcePreserveMetaDataInShippingEditor;

		/// <summary>
		/// Create a new module from the given manifest module
		/// </summary>
		/// <param name="session">Running session</param>
		/// <param name="module">Source module from UBT</param>
		/// <param name="index">Index of the module in the manifest</param>
		public UhtModule(UhtSession session, UHTManifest.Module module, int index)
		{
			Session = session;
			Module = module;
			ModuleIndex = index;
			AnonymousReferences = new(this);

			EPackageFlags packageFlags = EPackageFlags.ContainsScript | EPackageFlags.Compiling;

			switch (module.OverrideModuleType)
			{
				case EPackageOverrideType.None:
					switch (module.ModuleType)
					{
						case UHTModuleType.GameEditor:
						case UHTModuleType.EngineEditor:
							packageFlags |= EPackageFlags.EditorOnly;
							break;

						case UHTModuleType.GameDeveloper:
						case UHTModuleType.EngineDeveloper:
							packageFlags |= EPackageFlags.Developer;
							break;

						case UHTModuleType.GameUncooked:
						case UHTModuleType.EngineUncooked:
							packageFlags |= EPackageFlags.UncookedOnly;
							break;
					}
					break;

				case EPackageOverrideType.EditorOnly:
					packageFlags |= EPackageFlags.EditorOnly;
					break;

				case EPackageOverrideType.EngineDeveloper:
				case EPackageOverrideType.GameDeveloper:
					packageFlags |= EPackageFlags.Developer;
					break;

				case EPackageOverrideType.EngineUncookedOnly:
				case EPackageOverrideType.GameUncookedOnly:
					packageFlags |= EPackageFlags.UncookedOnly;
					break;
			}

			string packageName;
			int lastSlashIndex = Module.Name.LastIndexOf('/');
			if (lastSlashIndex == -1)
			{
				packageName = $"/Script/{Module.Name}";
				ShortName = Module.Name;
			}
			else
			{
				packageName = Module.Name;
				ShortName = packageName[(lastSlashIndex + 1)..];
			}

			Api = $"{ShortName.ToUpperInvariant()}_API ";
			NonAttributedApi = $"{ShortName.ToUpperInvariant()}_NON_ATTRIBUTED_API ";

			ScriptPackage = new(this, packageName, packageFlags);

			_inputCache = new(() => UhtInputCache.Read(this, Session.ConfigData.Span));
		}

		/// <summary>
		/// Prepare to parse all the headers and verse files in the module.  This creates all the UhtHeaderFiles and UhtVerseSourceFiles.
		/// </summary>
		public void PrepareSources()
		{
			DirectoryItem baseDirectory = DirectoryItem.GetItemByPath(Module.BaseDirectory);

			PrepareHeaders(baseDirectory, Module.ClassesHeaders, UhtHeaderFileType.Classes);
			PrepareHeaders(baseDirectory, Module.PublicHeaders, UhtHeaderFileType.Public);
			PrepareHeaders(baseDirectory, Module.InternalHeaders, UhtHeaderFileType.Internal);
			PrepareHeaders(baseDirectory, Module.PrivateHeaders, UhtHeaderFileType.Private);

			if ((ValidateVerseTypes || ApplyVerseTypes) && baseDirectory.TryGetDirectory("Verse", out DirectoryItem? verseBaseDirectory))
			{
				UhtVerseModuleLookup lookup = new(verseBaseDirectory.Location, Module.VerseFiles.Where(x => x.EndsWith(".vmodule", StringComparison.Ordinal)));
				PrepareVerseFiles(baseDirectory, lookup, Module.VerseFiles.Where(x => x.EndsWith(".verse", StringComparison.Ordinal)));
			}
		}

		/// <summary>
		/// Create a new package with the given name.  Will return an existing instance if it already exists
		/// </summary>
		/// <param name="packageName">Name of the package</param>
		/// <param name="packageFlags">Flags to set if the package is created</param>
		/// <returns>Package</returns>
		public UhtPackage CreatePackage(string packageName, EPackageFlags packageFlags = EPackageFlags.None)
		{
			if (packageName == ScriptPackage.SourceName)
			{
				return ScriptPackage;
			}
			lock (_packagesLock)
			{
				if (_packages.TryGetValue(packageName, out UhtPackage? package))
				{
					return package;
				}
				package = new(this, packageName, packageFlags);
				_packages.Add(packageName, package);
				return package;
			}
		}

		/// <summary>
		/// Try to fetch a cached version of the file from the input cache
		/// </summary>
		/// <param name="fileName"></param>
		/// <param name="entry"></param>
		/// <returns></returns>
		public bool TryGetCachedInput(string fileName, out UhtInputCacheEntry entry)
		{
			if (!Session.EnableInputCacheRead)
			{
				entry = new();
				return false;
			}

			return _inputCache.Value.TryGetFile(fileName, out entry);
		}

		/// <summary>
		/// Given a collection of headers, create the UhtHeaders
		/// </summary>
		/// <param name="baseDirectory">Base directory for the module</param>
		/// <param name="headerFiles">Collection of header names</param>
		/// <param name="headerFileType">Type of the headers</param>
		private void PrepareHeaders(DirectoryItem baseDirectory, IEnumerable<string> headerFiles, UhtHeaderFileType headerFileType)
		{
			string typeDirectory = headerFileType.ToString() + '/';
			List<string> sortedHeaderFiles = [.. headerFiles];
			sortedHeaderFiles.Sort(StringComparer.Ordinal);
			foreach (string headerFilePath in sortedHeaderFiles)
			{

				// Create the header file and add to the collections
				UhtHeaderFile headerFile = new(this, headerFilePath);
				headerFile.HeaderFileType = headerFileType;
				_headers.Add(headerFile);

				// Save metadata for the class path, both for it's include path and relative to the module base directory
				if (TryGetModuleRelativeFilePath(baseDirectory, FileItem.GetItemByPath(headerFilePath), out string moduleRelativeFilePath))
				{
					headerFile.ModuleRelativeFilePath = moduleRelativeFilePath;
					headerFile.IncludeFilePath = moduleRelativeFilePath.StartsWith(typeDirectory, true, null) ? moduleRelativeFilePath[typeDirectory.Length..] : moduleRelativeFilePath;
				}
			}
		}

		/// <summary>
		/// Given a collection of native verse files, create the UhtVerseSourceFiles
		/// </summary>
		/// <param name="baseDirectory">Base directory for the module</param>
		/// <param name="lookup">System to associate a directory with a base verse module name</param>
		/// <param name="verseFiles">Collection of verse file names</param>
		private void PrepareVerseFiles(DirectoryItem baseDirectory, UhtVerseModuleLookup lookup, IEnumerable<string> verseFiles)
		{
			List<string> sortedVerseFiles = [.. verseFiles];
			sortedVerseFiles.Sort(StringComparer.Ordinal);
			foreach (string verseFilePath in sortedVerseFiles)
			{

				// Create the verse file and add to the collections
				FileItem fileItem = FileItem.GetItemByPath(verseFilePath);
				UhtVerseSourceFile verseFile = new(this, verseFilePath);
				_verseFiles.Add(verseFile);

				// Split the modules verse path into parts.  There must be at least one element
				string[] versePathParts = Module.VersePath.Split('/', StringSplitOptions.TrimEntries | StringSplitOptions.RemoveEmptyEntries);
				if (versePathParts.Length == 0)
				{
					throw new UhtException($"The Verse path in module \'{ShortName}\' isn't valid");
				}

				// Create the root paths
				UhtVerseModulePart rootModulePart = new(verseFile, versePathParts[0]);
				UhtVerseModulePart packageModulePart = rootModulePart;
				foreach (string part in versePathParts[1..])
				{
					UhtVerseModulePart childPackageModulePart = new(UhtVerseModuleKind.RootModule, packageModulePart, part, 1);
					packageModulePart.AddChild(childPackageModulePart);
					packageModulePart = childPackageModulePart;
				}

				// Create the package paths 
				string packagePath = lookup.Lookup(fileItem.Directory.Location);
				string[] versePackageParts = packagePath.Split('/', StringSplitOptions.TrimEntries | StringSplitOptions.RemoveEmptyEntries);
				foreach (string part in versePackageParts)
				{
					UhtVerseModulePart childPackageModulePart = new(UhtVerseModuleKind.PackageModule, packageModulePart, part, 1);
					packageModulePart.AddChild(childPackageModulePart);
					packageModulePart = childPackageModulePart;
				}

				// Finish initializing the root module parts
				verseFile.RootModulePart = rootModulePart;
				verseFile.PackageModulePart = packageModulePart;
				if (TryGetModuleRelativeFilePath(baseDirectory, fileItem, out string moduleRelativeFilePath))
				{
					verseFile.ModuleRelativeFilePath = moduleRelativeFilePath;
				}
			}
		}

		/// <summary>
		/// Return the path of a file relative to the module base directory
		/// </summary>
		/// <param name="baseDirectory">Base directory for the module</param>
		/// <param name="fileItem">File in question</param>
		/// <param name="moduleRelativeFilePath">Path of the file relative to the module base directory</param>
		/// <returns>True if the file is located under the module base directory</returns>
		private static bool TryGetModuleRelativeFilePath(DirectoryItem baseDirectory, FileItem fileItem, out string moduleRelativeFilePath)
		{
			if (!fileItem.Location.IsUnderDirectory(baseDirectory.Location))
			{
				moduleRelativeFilePath = String.Empty;
				return false;
			}

			moduleRelativeFilePath = fileItem.Location.MakeRelativeTo(baseDirectory.Location).Replace('\\', '/');
			return true;
		}

		/// <summary>
		/// Return the normalized path converted to a full path if possible. 
		/// Code should NOT depend on a full path being returned.
		/// 
		/// In general, it is assumed that during normal UHT, all paths are already full paths.
		/// Only the test harness deals in relative paths.
		/// </summary>
		/// <param name="filePath">Path to normalize</param>
		/// <returns>Normalized path possibly converted to a full path.</returns>
		public string GetNormalizedFullFilePath(string filePath)
		{
			return Session.FileManager!.GetFullFilePath(filePath).Replace('\\', '/');
		}

		/// <summary>
		/// Counts the number of times a source is parsed and when all are parsed and 
		/// queues the module for global symbol table population.
		/// Population runs on a single background consumer (see UhtSession.StepParseSources):
		/// doing it here from the parse workers serialized them all on the global symbol table
		/// lock, and nothing may read the table until after parsing anyway.
		/// </summary>
		public void OnSourceParsed()
		{
			if (Interlocked.Increment(ref _sourceParsedCount) == _headers.Count + _verseFiles.Count)
			{
				Session.QueueModuleSymbolPopulation(this, UhtTypeTableType.Source);
			}
		}

		/// <summary>
		/// Remove duplicate anonymous types
		/// </summary>
		public void CollectAnonymousTypes()
		{
			// Collect all the anonymous types
			Dictionary<(UhtPackage, string), UhtType> anonymousTypeLookup = [];
			foreach (UhtHeaderFile headerFile in Headers)
			{
				foreach (UhtAnonymousTypeReference anonTypeRef in headerFile.AnonymousTypes)
				{
					UhtType anonymousType = anonTypeRef.AnonymousType;
					UhtType referencingType = anonTypeRef.ReferencingType;

					// This is a strange patch to deal with native interfaces.  During the parsing phase, an native interface
					// will have the wrong package if it is a verse native interface.  If an anonymous type is created as
					// part of a property of that native interface, then the anonymous type will have the wrong package.
					// Force the package to be the correct one based on the current value from the referencing type.
					anonymousType.Outer = referencingType.Package;

					// Check for duplicate anonymous types and update references or add to the final lists
					(UhtPackage, string) key = (anonymousType.Package, anonymousType.SourceName);
					if (anonymousTypeLookup.TryGetValue(key, out UhtType? existingType))
					{
						referencingType.UpdateAnonymousType(existingType);
					}
					else
					{
						anonymousTypeLookup.Add(key, anonymousType);
						anonymousType.Package.AddChildDirectly(anonymousType);
						_anonymousTypes.Add(anonymousType);
					}
				}
			}
		}

		/// <summary>
		/// Collects all the references at a module level.  This must be done after the headers have collected 
		/// references.
		/// </summary>
		public void CollectReferences()
		{
			// Collect the anonymous references
			foreach (UhtType type in _anonymousTypes)
			{
				type.CollectReferences(AnonymousReferences);
			}
			AnonymousReferences.CollectionComplete();

			// Make a collection containing all unique referenced modules
			HashSet<UhtModule> referencedModules = [];
			foreach (UhtHeaderFile headerFile in Headers)
			{
				referencedModules.UnionWith(headerFile.References.SortedReferenceModules);
			}
			referencedModules.UnionWith(AnonymousReferences.SortedReferenceModules);

			// Create a sorted list based on the short name
			_sortedReferencedModules.AddRange(referencedModules);
			_sortedReferencedModules.Sort((lhs, rhs) => String.CompareOrdinal(lhs.ShortName, rhs.ShortName));
		}

		/// <summary>
		/// Populate the local symbol tables for all the defined types.  Also add all global types to the 
		/// symbol table, regardless of the namespace namespace.  When invoked, this method is the 
		/// exclusive owner of the symbol table.
		/// </summary>
		/// <param name="sourceSymbolTable">The source symbol table to populate</param>
		/// <param name="verseSymbolTable">The verse symbol table to populate</param>
		internal void PopulateSymbolTable(IUhtSourceSymbolTable sourceSymbolTable, IUhtVerseSymbolTable verseSymbolTable)
		{
			foreach (UhtHeaderFile headerFile in _headers)
			{
				foreach (UhtType child in headerFile.Children)
				{
					child.PopulateLocalSymbolTable(sourceSymbolTable);
				}
				foreach (UhtType child in headerFile.Children)
				{
					// The child starts a member of only the header's child list.  This adds the child
					// to the child's intended package.  Since the packages are module specific, this is
					// thread safe.
					if (child.Outer is UhtPackage package)
					{
						if (child is UhtField field && field.FieldExportFlags.HasAnyFlags(UhtFieldExportFlags.AnonymousType))
						{
							throw new UhtIceException("Anonymous types should not be in the header's child list");
						}
						package.AddChildDirectly(child);
					}
					else
					{
						throw new UhtIceException($"Type \"{child.SourceName}\" is a root level type but does not have a package outer");
					}
					sourceSymbolTable.AddType(child);
				}
			}

			// Bind the verse types. This has the potential to change the engine name of types
			// which is why we delay the population of the engine symbol table until after 
			// verse types have been bound
			BindVerseTypes(verseSymbolTable);

			// Queue the engine symbol table population
			Session.QueueModuleSymbolPopulation(this, UhtTypeTableType.Engine);
		}

		/// <summary>
		/// Populate the local symbol tables for all the defined types.  Also add all global types to the 
		/// symbol table, regardless of the namespace namespace.  When invoked, this method is the 
		/// exclusive owner of the symbol table.
		/// </summary>
		/// <param name="engineSymbolTable">The symbol table to populate</param>
		internal void PopulateSymbolTable(IUhtEngineSymbolTable engineSymbolTable)
		{
			foreach (UhtHeaderFile headerFile in _headers)
			{
				foreach (UhtType child in headerFile.Children)
				{
					child.PopulateLocalSymbolTable(engineSymbolTable);
				}
				foreach (UhtType child in headerFile.Children)
				{
					engineSymbolTable.AddType(child);
				}
			}
		}

		/// <summary>
		/// Name of the module containing the Verse built-ins
		/// </summary>
		private const string VerseBuiltInsModuleName = "VerseBuiltIns";

		/// <summary>
		/// Create a module to contain the /Verse.org/Verse built-ins, such as the "attribute" class, which the uLang compiler
		/// creates by hand instead of defining in Verse source.  The module isn't part of the manifest, so it doesn't have any
		/// headers or Verse files and no code is generated or exported for it.
		/// </summary>
		/// <param name="session">Running session</param>
		/// <param name="index">Index of the module.  Since the module isn't in the manifest, this should not collide with
		/// the indices of the manifest modules (i.e. the number of manifest modules).</param>
		/// <returns>The built-ins module</returns>
		public static UhtModule CreateVerseBuiltInsModule(UhtSession session, int index)
		{
			UHTManifest.Module manifestModule = new()
			{
				Name = VerseBuiltInsModuleName,
				ModuleType = UHTModuleType.EngineRuntime,
				BaseDirectory = Unreal.EngineDirectory.FullName,
				SaveExportedHeaders = false,
				HasVerse = true,
				VersePath = UhtNames.VerseModulePath,
				VerseMountPoint = "Verse",

				// The engine's Verse module also contributes to /Verse.org/Verse, so the package name must be unique
				VersePackageName = $"Verse/{VerseBuiltInsModuleName}",
				VerseScope = UHTVerseScope.PublicAPI,
				VerseEnableVNI = false,
			};
			return new UhtModule(session, manifestModule, index) { IsBuiltInModule = true };
		}

		/// <summary>
		/// Create a built in source file for the built in module.
		/// </summary>
		/// <returns>The created source file</returns>
		public UhtVerseSourceFile CreateVerseBuiltInsSourceFile()
		{
			// Create the /Verse.org/Verse module parts the same way PrepareVerseFiles creates the root module parts
			UhtVerseSourceFile builtInFile = new(this, "__builtins__");
			UhtVerseModulePart rootModulePart = new(builtInFile, "Verse.org");
			UhtVerseModulePart verseModulePart = new(UhtVerseModuleKind.RootModule, rootModulePart, "Verse", 1);
			rootModulePart.AddChild(verseModulePart);
			builtInFile.RootModulePart = rootModulePart;
			builtInFile.PackageModulePart = verseModulePart;
			_verseFiles.Add(builtInFile);
			return builtInFile;
		}

		/// <summary>
		/// Create the built-in Verse "attribute" class.  The class isn't defined in Verse source.  Like the uLang compiler
		/// (CSemanticProgram::PopulateCoreAPI), the class is created by hand in /Verse.org/Verse as a class without a super class,
		/// with &lt;computes&gt; constructor effects and &lt;epic_internal&gt; access.  All attribute classes derive from it.
		/// </summary>
		/// <param name="verseSourceFile">The built in source file to add definition to</param>
		/// <returns>The attribute class</returns>
		public static UhtVerseClass CreateVerseAttributeClass(UhtVerseSourceFile verseSourceFile)
		{

			// attribute<epic_internal> := class<computes>
			UhtVerseClass attributeClass = new(verseSourceFile.PackageModulePart!, "attribute", 1, UhtVerseClassKind.Class)
			{
				ConstructorEffects = UhtVerseEffects.Computes,
				AccessLevel = UhtVerseAccessLevel.EpicInternal,
			};
			verseSourceFile.PackageModulePart!.AddChild(attributeClass);
			return attributeClass;
		}

		/// <summary>
		/// Resolve any bindings between verse code and the C++ code.
		/// </summary>
		/// <param name="verseSymbolTable">Verse symbol table</param>
		private void BindVerseTypes(IUhtVerseSymbolTable verseSymbolTable)
		{
			if (_verseFiles.Count == 0)
			{
				return;
			}

			// Collect all the module parts
			VerseRootModule = new(_verseFiles[0], _verseFiles[0].RootModulePart!.Name); // just pass in any source file.  It doesn't really matter
			foreach (UhtVerseSourceFile sourceFile in _verseFiles)
			{
				if (sourceFile.RootModulePart != null)
				{
					VerseRootModule.Parts.Add(sourceFile.RootModulePart);
					VerseRootModule.GatherParts(sourceFile.RootModulePart);
				}
			}

			// We only use UE types contained within the VNI package
			string packageName = this.VerseUEVNIPackageName.ToString();
			_packages.TryGetValue(packageName, out UhtPackage? package);
			VersePackage = package;

			// Populate the symbol tables
			foreach (UhtVerseSourceFile sourceFile in _verseFiles)
			{
				sourceFile.RootModulePart?.PopulateSymbolTable(verseSymbolTable);
			}

			VerseRootModule?.PopulateSymbolTable(verseSymbolTable);
		}

		/// <summary>
		/// Associate all modules with their UE classes
		/// </summary>
		public void BindToUETypes()
		{
			VerseRootModule?.BindToUEType();
		}

		#region IUhtMessageSite implementation

		/// <inheritdoc/>
		public string? MessageFilePath => null;

		/// <inheritdoc/>
		public int MessageLineNumber => 1;

		/// <inheritdoc/>
		public void AddMessage(UhtMessage message)
		{
			Session.AddMessage(message);
		}
		#endregion
	}
}
