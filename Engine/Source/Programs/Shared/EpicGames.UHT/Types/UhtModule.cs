// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json.Serialization;
using System.Threading;
using EpicGames.Core;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Types;
using EpicGames.UHT.Verse.Utils;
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
	public class UhtModule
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
		/// If true, compile and apply verse types to matching UE types
		/// </summary>
		[System.Diagnostics.CodeAnalysis.SuppressMessage("Performance", "CA1822:Mark members as static", Justification = "Read from the module, so that it can become a per-module setting")]
		[JsonIgnore]
		public bool ApplyVerseTypes => false;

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
			BindVerseTypes(sourceSymbolTable, verseSymbolTable);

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
		/// Resolve any bindings between verse code and the C++ code.
		/// </summary>
		/// <param name="sourceSymbolTable">Source name symbol table used to locate types</param>
		/// <param name="verseSymbolTable">Verse symbol table</param>
		public void BindVerseTypes(IUhtSourceSymbolTable sourceSymbolTable, IUhtVerseSymbolTable verseSymbolTable)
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

			// Bind all the native verse types to 
			foreach (UhtVerseSourceFile sourceFile in _verseFiles)
			{
				if (sourceFile.RootModulePart != null)
				{
					ResolveBindings(sourceSymbolTable, verseSymbolTable, package, sourceFile.RootModulePart);
				}
			}

			// Bind all the module
			ResolveModuleBinding(sourceSymbolTable, package, VerseRootModule);
		}

		/// <summary>
		/// Enumerate through all types that reference a UE source name (@cpp_name or @import_as)
		/// </summary>
		/// <param name="sourceSymbolTable">Source name symbol table used to locate types</param>
		/// <param name="verseSymbolTable"> Verse symbol table</param>
		/// <param name="package">Containing UE package</param>
		/// <param name="type">Verse type being resolved</param>
		public void ResolveBindings(IUhtSourceSymbolTable sourceSymbolTable, IUhtVerseSymbolTable verseSymbolTable, UhtPackage? package, UhtVerseType type)
		{
			if (type is UhtVerseUsing verseUsing)
			{
				verseUsing.NameIndices = UhtVerseNameIndices.FromAddedVerseName(verseSymbolTable, verseUsing, verseUsing.Name);
			}
			else 
			{
				string? ueSourceName = type.UESourceName;
				if (ueSourceName != null)
				{
					ResolveBinding(sourceSymbolTable, package, type, ueSourceName);
				}

				// This will only add types that can be found (i.e. a UhtVerseFindOptions of not None)
				type.NameIndex = verseSymbolTable.AddName(type.Name);
				verseSymbolTable.AddType(type, type.NameIndex);

				// If this is a class, add each of the parameter names
				if (type is UhtVerseClass verseClass)
				{
					if (verseClass.TypeParameters != null)
					{
						foreach (UhtVerseParameter parameter in verseClass.TypeParameters)
						{
							if (!String.IsNullOrEmpty(parameter.Name))
							{
								parameter.NameIndex = verseSymbolTable.AddName(parameter.Name);
							}
						}
					}
				}
			}

			foreach (UhtVerseType child in type.Children)
			{
				ResolveBindings(sourceSymbolTable, verseSymbolTable, package, child);
			}
		}

		/// <summary>
		/// Resolve the binding for the composite modules (instead of the module parts)
		/// </summary>
		/// <param name="sourceSymbolTable">Source name symbol table used to locate types</param>
		/// <param name="package">Destination VNI package</param>
		/// <param name="module">Module to bind</param>
		void ResolveModuleBinding(IUhtSourceSymbolTable sourceSymbolTable, UhtPackage? package, UhtVerseModule module)
		{
			if (module.RequiresModuleDefinition())
			{
				ResolveBinding(sourceSymbolTable, package, module, module.GetVerseModuleCppName());
			}

			foreach (UhtVerseType child in module.Children)
			{
				if (child is UhtVerseModule childModule)
				{
					ResolveModuleBinding(sourceSymbolTable, package, childModule);
				}
			}
		}

		void ResolveBinding(IUhtSourceSymbolTable sourceSymbolTable, UhtPackage? package, UhtVerseType verseType, string ueSourceName)
		{
			const UhtFindOptions FindOptions = UhtFindOptions.SelfOnly | UhtFindOptions.Class | UhtFindOptions.ScriptStruct | UhtFindOptions.Enum;

			// Try to get the referenced type
			UhtType? ueType = null;
			if (package != null)
			{
				UhtTokenList tokens = UhtTokenList.FromQualifiedName(verseType, ueSourceName);
				ueType = sourceSymbolTable.FindType(null, package, FindOptions, tokens, null);
			}

			// If we couldn't find a UE type for the verse types
			if (ueType == null)
			{
				verseType.LogError($"Verse definition \"{verseType.Name}\" references the UE type \"{ueSourceName}\" that doesn't exist the module \"{ShortName}\"");
				return;
			}

			UhtField? fieldObj = ueType as UhtField;
			if (fieldObj == null || !fieldObj.IsVerseField)
			{
				verseType.LogError($"Verse definition \"{verseType.Name}\" references the UE type \"{ueSourceName}\" that isn't a UCLASS, USTRUCT, or UENUM or isn't marked as a verse type");
				return;
			}

			if (ApplyVerseTypes)
			{
				UhtVerseTypeKind typeKind = verseType.TypeKind;

				fieldObj.VerseType = verseType;
				fieldObj.VerseName = verseType.Name;
				fieldObj.VerseModuleWithSlashes = verseType.Path;
				if (typeKind == UhtVerseTypeKind.RootModule)
				{
					((UhtClass)fieldObj).ClassExportFlags |= UhtClassExportFlags.VerseIsRootModule;
				}
				fieldObj.EngineName = GetVerseTypeEngineName(verseType, fieldObj);

				if (typeKind == UhtVerseTypeKind.Class || typeKind == UhtVerseTypeKind.Interface || typeKind == UhtVerseTypeKind.Struct ||
					typeKind == UhtVerseTypeKind.Module || typeKind == UhtVerseTypeKind.PackageModule || typeKind == UhtVerseTypeKind.RootModule)
				{
					fieldObj.MetaData.Add(UhtNames.DisplayName, verseType.Name);
				}

				foreach (UhtType child in fieldObj.Children)
				{
					if (child is UhtProperty property)
					{
						property.OnOwnersVerseEngineNameChanged();
					}
				}
			}
			else if (ValidateVerseTypes)
			{
				string modulePath = verseType.Path;
				if (!String.IsNullOrEmpty(fieldObj.VerseName) && !fieldObj.VerseName.Equals(verseType.Name, StringComparison.Ordinal))
				{
					verseType.LogError($"Verse definition \"{verseType.Name}\" references the UE type \"{ueSourceName}\" but it has the wrong verse name of \"{fieldObj.VerseName}\" instead of \"{verseType.Name}\"");
				}
				if (!String.IsNullOrEmpty(fieldObj.VerseModuleWithSlashes) && !fieldObj.VerseModuleWithSlashes.Equals(modulePath, StringComparison.Ordinal))
				{
					verseType.LogError($"Verse definition \"{verseType.Name}\" references the UE type \"{ueSourceName}\" but it has the wrong verse module of \"{fieldObj.VerseModuleWithSlashes}\" instead of \"{modulePath}\"");
				}
				if (fieldObj.VerseType != null)
				{
					//verseType.LogInfo($"Duplicate type match for \"{verseType.Name}\"");
				}
				fieldObj.VerseType = verseType;
				fieldObj.VerseModuleWithSlashes = modulePath;

				// Check the VerseIrRootModule flag
				bool hasIsRootModule = fieldObj is UhtClass classObj && classObj.ClassExportFlags.HasAnyFlags(UhtClassExportFlags.VerseIsRootModule);
				bool needsIsRootModule = verseType.TypeKind == UhtVerseTypeKind.RootModule;
				if (hasIsRootModule != needsIsRootModule)
				{
					fieldObj.LogError($"Root module flag differs between Verse definition \"{verseType.Name}\" and UE type \"{fieldObj.SourceName}\".  Get \"{hasIsRootModule}\" but expected \"{needsIsRootModule}\"");
				}

				// Generate the engine name.  Verse forces a 'E' prefix on enum names...
				string engineName = GetVerseTypeEngineName(verseType, fieldObj);
				if (!engineName.Equals(fieldObj.EngineName, StringComparison.Ordinal))
				{
					fieldObj.LogError($"Engine name differs between Verse definition \"{verseType.Name}\" and UE type \"{fieldObj.SourceName}\".  Got \"{fieldObj.EngineName}\" but expected \"{engineName}\"");
				}
			}
		}

		private static string GetVerseTypeEngineName(UhtVerseType verseType, UhtField fieldObj)
		{
			if (verseType.TypeKind == UhtVerseTypeKind.RootModule)
			{
				return "_Root";
			}

			string engineName = verseType.TypeKind == UhtVerseTypeKind.Enum ? $"E{verseType.Name}" : verseType.Name;
			if (!String.IsNullOrEmpty(fieldObj.VerseModuleWithUnderscores))
			{
				engineName = $"{fieldObj.VerseModuleWithUnderscores}_{engineName}";
			}
			return engineName;
		}
	}
}
