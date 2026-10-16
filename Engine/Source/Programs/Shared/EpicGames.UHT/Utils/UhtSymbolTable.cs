// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using EpicGames.Core;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Utils
{

	/// <summary>
	/// Specifies if the engine or source type table is being searched
	/// </summary>
	public enum UhtTypeTableType
	{
		
		/// <summary>
		/// Search the engine type table
		/// </summary>
		Engine,

		/// <summary>
		/// Search the source type table
		/// </summary>
		Source,
	}

	/// <summary>
	/// Container for mapping between a symbol name and a unique index
	/// </summary>
	/// <remarks>
	/// Create an instance of the symbol dictionary 
	/// </remarks>
	/// <param name="comparer">Used to select either cased or caseless</param>
	/// <param name="capacity">Initial dictionary capacity, sized by the global tables to avoid
	/// repeated rehashes while interning hundreds of thousands of names</param>
	public class UhtNameIndices(StringComparer comparer, int capacity = 0)
	{
		/// <summary>
		/// Dictionary that maps a cased string to an index
		/// </summary>
		private readonly Dictionary<string, int> _dictionary = new(capacity, comparer);

		/// <summary>
		/// Add the given name to the cased symbol table
		/// </summary>
		/// <param name="name"></param>
		/// <returns></returns>
		public int Add(string name)
		{
			if (name.Length == 0)
			{
				throw new UhtIceException("Can not add an empty string as a symbol");
			}
			ref int casedIndex = ref CollectionsMarshal.GetValueRefOrAddDefault(_dictionary, name, out bool exists);
			if (!exists)
			{
				casedIndex = _dictionary.Count;
			}
			return casedIndex;
		}

		/// <summary>
		/// Return the symbol index associated with the given name
		/// </summary>
		/// <param name="name">Name being searched</param>
		/// <returns>Index or zero if not found</returns>
		public int Find(string name)
		{
			return _dictionary.TryGetValue(name, out int value) ? value : 0;
		}
	}

	/// <summary>
	/// Represents a possible match 
	/// </summary>
	public readonly struct UhtTypeRef
	{
		/// <summary>
		/// The type being referenced
		/// </summary>
		public UhtType Type { get; init; }

		/// <summary>
		/// Mask of different find options which will match this type
		/// </summary>
		public UhtFindOptions MatchOptions { get; init; }

		/// <summary>
		/// Create a new instance of a type reference
		/// </summary>
		/// <param name="type">Type being referenced</param>
		public UhtTypeRef(UhtType type)
		{
			Type = type;
			MatchOptions = type.EngineType.ToFindOptions;
		}

		/// <summary>
		/// Create a new instance of a type reference
		/// </summary>
		/// <param name="type">Type being referenced</param>
		/// <param name="matchOptions">Options to associated with the reference</param>
		public UhtTypeRef(UhtType type, UhtFindOptions matchOptions)
		{
			Type = type;
			MatchOptions = matchOptions;
		}
	}

	/// <summary>
	/// Symbol table
	/// </summary>
	/// <remarks>
	/// Constructs a new symbol table.
	/// </remarks>
	public readonly struct UhtTypeTable
	{
		/// <summary>
		/// Case name lookup table that returns the symbol index and the case index
		/// </summary>
		private readonly Dictionary<int, UhtValueFastList<UhtTypeRef>> _dictionary;

		/// <summary>
		/// Constructs a new symbol table.  The explicit parameterless constructor is required:
		/// without it, new UhtTypeTable() binds to the struct's implicit zero-initializing
		/// constructor and _dictionary stays null.
		/// </summary>
		public UhtTypeTable()
		{
			_dictionary = [];
		}

		/// <summary>
		/// Constructs a new symbol table with an initial capacity.  The global tables pass a large
		/// capacity to avoid ~20 rehashes of a table with hundreds of thousands of entries.
		/// </summary>
		/// <param name="capacity">Initial dictionary capacity</param>
		public UhtTypeTable(int capacity)
		{
			_dictionary = new(capacity);
		}

		/// <summary>
		/// Add a new type to the symbol table
		/// </summary>
		/// <param name="type">The type being added</param>
		/// <param name="symbolIndex">Index of the symbol name</param>
		public void Add(UhtType type, int symbolIndex)
		{
			ref UhtValueFastList<UhtTypeRef> list = ref CollectionsMarshal.GetValueRefOrAddDefault(_dictionary, symbolIndex, out bool _);
			list.Add(new(type));
		}

		/// <summary>
		/// Replace an entry in the symbol table.  This is used during property resolution to replace the 
		/// parser property (which could not resolve the property prior to the symbol table being created)
		/// with the fully resolved property.
		/// </summary>
		/// <param name="oldType">The old type being replaced.</param>
		/// <param name="newType">The new type.</param>
		/// <param name="symbolIndex">Index of the symbol name</param>
		/// <param name="throwOnNotFound">If true, throw if not found</param>
		/// <exception cref="UhtIceException">Thrown if the symbol wasn't found.</exception>
		public bool Replace(UhtType oldType, UhtType newType, int symbolIndex, bool throwOnNotFound)
		{
			if (symbolIndex == 0)
			{
				throw new UhtIceException("Attempt to replace a type where the name doesn't already exist");
			}
			if (!UpdateSymbol(oldType, newType, newType.EngineType.ToFindOptions, symbolIndex))
			{
				if (throwOnNotFound)
				{
					throw new UhtIceException("Attempt to replace a type that wasn't found");
				}
				return false;
			}
			return true;
		}

		/// <summary>
		/// Update an entry in the symbol table with the new type and match options
		/// </summary>
		/// <param name="oldType">Existing old type</param>
		/// <param name="newType">New type</param>
		/// <param name="symbolIndex">Index of the symbol name</param>
		/// <param name="matchOptions">Match options for the new type</param>
		/// <returns>True if an entry was updated</returns>
		private bool UpdateSymbol(UhtType oldType, UhtType newType, UhtFindOptions matchOptions, int symbolIndex)
		{
			ref UhtValueFastList<UhtTypeRef> list = ref CollectionsMarshal.GetValueRefOrNullRef(_dictionary, symbolIndex);
			if (!Unsafe.IsNullRef(ref list))
			{
				for (int index = 0, count = list.Count; index < count; index++)
				{
					if (list[index].Type == oldType)
					{
						list[index] = new(newType, matchOptions);
						return true;
					}
				}
			}
			return false;
		}

		/// <summary>
		/// Try to get a symbol given the symbol index
		/// </summary>
		/// <param name="symbolIndex"></param>
		/// <param name="typeList"></param>
		/// <returns></returns>
		public bool TryGetTypeList(int symbolIndex, out UhtValueFastList<UhtTypeRef> typeList)
		{
			return _dictionary.TryGetValue(symbolIndex, out typeList);
		}

		/// <summary>
		/// Remove all elements from the dictionary
		/// </summary>
		public void Reset()
		{
			_dictionary.Clear();
		}
	}

	/// <summary>
	/// Collection of helper methods to perform finds
	/// </summary>
	public static class UhtTypeRefListFindExtensions
	{
#pragma warning disable CA1034 // Nested types should not be visible
		extension(UhtValueFastList<UhtTypeRef> typeList)
#pragma warning restore CA1034 // Nested types should not be visible
		{
			/// <summary>
			/// Enumerate through the types and add any that match the supplied function to the returned list.
			/// </summary>
			/// <param name="selectionFunction">Filtering function</param>
			/// <returns>Collection of filtered types</returns>
			public UhtValueFastList<UhtType> FindTypes(Func<UhtTypeRef, bool> selectionFunction)
			{
				UhtValueFastList<UhtType> found = new();
				foreach (UhtTypeRef typeRef in typeList)
				{
					if (selectionFunction(typeRef))
					{
						found.Add(typeRef.Type);
					}
				}
				return found;
			}

			/// <summary>
			/// Lookup the given name 
			/// </summary>
			/// <param name="options">Options controlling what is search and what is returned.</param>
			/// <returns>Collection of found symbols</returns>
			public UhtValueFastList<UhtType> FindTypes(UhtFindOptions options)
			{
				return typeList.FindTypes((typeRef) => typeRef.MatchOptions.HasAnyFlags(options));
			}

			/// <summary>
			/// Lookup the given name 
			/// </summary>
			/// <param name="owner">Matching owner.</param>
			/// <param name="options">Options controlling what is search and what is returned.</param>
			/// <returns>Collection of found symbols</returns>
			public UhtValueFastList<UhtType> FindTypesWithOuter(UhtType owner, UhtFindOptions options)
			{
				return typeList.FindTypes((typeRef) => typeRef.MatchOptions.HasAnyFlags(options) && typeRef.Type.Outer == owner);
			}

			/// <summary>
			/// Lookup the given name 
			/// </summary>
			/// <param name="header">Header file being searched.</param>
			/// <param name="options">Options controlling what is search and what is returned.</param>
			/// <returns>Collection of found symbols</returns>
			public UhtValueFastList<UhtType> FindTypesInHeader(UhtHeaderFile header, UhtFindOptions options)
			{
				return typeList.FindTypes((typeRef) => typeRef.MatchOptions.HasAnyFlags(options) && typeRef.Type.HeaderFile == header);
			}

			/// <summary>
			/// Lookup the given name 
			/// </summary>
			/// <param name="namespaceObj">Namespace to be searched.</param>
			/// <param name="options">Options controlling what is search and what is returned.</param>
			/// <returns>Collection of found symbols</returns>
			public UhtValueFastList<UhtType> FindTypesInNamespace(UhtNamespace namespaceObj, UhtFindOptions options)
			{
				return typeList.FindTypes((typeRef) => typeRef.MatchOptions.HasAnyFlags(options) && (typeRef.Type is UhtField field && field.Namespace == namespaceObj));
			}
		}
	}

	/// <summary>
	/// Collection of helper methods to perform finds
	/// </summary>
	public static class UhtTypeTableFindExtensions
	{
#pragma warning disable CA1034 // Nested types should not be visible
		extension(UhtTypeTable typeTable)
#pragma warning restore CA1034 // Nested types should not be visible
		{

			/// <summary>
			/// Lookup the given name
			/// </summary>
			/// <param name="options">Options controlling what is search and what is returned.</param>
			/// <param name="symbolIndex">Index of the symbol name</param>
			/// <returns>Collection of found symbols.</returns>
			public UhtValueFastList<UhtType> FindTypes(UhtFindOptions options, int symbolIndex)
				=> typeTable.TryGetTypeList(symbolIndex, out UhtValueFastList<UhtTypeRef> typeList) ? typeList.FindTypes(options) : new();

			/// <summary>
			/// Lookup the given name scoped to direct children of a specific package.
			/// </summary>
			/// <param name="package">The package to search within.</param>
			/// <param name="options">Options controlling what is searched.</param>
			/// <param name="symbolIndex">Index of the symbol name</param>
			/// <returns>Collection of found symbols</returns>
			public UhtValueFastList<UhtType> FindTypesInPackage(UhtPackage package, UhtFindOptions options, int symbolIndex)
				=> typeTable.TryGetTypeList(symbolIndex, out UhtValueFastList<UhtTypeRef> typeList) ? typeList.FindTypesWithOuter(package, options) : new();

			/// <summary>
			/// Search the source symbols for a match that exists in the given namespace
			/// </summary>
			/// <param name="namespaceObj">The required namespace</param>
			/// <param name="options">Options controlling what is searched</param>
			/// <param name="symbolIndex">Index of the symbol name</param>
			/// <returns>Collection of found symbols</returns>
			public UhtValueFastList<UhtType> FindTypesInNamespace(UhtNamespace namespaceObj, UhtFindOptions options, int symbolIndex)
				=> typeTable.TryGetTypeList(symbolIndex, out UhtValueFastList<UhtTypeRef> typeList) ? typeList.FindTypes((type)
					=> type.MatchOptions.HasAnyFlags(options) && (type.Type is UhtField field && field.Namespace == namespaceObj)) : new();
		}
	}

	/// <summary>
	/// Helper class containing methods to generate errors in the log
	/// </summary>
	public static class UhtSymbolTableErrors
	{
		/// <summary>
		/// Verify that the options are valid.  Will also check to make sure the symbol table has been populated.
		/// </summary>
		/// <param name="options">Find options</param>
		public static void ValidateFindOptions(UhtFindOptions options)
		{
			UhtFindOptions typeOptions = options & UhtFindOptions.TypesMask;
			if (typeOptions == 0)
			{
				throw new UhtIceException("No type options specified");
			}
		}

		/// <summary>
		/// Generate an error message for a duplicate source name
		/// </summary>
		/// <param name="duplicateType"></param>
		/// <param name="existingType"></param>
		public static void DuplicateSourceNameError(UhtType duplicateType, UhtType existingType)
		{
			duplicateType.HeaderFile.LogError(duplicateType.LineNumber,
				$"{duplicateType.EngineType.CapitalizedText} '{duplicateType.SourceName}' shares source name with " +
				$"{existingType.EngineType.LowercaseText} '{existingType.SourceName}' in {existingType.HeaderFile.FilePath}({existingType.LineNumber})");
		}

		/// <summary>
		/// Generate an error message for a duplicate engine name
		/// </summary>
		/// <param name="duplicateType"></param>
		/// <param name="existingType"></param>
		public static void DuplicateEngineNameError(UhtType duplicateType, UhtType existingType)
		{
			duplicateType.HeaderFile.LogError(duplicateType.LineNumber,
				$"{duplicateType.EngineType.CapitalizedText} '{duplicateType.SourceName}' shares engine name '{duplicateType.EngineName}' with " +
				$"{existingType.EngineType.LowercaseText} '{existingType.SourceName}' in {existingType.HeaderFile.FilePath}({existingType.LineNumber})");
		}
	}

	/// <summary>
	/// Helper structure that gathers the three main types when doing engine or source searches
	/// </summary>
	/// <param name="TypeTableType">Type of table</param>
	/// <param name="TypeTable">The table of types</param>
	/// <param name="NameIndices">Indices for names</param>
	public record struct UhtSymbolTableSearch(UhtTypeTableType TypeTableType, UhtTypeTable TypeTable, UhtNameIndices NameIndices)
	{

		/// <summary>
		/// Find the given type in the type hierarchy
		/// </summary>
		/// <param name="modules"></param>
		/// <param name="startingType">Starting point for searches</param>
		/// <param name="options">Options controlling what is searched</param>
		/// <param name="name">Name of the type.</param>
		/// <param name="messageSite">If supplied, then a error message will be generated if the type can not be found</param>
		/// <param name="lineNumber">Source code line number requesting the lookup.</param>
		/// <returns>The located type of null if not found</returns>
		public readonly UhtType? FindEngineType(IReadOnlyList<UhtModule> modules, UhtType? startingType, 
			UhtFindOptions options, string name, IUhtMessageSite? messageSite = null, int lineNumber = -1)
		{
			// For engine name finds, check for a path name
			UhtValueFastList<UhtType> found = new();
			if (UhtUtilities.ExtractLongPathParts(name, out StringView moduleName, out StringView engineName))
			{
				UhtModule? module = modules.FirstOrDefault(x => x.ShortName == moduleName);
				if (module != null)
				{
					int symbolIndex = NameIndices.Find(engineName.ToString());
					found = TypeTable.FindTypesInPackage(module.ScriptPackage, options, symbolIndex);
				}
			}
			else
			{
				found = FindLocalOrHeaderOrGlobalTypes(startingType, options, NameIndices.Find(name));
			}

			if (found.Count != 1)
			{
				if (messageSite != null)
				{
					FindTypeError(messageSite, lineNumber, options, name, found);
				}
				return null;
			}
			return found[0];
		}

		/// <summary>
		/// Find the given type in the type hierarchy
		/// </summary>
		/// <param name="globalNamespace">The global namespace from the session</param>
		/// <param name="startingNamespace">If specified, this is the starting namespace when resolving relative identifiers</param>
		/// <param name="startingType">If specified, this represents the starting type to use when searching base/owner chain for a match</param>
		/// <param name="options">Options controlling what is searched</param>
		/// <param name="identifiers">Enumeration of identifiers.</param>
		/// <param name="messageSite">If supplied, then a error message will be generated if the type can not be found</param>
		/// <param name="lineNumber">Source code line number requesting the lookup.</param>
		/// <returns>The located type of null if not found</returns>
		public readonly UhtType? FindSourceType(UhtNamespace globalNamespace, UhtNamespace? startingNamespace, 
			UhtType? startingType, UhtFindOptions options, UhtTokenList identifiers, IUhtMessageSite? messageSite = null, int lineNumber = -1)
		{

			// Make sure the identifier list is something we can handle
			IReadOnlyList<UhtToken> tokens = identifiers.Tokens;
			int count = identifiers.Tokens.Count;
			if (count == 0 || identifiers.IsTemplate)
			{
				return null;
			}

			// If we have a starting type, then try it first
			UhtValueFastList<UhtType> found = new();
			if (startingType != null)
			{
				FindLocalTypes(startingType, options, tokens, 0, ref found);
			}

			// If nothing happened, try the namespaces
			if (found.Count == 0)
			{
				UhtNamespace? currentNamespace = startingNamespace == null || identifiers.IsAbsolute ? globalNamespace : startingNamespace;
				for (; currentNamespace != null; currentNamespace = currentNamespace.Parent)
				{

					// Descend the namespaces as far as we can
					int index = 0;
					UhtNamespace? foundNamespace = currentNamespace;
					for (; index < count - 1; index++)
					{
						UhtNamespace? scratch = foundNamespace.FindChild(tokens[index].Value.ToString());
						if (scratch != null)
						{
							foundNamespace = scratch;
						}
						else
						{
							break;
						}
					}

					// Locate the type in namespace
					int symbolIndex = NameIndices.Find(tokens[index].Value.ToString());
					UhtFindOptions scratchOptions = index == count - 1 ? options : options | UhtFindOptions.TypesMask;
					UhtValueFastList<UhtType> parentType = TypeTable.FindTypesInNamespace(foundNamespace, scratchOptions, symbolIndex);

					// Filter the results to avoid some level of duplicates
					parentType = FilterByModule(parentType, startingType?.Module);

					// Search for identifiers after this element
					found = FindTypesAtParentsFound(parentType, options, tokens, index);
					if (found.Count > 0)
					{
						break;
					}
				}
			}

			// Because we have instances of C++ declarations depending on using statements, fall back
			// to the original implementation that ignores namespaces if we can't find anything.
			if (found.Count == 0)
			{
				// TEMP: We are also using the old code to eliminate duplicates in unseen packages
				// TODO: we need to provide feedback when this happens since it would be good to remove
				found = FindFallbackTypes(startingType, options, tokens);
			}

			if (found.Count != 1)
			{
				if (messageSite != null)
				{
					FindTypeError(messageSite, lineNumber, options, identifiers.ToString(), found);
				}
				return null;
			}
			return found[0];
		}

		#region Helper method specific to handling an identifier list
		/// <summary>
		/// Given a collection of found types at the given position in the identifier list, search for any child elements
		/// </summary>
		/// <param name="parentsFound">Collection of found parents</param>
		/// <param name="options">Search options</param>
		/// <param name="identifiers">Identifiers being searched</param>
		/// <param name="index">Current index of the parent in the identifier list</param>
		/// <returns></returns>
		private readonly UhtValueFastList<UhtType> FindTypesAtParentsFound(UhtValueFastList<UhtType> parentsFound, UhtFindOptions options, IReadOnlyList<UhtToken> identifiers, int index)
		{
			int count = identifiers.Count; 

			// If we are at the end or there are no results, just return what we have
			if (parentsFound.Count == 0 || index == count - 1)
			{
				return parentsFound;
			}

			// Otherwise we have to recursive call
			UhtValueFastList<UhtType> found = new();
			bool isNextToLast = index == count - 2;
			foreach (UhtType type in parentsFound)
			{
				if (isNextToLast && type is UhtEnum)
				{
					found.Add(type);
				}
				else
				{
					UhtFindOptions scratchOptions = isNextToLast ? options : options | UhtFindOptions.TypesMask;
					FindLocalTypes(type, scratchOptions, identifiers, index + 1, ref found);
				}
			}
			return found; 
		}

		/// <summary>
		/// Find a local type on a series of identifiers. The starting type is a previously found UhtType.
		/// </summary>
		/// <param name="startingType">Starting point for the search</param>
		/// <param name="options">Search options</param>
		/// <param name="identifiers">Series of identifiers</param>
		/// <param name="startingIndex">Starting index in the identifiers</param>
		/// <param name="accumulatedFound">Found types to add additional finds to</param>
		private readonly void FindLocalTypes(UhtType startingType, UhtFindOptions options, IReadOnlyList<UhtToken> identifiers, int startingIndex, ref UhtValueFastList<UhtType> accumulatedFound)
		{
			int count = identifiers.Count;
			UhtType currentType = startingType;
			for (int currentIndex = startingIndex; currentIndex < identifiers.Count; currentIndex++)
			{
				bool isLast = currentIndex == count - 1;
				UhtFindOptions currentOptions = isLast ? options : (options | UhtFindOptions.TypesMask);
				int symbolIndex = NameIndices.Find(identifiers[currentIndex].Value.ToString());
				UhtValueFastList<UhtType> found = FindLocalTypes(currentType, currentOptions, symbolIndex);
				switch (found.Count)
				{
					case 0:
						return;

					case 1:
						{
							UhtType type = found[0];
							if (isLast)
							{
								accumulatedFound.Add(type);
								return;
							}
							else if (currentIndex == count - 2 && type is UhtEnum)
							{
								accumulatedFound.Add(type);
								return;
							}
							else
							{
								currentType = type;
							}
						}
						break;

					default:
						foreach (UhtType type in found)
						{
							if (isLast)
							{
								accumulatedFound.Add(type);
							}
							else if (currentIndex == count - 2 && type is UhtEnum)
							{
								accumulatedFound.Add(type);
								currentIndex++; // simulate consuming all identifiers
							}
							else
							{
								FindLocalTypes(type, options, identifiers, currentIndex + 1, ref accumulatedFound);
							}
						}
						return;
				}
			}
		}
		#endregion

		#region Fallback implementation needed for cases where types are hidden behind using aliases that UHT doesnt know about
		/// <summary>
		/// Old style find used to catch a few instances where the type definition is depending on a "using"
		/// statement that UHT doesn't parse. 
		/// </summary>
		/// <param name="startingType"></param>
		/// <param name="options"></param>
		/// <param name="identifiers"></param>
		/// <returns></returns>
		private readonly UhtValueFastList<UhtType> FindFallbackTypes(UhtType? startingType, UhtFindOptions options, IReadOnlyList<UhtToken> identifiers)
		{
			int count = identifiers.Count;
			if (count == 0)
			{
				return new();
			}
			else if (count == 1)
			{
				return FindLocalOrHeaderOrGlobalTypes(startingType, options,
					NameIndices.Find(identifiers[0].Value.ToString()));
			}
			else
			{
				return FindTypeTwoNamesInternal(startingType, options,
					NameIndices.Find(identifiers[^2].Value.ToString()),
					NameIndices.Find(identifiers[^1].Value.ToString()));
			}
		}

		/// <summary>
		/// Find the given type in the type hierarchy
		/// </summary>
		/// <param name="startingType">Starting point for searches</param>
		/// <param name="options">Options controlling what is searched</param>
		/// <param name="firstSymbolIndex">Index of the first symbol name</param>
		/// <param name="secondSymbolIndex">index of the second symbol name used by delegates in classes and namespace enumerations</param>
		/// <returns>Collection of found symbols</returns>
		private readonly UhtValueFastList<UhtType> FindTypeTwoNamesInternal(UhtType? startingType, UhtFindOptions options, int firstSymbolIndex, int secondSymbolIndex)
		{
			// If we have two names
			if (secondSymbolIndex != 0)
			{
				if (options.HasAnyFlags(UhtFindOptions.DelegateFunction | UhtFindOptions.Enum))
				{
					UhtFindOptions subOptions = UhtFindOptions.NoParents | (options & ~UhtFindOptions.TypesMask) | (options & UhtFindOptions.Enum);
					if (options.HasAnyFlags(UhtFindOptions.DelegateFunction))
					{
						subOptions |= UhtFindOptions.Class;
					}
					UhtValueFastList<UhtType> found = FindLocalOrHeaderOrGlobalTypes(startingType, subOptions, firstSymbolIndex);
					switch (found.Count)
					{
						case 0:
							return FindLocalOrHeaderOrGlobalTypes(startingType, options, secondSymbolIndex);

						case 1:
							{
								UhtType type = found[0];
								if (type is UhtEnum)
								{
									return found;
								}
								if (type is UhtClass)
								{
									return FindLocalOrHeaderOrGlobalTypes(type, UhtFindOptions.DelegateFunction | UhtFindOptions.NoParents | (options & ~UhtFindOptions.TypesMask), secondSymbolIndex);
								}
							}
							break;

						default:
							return found;
					}
				}

				// Just try to match the second name normally
				return FindLocalOrHeaderOrGlobalTypes(startingType, options, secondSymbolIndex);
			}

			// Perform the lookup for just a single name
			return FindLocalOrHeaderOrGlobalTypes(startingType, options, firstSymbolIndex);
		}
		#endregion

		#region Methods the search for a single symbol index

		/// <summary>
		/// Lookup a type using only the FindLocalType method on UhtType.  This handles both the super and outer chain search.
		/// </summary>
		/// <param name="startingType">Starting type used to limit the scope of the search.</param>
		/// <param name="options">Options controlling what is search and what is returned.</param>
		/// <param name="symbolIndex">Index of the symbol being found</param>
		/// <returns>Collection of found symbols</returns>
		private readonly UhtValueFastList<UhtType> FindLocalTypes(UhtType startingType, UhtFindOptions options, int symbolIndex)
		{

			// The outer loop scans the outer chain
			for (UhtType? currentType = startingType; currentType != null; currentType = currentType.Outer)
			{

				// The inner loop scans the inner chain
				for (UhtType? currentSuperType = currentType; currentSuperType != null;)
				{

					// Don't check this type if it is the starting type and we have NoSelf set 
					if (currentSuperType != startingType || !options.HasAnyFlags(UhtFindOptions.NoSelf))
					{
						UhtValueFastList<UhtType> found = currentSuperType.FindLocalType(TypeTableType, options, symbolIndex);
						if (found.Count > 0)
						{
							return found;
						}
					}

					// If NoParents is set, then don't follow the super chain
					if (options.HasAnyFlags(UhtFindOptions.NoParents))
					{
						break;
					}

					// Follow the super chain
					currentSuperType = currentSuperType switch
					{
						UhtStruct structObj => structObj.Super,
						_ => null,
					};
				}

				// If we aren't doing outer chain, break
				if (options.HasAnyFlags(UhtFindOptions.NoOuter))
				{
					break;
				}
			}
			return new();
		}

		/// <summary>
		/// Find the given type in the type hierarchy
		/// </summary>
		/// <param name="startingType">Starting point for searches</param>
		/// <param name="options">Options controlling what is searched</param>
		/// <param name="symbolIndex">Index of the symbol being searched.</param>
		/// <returns>Collection of found symbols</returns>
		private readonly UhtValueFastList<UhtType> FindLocalOrHeaderOrGlobalTypes(UhtType? startingType, UhtFindOptions options, int symbolIndex)
		{
			if (symbolIndex == 0)
			{
				return new();
			}

			// If we have a starting type, search their local symbol tables first
			if (startingType != null)
			{
				UhtValueFastList<UhtType> found = FindLocalTypes(startingType, options, symbolIndex);
				if (found.Count > 0)
				{
					return found;
				}
			}

			// Get the type list 
			if (!TypeTable.TryGetTypeList(symbolIndex, out UhtValueFastList<UhtTypeRef> typeList))
			{
				return new();
			}

			// If we have a header
			UhtHeaderFile? headerFile = startingType != null && startingType.HasHeaderFile ? startingType.HeaderFile : null;
			if (headerFile != null)
			{

				// First try to locate in this specific header file
				UhtValueFastList<UhtType> found = typeList.FindTypesInHeader(headerFile, options);
				if (found.Count > 0)
				{
					return found;
				}

				// Try any header file included by this header... this doesn't consider included files included in the included files
				if (!options.HasAnyFlags(UhtFindOptions.NoIncludes))
				{
					foreach (UhtHeaderFile includedFile in headerFile.IncludedHeaders)
					{
						found = typeList.FindTypesInHeader(includedFile, options);
						if (found.Count > 0)
						{
							return found;
						}
					}
				}
			}

			// Global search.  Match anything that has an owner of parent
			return !options.HasAnyFlags(UhtFindOptions.NoGlobal) ? typeList.FindTypes(options) : new();
		}
		#endregion

		#region Helper methods
		/// <summary>
		/// Generate an error message for when a given symbol wasn't found.  The text will contain the list of types that the symbol must be
		/// </summary>
		/// <param name="messageSite">Destination for the message</param>
		/// <param name="lineNumber">Line number generating the error</param>
		/// <param name="options">Collection of required types</param>
		/// <param name="name">The name of the symbol</param>
		/// <param name="found">Collection of found types used to generate ambiguous errors</param>
		private readonly void FindTypeError(IUhtMessageSite messageSite, int lineNumber, UhtFindOptions options, ReadOnlySpan<char> name, UhtValueFastList<UhtType> found)
		{
			List<string> types = [];
			if (options.HasAnyFlags(UhtFindOptions.Enum))
			{
				types.Add("'enum'");
			}
			if (options.HasAnyFlags(UhtFindOptions.ScriptStruct))
			{
				types.Add("'struct'");
			}
			if (options.HasAnyFlags(UhtFindOptions.Class))
			{
				types.Add("'class'");
			}
			if (options.HasAnyFlags(UhtFindOptions.DelegateFunction))
			{
				types.Add("'delegate'");
			}
			if (options.HasAnyFlags(UhtFindOptions.Function))
			{
				types.Add("'function'");
			}
			if (options.HasAnyFlags(UhtFindOptions.Property))
			{
				types.Add("'property'");
			}

			if (found.Count > 1)
			{
				List<string> text = [];
				switch (TypeTableType)
				{
					case UhtTypeTableType.Engine:
						text.Add($"The type {UhtUtilities.MergeTypeNames(types, "or")} with name '{name}' is ambiguous.  Add the package name to make it unique.");
						foreach (UhtType type in found)
						{
							text.Add($"   could be '{type.PathName}' defined in '{type.HeaderFile.ModuleRelativeFilePath}'");
						}
						break;

					case UhtTypeTableType.Source:
						text.Add($"The type {UhtUtilities.MergeTypeNames(types, "or")} with name '{name}' is ambiguous.  Add the namespace to make it unique.");
						foreach (UhtType type in found)
						{
							if (type is UhtField field)
							{
								text.Add($"   could be '{field.FullyQualifiedSourceName}' defined in '{type.HeaderFile.ModuleRelativeFilePath}'");
							}
							else
							{
								text.Add($"   could be '{type.SourceName}' defined in '{type.HeaderFile.ModuleRelativeFilePath}'");
							}
						}
						break;

					default:
						throw new UhtIceException("Unexpected type table type");
				}
				messageSite.LogError(lineNumber, String.Join(Environment.NewLine, text));
			}
			else
			{
				messageSite.LogError(lineNumber, $"Unable to find {UhtUtilities.MergeTypeNames(types, "or")} with name '{name}'");
			}
		}

		/// <summary>
		/// Filter the types by the given module
		/// </summary>
		/// <param name="found">Collection of types to filter</param>
		/// <param name="module">Module and dependencies to include</param>
		/// <returns>The filtered collection</returns>
		public static UhtValueFastList<UhtType> FilterByModule(UhtValueFastList<UhtType> found, UhtModule? module)
		{
			// If we have no elements to filter or no module was specified, then return original collection
			if (found.Count == 0 || module == null)
			{
				return found;
			}

			// Filter the collection first by the specified module
			UhtValueFastList<UhtType> scratch = new();
			foreach (UhtType type in found)
			{
				if (type.Module == module)
				{
					scratch.Add(type);
				}
			}

			// If we have no results then filter by the module dependencies
			if (scratch.Count == 0)
			{
				foreach (UhtType type in found)
				{
					if (module.ModuleDependencies.Contains(type.Module))
					{
						scratch.Add(type);
					}
				}
			}
			return scratch;
		}
		#endregion
	}

	/// <summary>
	/// Read-only version of a name table.  Used to fetch the symbol table type and 
	/// lookup name indices.
	/// </summary>
	public interface IUhtReadOnlyNameTable
	{
		/// <summary>
		/// Return the type of symbol table this is
		/// </summary>
		public UhtTypeTableType TypeTableType { get; }

		/// <summary>
		/// Return the symbol index associated with the given name
		/// </summary>
		/// <param name="name">Name being searched</param>
		/// <returns>Index or zero if not found</returns>
		public int FindName(string name);
	}

	/// <summary>
	/// Writable name table
	/// </summary>
	public interface IUhtNameTable : IUhtReadOnlyNameTable
	{
		/// <summary>
		/// Add the given name to the cased symbol table
		/// </summary>
		/// <param name="name"></param>
		/// <returns></returns>
		public int AddName(string name);

	}

	/// <summary>
	/// Read only version of the source symbol table
	/// </summary>
	public interface IUhtReadOnlySourceSymbolTable : IUhtReadOnlyNameTable
	{
		/// <summary>
		/// Find the given type in the type hierarchy
		/// </summary>
		/// <param name="startingNamespace">If specified, this is the starting namespace when resolving relative identifiers</param>
		/// <param name="startingType">If specified, this represents the starting type to use when searching base/owner chain for a match</param>
		/// <param name="options">Options controlling what is searched</param>
		/// <param name="identifiers">Enumeration of identifiers.</param>
		/// <param name="messageSite">If supplied, then a error message will be generated if the type can not be found</param>
		/// <param name="lineNumber">Source code line number requesting the lookup.</param>
		/// <returns>The located type of null if not found</returns>
		public UhtType? FindType(UhtNamespace? startingNamespace, UhtType? startingType, UhtFindOptions options, UhtTokenList identifiers, IUhtMessageSite? messageSite = null, int lineNumber = -1);

		/// <summary>
		/// Given an existing and a new instance, replace the given type in the symbol table.
		/// This is used by the property resolution system to replace properties created during
		/// the parsing phase that couldn't be resoled until after all headers are parsed.
		/// 
		/// NOTE: This is considered a ReadOnly method even though it does modify the table.  This is ok
		/// since replacing the type only modifies an existing entry and doesn't add/remove entries.
		/// </summary>
		/// <param name="oldType"></param>
		/// <param name="newType"></param>
		public void ReplaceType(UhtType oldType, UhtType newType);
	}

	/// <summary>
	/// Writable version of the source symbol table
	/// </summary>
	public interface IUhtSourceSymbolTable : IUhtReadOnlySourceSymbolTable, IUhtNameTable
	{

		/// <summary>
		/// Add the given type to the symbol table.
		/// </summary>
		/// <param name="type">The type to be added</param>
		public void AddType(UhtType type);
	}

	/// <summary>
	/// Read only version of the engine symbol table
	/// </summary>
	public interface IUhtReadOnlyEngineSymbolTable : IUhtReadOnlyNameTable
	{
		/// <summary>
		/// Find the given type in the type hierarchy
		/// </summary>
		/// <param name="startingType">Starting point for searches</param>
		/// <param name="options">Options controlling what is searched</param>
		/// <param name="name">Name of the type.</param>
		/// <param name="messageSite">If supplied, then a error message will be generated if the type can not be found</param>
		/// <param name="lineNumber">Source code line number requesting the lookup.</param>
		/// <returns>The located type of null if not found</returns>
		public UhtType? FindType(UhtType? startingType, UhtFindOptions options, string name, IUhtMessageSite? messageSite = null, int lineNumber = -1);

		/// <summary>
		/// Given an existing and a new instance, replace the given type in the symbol table.
		/// This is used by the property resolution system to replace properties created during
		/// the parsing phase that couldn't be resoled until after all headers are parsed.
		/// 
		/// NOTE: This is considered a ReadOnly method even though it does modify the table.  This is ok
		/// since replacing the type only modifies an existing entry and doesn't add/remove entries.
		/// </summary>
		/// <param name="oldType"></param>
		/// <param name="newType"></param>
		public void ReplaceType(UhtType oldType, UhtType newType);

		/// <summary>
		/// Given the name of a regular enum value, return the enum type
		/// </summary>
		/// <param name="name">Enum value</param>
		/// <returns>Associated regular enum type or null if not found or enum isn't a regular enum.</returns>
		public UhtEnum? FindRegularEnumValue(string name);
	}

	/// <summary>
	/// Writable version of the engine symbol table
	/// </summary>
	public interface IUhtEngineSymbolTable : IUhtReadOnlyEngineSymbolTable, IUhtNameTable
	{

		/// <summary>
		/// Add the given type to the symbol table.
		/// </summary>
		/// <param name="type">The type to be added</param>
		public void AddType(UhtType type);
	}

	/// <summary>
	/// Implementation of all the source symbol table interfaces
	/// </summary>
	public class UhtSourceSymbolTable : IUhtSourceSymbolTable
	{
		private readonly UhtNamespace _globalNamespace;

		/// <summary>
		/// Symbol table for names as they appear in the C++ source.  This is case sensitive
		/// </summary>
		private readonly UhtTypeTable _sourceTypes = new(1 << 18);

		/// <summary>
		/// Dictionary that maps a cased string to an index
		/// </summary>
		private readonly UhtNameIndices _sourceIndices = new(StringComparer.Ordinal, 1 << 18);

		/// <summary>
		/// Return the symbol table search structure for source searches
		/// </summary>
		private readonly UhtSymbolTableSearch _sourceSearch;

		/// <inheritdoc/>
		public UhtTypeTableType TypeTableType => UhtTypeTableType.Source;

		/// <summary>
		/// Construct a new source symbol table
		/// </summary>
		/// <param name="globalNamespace">The root C++ namespace</param>
		public UhtSourceSymbolTable(UhtNamespace globalNamespace)
		{
			_globalNamespace = globalNamespace;
			_sourceSearch = new(UhtTypeTableType.Source, _sourceTypes, _sourceIndices);
		}

		/// <inheritdoc/>
		public int AddName(string name)
		{
			return _sourceIndices.Add(name);
		}

		/// <inheritdoc/>
		public int FindName(string name)
		{
			return _sourceIndices.Find(name);
		}

		/// <inheritdoc/>
		public void AddType(UhtType type)
		{
			UhtEngineType engineExtendedType = type.EngineType;
			if (engineExtendedType.ToFindOptions != UhtFindOptions.None)
			{
				_sourceTypes.Add(type, _sourceIndices.Add(type.SourceName));
			}
		}

		/// <inheritdoc/>
		public UhtType? FindType(UhtNamespace? startingNamespace, UhtType? startingType, UhtFindOptions options, UhtTokenList identifiers, IUhtMessageSite? messageSite = null, int lineNumber = -1)
		{
			UhtSymbolTableErrors.ValidateFindOptions(options);
			return _sourceSearch.FindSourceType(_globalNamespace, startingNamespace, startingType, options, identifiers, messageSite, lineNumber);
		}

		/// <inheritdoc/>
		public void ReplaceType(UhtType oldType, UhtType newType)
		{
			_sourceTypes.Replace(oldType, newType, FindName(oldType.SourceName), true);
		}
	}

	/// <summary>
	/// Implementation of all the engine symbol table interfaces
	/// </summary>
	public class UhtEngineSymbolTable : IUhtEngineSymbolTable
	{
		/// <summary>
		/// Pair that represents a specific value for an enumeration
		/// </summary>
		private struct EnumAndValue
		{
			public UhtEnum Enum { get; set; }
			public long Value { get; set; }
		}

		/// <summary>
		/// Collection of reserved names
		/// </summary>
		private static readonly HashSet<string> s_reservedNames = ["none"];

		private readonly IReadOnlyList<UhtModule> _modules;

		/// <summary>
		/// Dictionary of all enum::value pairs. This is only used by FindRegularEnumValue.
		/// </summary>
		private readonly Dictionary<string, EnumAndValue> _fullEnumValueLookup = [];

		/// <summary>
		/// Dictionary of all enum names. This is only used by FindRegularEnumValue.
		/// </summary>
		private readonly Dictionary<string, UhtEnum> _shortEnumValueLookup = [];

		/// <summary>
		/// Symbol table for the engine names derived from the source name.  This is case insensitive
		/// </summary>
		private readonly UhtTypeTable _engineTypes = new(1 << 18);

		/// <summary>
		/// Dictionary that maps a caseless string to an index
		/// </summary>
		private readonly UhtNameIndices _engineIndices = new(StringComparer.OrdinalIgnoreCase, 1 << 18);

		/// <summary>
		/// Return the symbol table search structure for engine searches
		/// </summary>
		private readonly UhtSymbolTableSearch _engineSearch;

		/// <inheritdoc/>
		public UhtTypeTableType TypeTableType => UhtTypeTableType.Engine;

		/// <summary>
		/// Construct an instance of the engine symbol table
		/// </summary>
		/// <param name="modules">Collection of known modules</param>
		public UhtEngineSymbolTable(IReadOnlyList<UhtModule> modules)
		{
			_modules = modules;
			_engineSearch = new(UhtTypeTableType.Engine, _engineTypes, _engineIndices);
		}

		/// <inheritdoc/>
		public int AddName(string name)
		{
			return _engineIndices.Add(name);
		}

		/// <inheritdoc/>
		public int FindName(string name)
		{
			return _engineIndices.Find(name);
		}

		/// <inheritdoc/>
		public void AddType(UhtType type)
		{
			if (type is UhtEnum enumObj)
			{
				//COMPATIBILITY-TODO: We can get more reliable results by only adding regular enums to the table
				// and then in the lookup code in the property system to look for the '::' and just lookup
				// the raw enum name.  In UHT we only care about the enum and not the value.
				//
				// The current algorithm has issues with two cases:
				//
				//		EnumNamespaceName::EnumTypeName::Value - Where the enum type name is included with a namespace enum
				//		EnumName::Value - Where the value is defined in terms that can't be parsed.  The -1 check causes it
				//			to be kicked out.
				//if (Enum.CppForm == UhtEnumCppForm.Regular)
				//{
				//	foreach (UhtEnumValue Value in Enum.EnumValues)
				//	{
				//		RegularEnumValueLookup.Add(Value.Name.ToString(), Enum);
				//	}
				//}
				bool addShortNames = enumObj.CppForm == UhtEnumCppForm.Namespaced || enumObj.CppForm == UhtEnumCppForm.EnumClass;
				string checkName = $"{enumObj.SourceName}::";
				foreach (UhtEnumValue value in enumObj.EnumValues)
				{
					if (!_fullEnumValueLookup.TryAdd(value.Name, new EnumAndValue { Enum = enumObj, Value = value.Value }))
					{
						//TODO - add a warning
					}
					if (addShortNames)
					{
						if (value.Name.StartsWith(checkName, StringComparison.Ordinal))
						{
							_shortEnumValueLookup.TryAdd(value.Name[checkName.Length..], enumObj);
						}
					}
				}
			}

			UhtEngineType engineExtendedType = type.EngineType;

			if (engineExtendedType.ToFindOptions != UhtFindOptions.None && engineExtendedType.HasEngineName)
			{
				if (engineExtendedType.MustNotBeReserved)
				{
					if (s_reservedNames.Contains(type.EngineName))
					{
						type.HeaderFile.LogError(type.LineNumber, $"{engineExtendedType.CapitalizedText} '{type.EngineName}' uses a reserved type name.");
					}
				}

				int caselessSymbolIndex = _engineIndices.Add(type.EngineName);
				UhtFindOptions uniqueOptions = engineExtendedType.EngineNameGloballyUniqueFindOptions;
				if (uniqueOptions != UhtFindOptions.None)
				{
					UhtValueFastList<UhtType> found = _engineTypes.FindTypesInPackage(type.Package, uniqueOptions, caselessSymbolIndex);
					foreach (UhtType existingType in found)
					{
						UhtSymbolTableErrors.DuplicateEngineNameError(type, existingType);
					}
				}
				_engineTypes.Add(type, caselessSymbolIndex);
			}
		}

		/// <inheritdoc/>
		public UhtType? FindType(UhtType? startingType, UhtFindOptions options, string name, IUhtMessageSite? messageSite = null, int lineNumber = -1)
		{
			UhtSymbolTableErrors.ValidateFindOptions(options);
			return _engineSearch.FindEngineType(_modules, startingType, options, name, messageSite, lineNumber);
		}

		/// <inheritdoc/>
		public void ReplaceType(UhtType oldType, UhtType newType)
		{
			_engineTypes.Replace(oldType, newType, FindName(oldType.EngineName), true);
		}

		/// <inheritdoc/>
		public UhtEnum? FindRegularEnumValue(string name)
		{
			//COMPATIBILITY-TODO - See comment below on a more robust version of the enum lookup
			//if (RegularEnumValueLookup.TryGetValue(name, out UhtEnum? enumObj))
			//{
			//	return enumObj;
			//}
			if (_fullEnumValueLookup.TryGetValue(name, out EnumAndValue value))
			{
				if (value.Value != -1)
				{
					return value.Enum;
				}
			}

			if (!name.Contains("::", StringComparison.Ordinal) && _shortEnumValueLookup.TryGetValue(name, out UhtEnum? enumObj))
			{
				return enumObj;
			}
			return null;
		}
	}
}
