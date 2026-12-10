// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using EpicGames.Core;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Types;
using EpicGames.UHT.Verse.Tokenizer;
using EpicGames.UHT.Verse.Types;
using EpicGames.UHT.Verse.Utils;

namespace EpicGames.UHT.Utils
{
	#region Name table
	/// <summary>
	/// Container for mapping between a symbol name and a unique index
	/// </summary>
	/// <remarks>
	/// Create an instance of the symbol dictionary 
	/// </remarks>
	/// <param name="comparer">Used to select either cased or caseless</param>
	/// <param name="capacity">Initial dictionary capacity, sized by the global tables to avoid
	/// repeated rehashes while interning hundreds of thousands of names</param>
	public class UhtNameTable(StringComparer comparer, int capacity = 0)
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
	#endregion

	#region Type references
	/// <summary>
	/// Interface that implements a comparator with the given class type. 
	/// </summary>
	/// <typeparam name="TType">The type being referenced</typeparam>
	public interface IUhtTypeRefComparator<TType> where TType : class
	{
		/// <summary>
		/// Test to see if the given type matches the type in the reference
		/// </summary>
		/// <param name="type"></param>
		/// <returns>True if they match</returns>
		public bool IsSameType(TType type);
	}

	/// <summary>
	/// Represents a possible match
	/// </summary>
	public record struct UhtTypeRef(UhtType Type, UhtFindOptions MatchOptions) : IUhtTypeRefComparator<UhtType>
	{
		/// <inheritdoc/>
		public readonly bool IsSameType(UhtType type) => Type == type;
	}

	/// <summary>
	/// Represents a possible match
	/// </summary>
	public record struct UhtVerseTypeRef(UhtVerseType Type, UhtVerseFindOptions MatchOptions) : IUhtTypeRefComparator<UhtVerseType>
	{
		/// <inheritdoc/>
		public readonly bool IsSameType(UhtVerseType type) => Type == type;
	}
	static class UhtSymbolTableTypeExtensions
	{
		extension(UhtType type)
		{
			public UhtTypeRef ToTypeRef() => new(type, type.EngineType.ToFindOptions);
		}
	}
	#endregion

	#region Type tables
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

		/// <summary>
		/// Search the verse type table
		/// </summary>
		Verse,
	}

	/// <summary>
	/// Symbol table
	/// </summary>
	/// <remarks>
	/// Constructs a new symbol table.
	/// </remarks>
	/// <typeparam name="TTypeRef">Type of the entries</typeparam>
	/// <typeparam name="TType">Type being referenced by the entries</typeparam>
	public readonly struct UhtTypeTable<TTypeRef, TType>
		where TTypeRef : struct, IUhtTypeRefComparator<TType>
		where TType : class
	{
		/// <summary>
		/// Case name lookup table that returns the symbol index and the case index
		/// </summary>
		private readonly Dictionary<int, UhtValueFastList<TTypeRef>> _dictionary;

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
		/// <param name="typeRef">The type and matching options being added</param>
		/// <param name="symbolIndex">Index of the symbol name</param>
		public void Add(TTypeRef typeRef, int symbolIndex)
		{
			if (symbolIndex == 0)
			{
				throw new UhtIceException("Attempt to add a symbol with a zero index");
			}
			ref UhtValueFastList<TTypeRef> list = ref CollectionsMarshal.GetValueRefOrAddDefault(_dictionary, symbolIndex, out bool _);
			list.Add(typeRef);
		}

		/// <summary>
		/// Replace an entry in the symbol table.  This is used during property resolution to replace the 
		/// parser property (which could not resolve the property prior to the symbol table being created)
		/// with the fully resolved property.
		/// </summary>
		/// <param name="oldType">The old type being replaced.</param>
		/// <param name="newTypeRef">The new type.</param>
		/// <param name="symbolIndex">Index of the symbol name</param>
		/// <param name="throwOnNotFound">If true, throw if not found</param>
		/// <exception cref="UhtIceException">Thrown if the symbol wasn't found.</exception>
		public bool Replace(TType oldType, TTypeRef newTypeRef, int symbolIndex, bool throwOnNotFound)
		{
			if (symbolIndex == 0)
			{
				throw new UhtIceException("Attempt to replace a type where the name doesn't already exist");
			}
			if (!UpdateSymbol(oldType, newTypeRef, symbolIndex))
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
		/// <param name="newTypeRef">New type</param>
		/// <param name="symbolIndex">Index of the symbol name</param>
		/// <returns>True if an entry was updated</returns>
		private bool UpdateSymbol(TType oldType, TTypeRef newTypeRef, int symbolIndex)
		{
			ref UhtValueFastList<TTypeRef> list = ref CollectionsMarshal.GetValueRefOrNullRef(_dictionary, symbolIndex);
			if (!Unsafe.IsNullRef(ref list))
			{
				for (int index = 0, count = list.Count; index < count; index++)
				{
					if (list[index].IsSameType(oldType))
					{
						list[index] = newTypeRef;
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
		public bool TryGetTypeList(int symbolIndex, out UhtValueFastList<TTypeRef> typeList)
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
	#endregion

	#region Extension methods for type references and type tables
	/// <summary>
	/// Collection of helper methods to perform finds
	/// </summary>
	static class UhtTypeRefListFindExtensions
	{
		extension(UhtValueFastList<UhtTypeRef> typeList)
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

		extension(UhtValueFastList<UhtVerseTypeRef> typeList)
		{
			/// <summary>
			/// Enumerate through the types and add any that match the supplied function to the returned list.
			/// </summary>
			/// <param name="selectionFunction">Filtering function</param>
			/// <returns>Collection of filtered types</returns>
			public UhtValueFastList<UhtVerseType> FindTypes(Func<UhtVerseTypeRef, bool> selectionFunction)
			{
				UhtValueFastList<UhtVerseType> found = new();
				foreach (UhtVerseTypeRef typeRef in typeList)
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
			public UhtValueFastList<UhtVerseType> FindTypes(UhtVerseFindOptions options)
			{
				return typeList.FindTypes((typeRef) => typeRef.MatchOptions.HasAnyFlags(options));
			}
		}
	}

	/// <summary>
	/// Collection of helper methods to perform finds
	/// </summary>
	static class UhtTypeTableFindExtensions
	{
		extension(UhtTypeTable<UhtTypeRef, UhtType> typeTable)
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
			{
				if (!typeTable.TryGetTypeList(symbolIndex, out UhtValueFastList<UhtTypeRef> typeList))
				{
					return new();
				}

				// Types that ScriptPackage puts in another module's package have their own package object with that
				// package's name. They are in the same package at runtime, so they match by name, which at runtime ignores case.
				return typeList.FindTypes((typeRef) => typeRef.MatchOptions.HasAnyFlags(options) &&
					(typeRef.Type.Outer == package || (typeRef.Type.Outer is UhtPackage outerPackage &&
					(outerPackage.IsSharedScriptPackage || package.IsSharedScriptPackage) &&
					String.Equals(outerPackage.SourceName, package.SourceName, StringComparison.OrdinalIgnoreCase))));
			}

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

		extension(UhtTypeTable<UhtVerseTypeRef, UhtVerseType> typeTable)
		{

			/// <summary>
			/// Lookup the given name
			/// </summary>
			/// <param name="options">Options controlling what is search and what is returned.</param>
			/// <param name="symbolIndex">Index of the symbol name</param>
			/// <returns>Collection of found symbols.</returns>
			public UhtValueFastList<UhtVerseType> FindTypes(UhtVerseFindOptions options, int symbolIndex)
				=> typeTable.TryGetTypeList(symbolIndex, out UhtValueFastList<UhtVerseTypeRef> typeList) ? typeList.FindTypes(options) : new();
		}
	}
	#endregion

	#region Helper methods to raise errors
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
		/// Verify that the options are valid.  Will also check to make sure the symbol table has been populated.
		/// </summary>
		/// <param name="options">Find options</param>
		public static void ValidateFindOptions(UhtVerseFindOptions options)
		{
			UhtVerseFindOptions typeOptions = options & UhtVerseFindOptions.TypesMask;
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
	#endregion

	#region Helper table search code for both source and engine name symbol tables
	/// <summary>
	/// Helper structure that gathers the three main types when doing engine or source searches
	/// </summary>
	/// <param name="TypeTableType">Type of table</param>
	/// <param name="TypeTable">The table of types</param>
	/// <param name="NameIndices">Indices for names</param>
	public record struct UhtSymbolTableSearch(UhtTypeTableType TypeTableType, UhtTypeTable<UhtTypeRef, UhtType> TypeTable, UhtNameTable NameIndices)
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
	#endregion

	#region Base symbol table definition that implements the name table methods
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
	/// Base class for all symbol tables that implements the name indices and defines the type table
	/// </summary>
	/// <remarks>
	/// Construct the core elements of a symbol table
	/// </remarks>
	/// <param name="typeTableType"></param>
	/// <param name="nameComparer"></param>
	/// <param name="reserveCount"></param>
	public class UhtSymbolTableBase<TTypeRef, TType>(UhtTypeTableType typeTableType, StringComparer nameComparer, int reserveCount) : IUhtNameTable
		where TTypeRef : struct, IUhtTypeRefComparator<TType>
		where TType : class
	{
		/// <summary>
		/// Symbol table for names as they appear in the C++ source.  This is case sensitive
		/// </summary>
		protected UhtTypeTable<TTypeRef, TType> Types { get; } = new(reserveCount);

		/// <summary>
		/// Dictionary that maps a cased string to an index
		/// </summary>
		protected UhtNameTable Indices { get; } = new(nameComparer, reserveCount);

		/// <summary>
		/// Return the type of symbol table this is
		/// </summary>
		public UhtTypeTableType TypeTableType { get; } = typeTableType;

		/// <summary>
		/// Return the symbol index associated with the given name
		/// </summary>
		/// <param name="name">Name being searched</param>
		/// <returns>Index or zero if not found</returns>
		public int FindName(string name)
		{
			return Indices.Find(name);
		}

		/// <summary>
		/// Add the given name to the cased symbol table
		/// </summary>
		/// <param name="name"></param>
		/// <returns></returns>
		public int AddName(string name)
		{
			return Indices.Add(name);
		}
	}
	#endregion

	#region Source name symbol table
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
	/// Implementation of all the source symbol table interfaces
	/// </summary>
	public class UhtSourceSymbolTable : UhtSymbolTableBase<UhtTypeRef, UhtType>, IUhtSourceSymbolTable
	{
		private readonly UhtNamespace _globalNamespace;

		/// <summary>
		/// Return the symbol table search structure for source searches
		/// </summary>
		private readonly UhtSymbolTableSearch _search;

		/// <summary>
		/// Construct a new source symbol table
		/// </summary>
		/// <param name="globalNamespace">The root C++ namespace</param>
		public UhtSourceSymbolTable(UhtNamespace globalNamespace)
			: base(UhtTypeTableType.Source, StringComparer.Ordinal, 1 << 18)
		{			
			_globalNamespace = globalNamespace;
			_search = new(UhtTypeTableType.Source, Types, Indices);
		}

		/// <inheritdoc/>
		public void AddType(UhtType type)
		{
			UhtTypeRef typeRef = type.ToTypeRef();
			if (typeRef.MatchOptions != UhtFindOptions.None)
			{
				Types.Add(typeRef, Indices.Add(type.SourceName));
			}
		}

		/// <inheritdoc/>
		public UhtType? FindType(UhtNamespace? startingNamespace, UhtType? startingType, UhtFindOptions options, UhtTokenList identifiers, IUhtMessageSite? messageSite = null, int lineNumber = -1)
		{
			UhtSymbolTableErrors.ValidateFindOptions(options);
			if (startingNamespace == null && startingType != null)
			{
				startingNamespace = startingType is UhtField fieldObj ? fieldObj.Namespace : null;
			}
			return _search.FindSourceType(_globalNamespace, startingNamespace, startingType, options, identifiers, messageSite, lineNumber);
		}

		/// <inheritdoc/>
		public void ReplaceType(UhtType oldType, UhtType newType)
		{
			Types.Replace(oldType, newType.ToTypeRef(), FindName(oldType.SourceName), true);
		}
	}
	#endregion

	#region Engine name symbol table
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
	/// Implementation of all the engine symbol table interfaces
	/// </summary>
	public class UhtEngineSymbolTable : UhtSymbolTableBase<UhtTypeRef, UhtType>, IUhtEngineSymbolTable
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
		/// Return the symbol table search structure for engine searches
		/// </summary>
		private readonly UhtSymbolTableSearch _search;

		/// <summary>
		/// Construct an instance of the engine symbol table
		/// </summary>
		/// <param name="modules">Collection of known modules</param>
		public UhtEngineSymbolTable(IReadOnlyList<UhtModule> modules)
			: base(UhtTypeTableType.Engine, StringComparer.OrdinalIgnoreCase, 1 << 18)
		{
			_modules = modules;
			_search = new(UhtTypeTableType.Engine, Types, Indices);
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

				int caselessSymbolIndex = Indices.Add(type.EngineName);
				UhtFindOptions uniqueOptions = engineExtendedType.EngineNameGloballyUniqueFindOptions;
				if (uniqueOptions != UhtFindOptions.None)
				{
					UhtValueFastList<UhtType> found = Types.FindTypesInPackage(type.Package, uniqueOptions, caselessSymbolIndex);
					foreach (UhtType existingType in found)
					{
						UhtSymbolTableErrors.DuplicateEngineNameError(type, existingType);
					}
				}
				Types.Add(type.ToTypeRef(), caselessSymbolIndex);
			}
		}

		/// <inheritdoc/>
		public UhtType? FindType(UhtType? startingType, UhtFindOptions options, string name, IUhtMessageSite? messageSite = null, int lineNumber = -1)
		{
			UhtSymbolTableErrors.ValidateFindOptions(options);
			return _search.FindEngineType(_modules, startingType, options, name, messageSite, lineNumber);
		}

		/// <inheritdoc/>
		public void ReplaceType(UhtType oldType, UhtType newType)
		{
			Types.Replace(oldType, newType.ToTypeRef(), FindName(oldType.EngineName), true);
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
	#endregion

	#region Verse name symbol table
	/// <summary>
	/// Read only version of the verse symbol table
	/// </summary>
	public interface IUhtReadOnlyVerseSymbolTable : IUhtReadOnlyNameTable
	{
		/// <summary>
		/// Find the given type in the type hierarchy
		/// </summary>
		/// <param name="startingScope">If specified, this represents the starting scope to use when searching base/owner chain for a match</param>
		/// <param name="options">Options controlling what is searched</param>
		/// <param name="name">Name of the type being searched</param>
		/// <param name="messageSite">If supplied, then a error message will be generated if the type can not be found</param>
		/// <param name="lineNumber">Source code line number requesting the lookup.</param>
		/// <returns>The located type of null if not found</returns>
		public UhtVerseType? FindType(UhtVerseType? startingScope, UhtVerseFindOptions options, string name, IUhtMessageSite? messageSite = null, int lineNumber = -1);

		/// <summary>
		/// Find the given type in the type hierarchy
		/// </summary>
		/// <param name="startingScope">If specified, this represents the starting scope to use when searching base/owner chain for a match</param>
		/// <param name="options">Options controlling what is searched</param>
		/// <param name="identifiers">Enumeration of identifiers.</param>
		/// <param name="messageSite">If supplied, then a error message will be generated if the type can not be found</param>
		/// <param name="lineNumber">Source code line number requesting the lookup.</param>
		/// <returns>The located type of null if not found</returns>
		public UhtVerseType? FindType(UhtVerseType? startingScope, UhtVerseFindOptions options, UhtVerseTokenList identifiers, IUhtMessageSite? messageSite = null, int lineNumber = -1);
	}

	/// <summary>
	/// Writable version of the engine symbol table
	/// </summary>
	public interface IUhtVerseSymbolTable : IUhtReadOnlyVerseSymbolTable, IUhtNameTable
	{

		/// <summary>
		/// Add the given type to the symbol table.
		/// </summary>
		/// <param name="type">The type to be added</param>
		/// <returns>True if the type was added</returns>
		public bool AddType(UhtVerseType type);

		/// <summary>
		/// Add the given type to the symbol table.
		/// </summary>
		/// <param name="type">The type to be added</param>
		/// <param name="nameIndex">Previously acquired name index of the type</param>
		/// <returns>True if the type was added</returns>
		public bool AddType(UhtVerseType type, int nameIndex);
	}

	/// <summary>
	/// Implementation of all the verse symbol table interfaces
	/// </summary>
	public class UhtVerseSymbolTable : UhtSymbolTableBase<UhtVerseTypeRef, UhtVerseType>, IUhtVerseSymbolTable
	{
		record struct Candidate(UhtVerseType Type, UhtVerseType Outer, bool Matched);

		/// <summary>
		/// Construct a new source symbol table
		/// </summary>
		public UhtVerseSymbolTable()
			: base(UhtTypeTableType.Verse, StringComparer.Ordinal, 1 << 16)
		{
			if (!UhtVerseNameIndices.TryFromAddedVerseName(this, UhtNames.VerseModulePath, out _verseBuildInModuleIndices))
			{
				throw new UhtIceException($"Unable to parse using module '{UhtNames.VerseModulePath}'");
			}
		}

		/// <inheritdoc/>
		public bool AddType(UhtVerseType type)
		{
			UhtVerseTypeRef typeRef = type.ToTypeRef();
			if (typeRef.MatchOptions != UhtVerseFindOptions.None)
			{
				Types.Add(typeRef, Indices.Add(type.Name));
				return true;
			}
			return false;
		}

		/// <inheritdoc/>
		public bool AddType(UhtVerseType type, int nameIndex)
		{
			UhtVerseTypeRef typeRef = type.ToTypeRef();
			if (typeRef.MatchOptions != UhtVerseFindOptions.None)
			{
				Types.Add(typeRef, nameIndex);
				return true;
			}
			return false;
		}

		/// <inheritdoc/>
		public UhtVerseType? FindType(UhtVerseType? startingScope, UhtVerseFindOptions options, string name, IUhtMessageSite? messageSite = null, int lineNumber = -1)
		{
			if (!UhtVerseTokenList.TryFromVerseName(name, out UhtVerseTokenList tokenList))
			{
				FindTypeError(messageSite, lineNumber, options, name, [], []);
				return null;
			}

			return FindType(startingScope, options, tokenList, messageSite, lineNumber);
		}

		/// <inheritdoc/>
		public UhtVerseType? FindType(UhtVerseType? startingScope, UhtVerseFindOptions options, UhtVerseTokenList identifiers, IUhtMessageSite? messageSite = null, int lineNumber = -1)
		{
			UhtSymbolTableErrors.ValidateFindOptions(options);

			if (identifiers.Tokens.Count == 0)
			{
				return null;
			}

			// If this is in the form of "x.y", then try to find "x" first.  If found and the type is verse data which is an import statement, 
			// then try searching for the type relative to the import path.
			if (identifiers.DotCount > 0)
			{
				
				// Build a token list without the final trailing identifier
				UhtVerseTokenList partialTokenList = new();
				partialTokenList.QualifiedPathCount = identifiers.QualifiedPathCount;
				partialTokenList.IsAbsolute = identifiers.IsAbsolute;
				for (int index = 0; index < identifiers.Tokens.Count - identifiers.DotCount + 1; index++)
				{
					partialTokenList.AddToken(identifiers.Tokens[index]);
				}

				// Attempt to find the type with the "x." part of the name
				UhtVerseType? importType = FindType(startingScope, options, partialTokenList, null, lineNumber);

				// If this is verse data in the form of "import(...)", then build a new token list using that import
				// statement and try to find again.
				if (importType is UhtVerseData verseData && verseData.Value != null)
				{
					ReadOnlySpan<char> text = verseData.Value.Value.Text.Span.Trim();
					if (text.StartsWith("import"))
					{
						text = text["import".Length..].TrimStart();
						if (text.StartsWith('(') && text.EndsWith(')'))
						{
							text = text[1..^1].Trim();
							if (UhtVerseTokenList.TryFromVerseName(text.ToString(), out UhtVerseTokenList importTokenList))
							{
								for (int index = identifiers.Tokens.Count - identifiers.DotCount + 1; index < identifiers.Tokens.Count; index++)
								{
									importTokenList.AddToken(identifiers.Tokens[index]);
								}
								identifiers.DotCount = identifiers.DotCount > 2 ? identifiers.DotCount - 1 : 0;
								return FindType(startingScope, options, importTokenList, messageSite, lineNumber);
							}
						}
					}
				}
			}

			// Convert all the strings in the identifiers to indices
			if (!UhtVerseNameIndices.TryFromExistingTokenList(this, identifiers, out UhtVerseNameIndices identifierIndices))
			{
				FindTypeError(messageSite, lineNumber, options, identifiers, [], []);
				return null;
			}

			// Gather all the candidates that at least match the options
			UhtValueFastList<UhtVerseType> candidates = Types.FindTypes(options, identifierIndices.Indices[^1]);
			if (candidates.Count == 0)
			{
				FindTypeError(messageSite, lineNumber, options, identifiers, [], []);
				return null;
			}

			// This will be a collection of all matches
			UhtValueFastList<UhtVerseType> found = new();

			// If we have an absolute identifier, we can do a direct compare
			if (identifiers.IsAbsolute)
			{
				foreach (UhtVerseType candidate in candidates)
				{
					if (MatchIdentifiers(candidate.Outer, identifierIndices, false, out UhtVerseType? remainingOuter) && remainingOuter == null)
					{
						found.Add(candidate);
					}
				}
			}

			// If the identifier is relative, then things get more complicated
			else
			{

				// Filter through the candidates.  If any leading identifiers exist in the token list, then they
				// MUST match the trailing identifiers of a candidate.  If they do not match, then the candidate
				// can be immediately rejected.
				//
				// If the candidate is still being considered, then if all identifiers in the candidate were consumed
				// by the test above, or if the remaining identifiers share the same scope as the startingScope, 
				// then the candidate is a match.
				//
				// Otherwise, the candidate is added to candidates that must be matched via the using statements.
				UhtValueFastList<Candidate> filteredCandidates = new();
				foreach (UhtVerseType candidate in candidates)
				{
					if (MatchIdentifiers(candidate.Outer, identifierIndices, false, out UhtVerseType? remainingOuter))
					{
						if (remainingOuter == null || IsInSameScope(startingScope, remainingOuter))
						{
							found.Add(candidate);
						}
						else
						{
							filteredCandidates.Add(new(candidate, remainingOuter, false));
						}
					}
				}

				// Any candidates that need using matching is handled here.
				int matchedFiltered = 0;
				if (matchedFiltered < filteredCandidates.Count)
				{
					foreach (UhtVerseNameIndices verseUsing in GetUsings(startingScope))
					{
						for (int index = 0; index < filteredCandidates.Count; index++)
						{
							Candidate candidate = filteredCandidates[index];
							if (candidate.Matched)
							{
								continue;
							}
							if (MatchIdentifiers(candidate.Outer, verseUsing, true, out UhtVerseType? remainingOuter))
							{
								if (verseUsing.IsAbsolute || remainingOuter == null || IsInSameScope(startingScope, remainingOuter))
								{
									found.Add(candidate.Type);
									filteredCandidates[index] = new(candidate.Type, candidate.Outer, true);
									matchedFiltered++;
									if (matchedFiltered == filteredCandidates.Count)
									{
										break;
									}
								}
							}
						}
					}
				}
			}

			// When ambiguous, remove the definitions that aren't accessible from the starting point
			if (found.Count > 1)
			{
				UhtValueFastList<UhtVerseType> accessible = new();
				foreach (UhtVerseType verseType in found)
				{
					if (IsAccessible(startingScope, verseType))
					{
						accessible.Add(verseType);
					}
				}
				if (accessible.Count > 0)
				{
					found = accessible;
				}
			}

			if (found.Count == 1)
			{
				return found[0];
			}

			FindTypeError(messageSite, lineNumber, options, identifiers, found, candidates);
			return null;
		}

		/// <summary>
		/// Scan the outer's identifiers starting from the right hand side matching the supplied name indices.
		/// If they match, then a true is returned at the remainingOuter is from the outer with the matched
		/// name indices removed.
		/// </summary>
		/// <param name="outer">Outer to match</param>
		/// <param name="indices">Indices to match</param>
		/// <param name="includeLast">If true, the last index is to be considered.  If false, then 
		///		the last index is probably the name of the type and should not be considered.</param>
		/// <param name="remainingOuter">Remaining outers that need to be matched.  If null, then
		///		the outer fully matches the name indices.</param>
		/// <returns>True if the name indices match</returns>
		private static bool MatchIdentifiers(UhtVerseType? outer, UhtVerseNameIndices indices, bool includeLast, out UhtVerseType? remainingOuter)
		{
			int symbolCount = Math.Max(0, includeLast ? indices.Indices.Count : indices.Indices.Count - 1);
			if (symbolCount == 0)
			{
				remainingOuter = outer;
				return true;
			}

			if (outer == null)
			{
				remainingOuter = null;
				return false;
			}

			// If we are doing an absolute match, then we must match all of the indices.  We check this using the outer depth adjusted to include ourselves.
			// If we are doing a relative match, then we must have at least the given number of indices.
			if ((indices.IsAbsolute && outer.OuterDepth + 1 != symbolCount) || (!indices.IsAbsolute && outer.OuterDepth + 1 < symbolCount))
			{
				remainingOuter = null;
				return false;
			}

			for (int index = symbolCount; index-- > 0; outer = outer.Outer!)
			{
				if (outer.NameIndex != indices.Indices[index])
				{
					remainingOuter = null;
					return false;
				}
			}
			remainingOuter = outer;
			return true;
		}

		/// <summary>
		/// Checks to see if the given outer exists in the outer chain of the starting scope.
		/// </summary>
		/// <param name="startingScope">Scope originating the request</param>
		/// <param name="outer">Outer to test.</param>
		/// <returns>True if a match is found</returns>
		private static bool IsInSameScope(UhtVerseType? startingScope, UhtVerseType? outer)
		{

			// If the candidate isn't in a scope, then it will match?
			if (outer == null)
			{
				return true;
			}

			// If the length of the candidate's scope is too long, then skip
			if (startingScope == null || outer.OuterDepth > startingScope.OuterDepth)
			{
				return false;
			}

			// Unwind the starting scope until the scope depth matches
			UhtVerseType checkScope = startingScope;
			while (outer.OuterDepth != checkScope.OuterDepth)
			{
				checkScope = checkScope.Outer!;
			}

			// Check for a match
			while (true)
			{
				if (outer.NameIndex != checkScope.NameIndex)
				{
					return false;
				}

				if (outer.Outer == null)
				{
					return true;
				}
				outer = outer.Outer;
				checkScope = checkScope.Outer!;
			}
		}

		/// <summary>
		/// Enumerate all using scopes visible to the starting scope.
		/// The verse build in modules are automatically included in the list.
		/// </summary>
		/// <param name="startingScope">Scope of the request</param>
		/// <returns>Enumeration of the usings.</returns>
		private IEnumerable<UhtVerseNameIndices> GetUsings(UhtVerseType? startingScope)
		{
			// The "using" declarations contained in each enclosing scope.  Since module parts are per file, the
			// usings of a module part only apply to the file just like they only apply to the snippet in the compiler.
			for (UhtVerseType? scope = startingScope; scope != null; scope = scope.Outer)
			{
				foreach (UhtVerseType child in scope.Children)
				{
					if (child is UhtVerseUsing usingDecl)
					{
						yield return usingDecl.NameIndices;
					}
				}
			}
			yield return _verseBuildInModuleIndices;
		}

		/// <summary>
		/// Test to see if the definition is accessible from the given enclosing scopes
		/// </summary>
		/// <param name="startingScope">Scope of the request</param>
		/// <param name="definition">Definition being tested</param>
		/// <returns>True if accessible</returns>
		private static bool IsAccessible(UhtVerseType? startingScope, UhtVerseType definition)
		{
			switch (definition.AccessLevel)
			{
				case UhtVerseAccessLevel.Public:
				case UhtVerseAccessLevel.EpicInternal:
				case UhtVerseAccessLevel.Scoped:
					return true;

				case UhtVerseAccessLevel.Private:
				case UhtVerseAccessLevel.Protected:
					return IsInSameScope(startingScope, definition);

				default:
					if (startingScope == null)
					{
						return false;
					}
					return startingScope.Module == definition.Module;
			}
		}

		private static void FindTypeError(IUhtMessageSite? messageSite, int lineNumber, UhtVerseFindOptions options, string name, UhtValueFastList<UhtVerseType> found, UhtValueFastList<UhtVerseType> candidates)
		{
			if (messageSite == null)
			{
				return;
			}

			if (found.Count > 1)
			{
				messageSite.LogError(lineNumber, $"Identifier '{name}' is ambiguous, it could be one of: {String.Join(", ", found.Select(x => $"({x.Outer!.GetPath(UhtVersePathSettings.WithAllModulesAndSlashes)}:){x.Name}"))}");
			}
			else if (candidates.Count > 0)
			{
				messageSite.LogError(lineNumber, $"Unknown identifier '{name}'.  Did you forget to specify using {{ /{candidates[0].Outer!.GetPath(UhtVersePathSettings.WithAllModulesAndSlashes)} }}?");
			}
			else
			{
				List<string> kinds = [];
				if (options.HasAnyFlags(UhtVerseFindOptions.Class))
				{
					kinds.Add("'class'");
				}
				if (options.HasAnyFlags(UhtVerseFindOptions.Struct))
				{
					kinds.Add("'struct'");
				}
				if (options.HasAnyFlags(UhtVerseFindOptions.Interface))
				{
					kinds.Add("'interface'");
				}
				if (options.HasAnyFlags(UhtVerseFindOptions.Enum))
				{
					kinds.Add("'enum'");
				}
				if (options.HasAnyFlags(UhtVerseFindOptions.TypeAlias | UhtVerseFindOptions.DataTypeAlias))
				{
					kinds.Add("'alias'");
				}
				if (options.HasAnyFlags(UhtVerseFindOptions.FunctionType))
				{
					kinds.Add("'<closed> function'");
				}

				messageSite.LogError(lineNumber, $"Unable to find a Verse {String.Join(" or ", kinds)} with name '{name}'");
			}
		}

		private static void FindTypeError(IUhtMessageSite? messageSite, int lineNumber, UhtVerseFindOptions options, UhtVerseTokenList identifiers, UhtValueFastList<UhtVerseType> found, UhtValueFastList<UhtVerseType> candidates)
		{
			FindTypeError(messageSite, lineNumber, options, identifiers.ToString(), found, candidates);
		}

		/// <summary>
		/// The built-in module in name indices form
		/// </summary>
		private readonly UhtVerseNameIndices _verseBuildInModuleIndices;
	}
	#endregion
}
