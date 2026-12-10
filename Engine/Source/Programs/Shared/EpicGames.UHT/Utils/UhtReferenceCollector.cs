// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Utils
{
	/// <summary>
	/// Interface used to collect all the objects referenced by a given type.
	/// Not all types such as UhtPackage and UhtHeaderFile support collecting
	/// references due to assorted reasons.
	/// </summary>
	public interface IUhtReferenceCollector
	{
		/// <summary>
		/// Add a reference to an object which needs to be linked. Depending on the type parameter and the configuration, 
		/// it may be linked as a direct pointer, encoded pointer, or a pointer to a factory method.
		/// Also records the module the object is in as a module-module dependency
		/// </summary>
		/// <param name="obj">Object/type being referenced</param>
		/// <param name="type">Type of reference required</param>
		void AddObjectReference(UhtObject? obj, UhtSingletonType type);

		/// <summary>
		/// Add an object declaration
		/// </summary>
		/// <param name="obj">Object in question</param>
		void AddDeclaration(UhtObject obj);

		/// <summary>
		/// Add a field as a singleton for exporting
		/// </summary>
		/// <param name="field">Field to be added</param>
		void AddSingleton(UhtField field);

		/// <summary>
		/// Add a field as a type being exported
		/// </summary>
		/// <param name="field">Field to be added</param>
		void AddExportType(UhtField field);

		/// <summary>
		/// Add a forward declaration.  This is the preferred way of adding a forward declaration since the exporter will
		/// handle all the formatting requirements.
		/// </summary>
		/// <param name="field"></param>
		void AddForwardDeclaration(UhtField field);

		/// <summary>
		/// Add a forward declaration.  The string can contain multiple declarations but must only exist on one line.
		/// </summary>
		/// <param name="namespaceObj">The namespace to place the string</param>
		/// <param name="declaration">The declarations to add</param>
		void AddForwardDeclaration(UhtNamespace? namespaceObj, string? declaration);
	}

	/// <summary>
	/// Type of singleton to retrieve a name or declaration for
	/// </summary>
	public enum UhtSingletonType
	{
		/// <summary>
		/// Function that returns a fully constructed object - the distinction between this and Unregistered is only important for classes.
		/// The use of Registered will add the include file containing the referenced type to the list of the referencing header's 
		/// referenced include files.
		/// </summary>
		Registered = 0,

		/// <summary>
		/// Function that returns a partially constructed object
		/// </summary>
		Unregistered = 1,

		/// <summary>
		/// Constinit variable (C++20 feature)
		/// </summary>
		ConstInit = 2,
	}

	/// <summary>
	/// Pair of the object type and type flags
	/// </summary>
	/// <param name="Object">The object</param>
	/// <param name="Type">The merged type from all the references to this object</param>
	public record UhtObjectAndSingletonType(UhtObject Object, UhtSingletonType Type)
	{

		/// <summary>
		/// True if the type is either Registered or Unregistered
		/// </summary>
		public bool HasParamsType => Type == UhtSingletonType.Registered || Type == UhtSingletonType.Unregistered;
	}

	/// <summary>
	/// Standard implementation of the reference collector interface. Used by a single header file in
	/// a module to collect references which are needed for the generated code for that particular header.
	/// </summary>
	/// <param name="module">The module that owns the collector</param>
	public class UhtReferenceCollector(UhtModule module) : IUhtReferenceCollector
	{
		private readonly HashSet<UhtModule> _referencedModules = [];
		private readonly List<UhtModule> _sortedReferencedModules = [];
		private readonly HashSet<UhtObject> _declarations = [];
		private readonly List<UhtObject> _sortedDeclarations = [];
		private readonly Dictionary<UhtObject, UhtSingletonType> _internalObjects = [];
		private readonly List<UhtObjectAndSingletonType> _sortedInternalObjects = [];
		private readonly Dictionary<UhtObject, UhtSingletonType> _externalObjects = [];
		private readonly List<UhtObjectAndSingletonType> _sortedExternalObjects = [];

		/// <summary>
		/// Other modules encountered during reference collection for building module-to-module links
		/// </summary>
		public IReadOnlyList<UhtModule> SortedReferenceModules => _sortedReferencedModules;

		/// <summary>
		/// Collection of unique object references in this module
		/// </summary>
		public IReadOnlyList<UhtObjectAndSingletonType> SortedInternalObjects => _sortedInternalObjects;

		/// <summary>
		/// Collection of unique object references in other modules
		/// </summary>
		public IReadOnlyList<UhtObjectAndSingletonType> SortedExternalObjects => _sortedExternalObjects;

		/// <summary>
		/// Collection of unique declarations
		/// </summary>
		public IReadOnlyList<UhtObject> SortedDeclarations => _sortedDeclarations;

		/// <summary>
		/// Collection of singletons
		/// </summary>
		public List<UhtField> Singletons { get; } = [];

		/// <summary>
		/// Collection of types to export
		/// </summary>
		public List<UhtField> ExportTypes { get; } = [];

		/// <summary>
		/// Collection of fields needing forward declarations
		/// </summary>
		public HashSet<UhtField> ForwardDeclarations { get; } = [];

		/// <summary>
		/// Collection of forward declarations in text form
		/// </summary>
		public HashSet<string> ForwardDeclarationStrings { get; } = [];

		/// <summary>
		/// Collection of referenced headers
		/// </summary>
		public HashSet<UhtHeaderFile> ReferencedHeaders { get; } = [];

		/// <inheritdoc/>
		public void AddObjectReference(UhtObject? obj, UhtSingletonType type)
		{
			if (obj is not null)
			{
				if (obj.Module == module)
				{
					Add(_internalObjects, obj, type);
				}
				else
				{
					Add(_externalObjects, obj, type);
					_referencedModules.Add(obj.Module);
				}
			}
			if (obj != null && obj is not UhtPackage && type == UhtSingletonType.Registered)
			{
				ReferencedHeaders.Add(obj.HeaderFile);
			}
		}

		/// <inheritdoc/>
		public void AddDeclaration(UhtObject obj)
		{
			_declarations.Add(obj);
		}

		/// <inheritdoc/>
		public void AddSingleton(UhtField field)
		{
			Singletons.Add(field);
		}

		/// <inheritdoc/>
		public void AddExportType(UhtField field)
		{
			ExportTypes.Add(field);
		}

		/// <inheritdoc/>
		public void AddForwardDeclaration(UhtField field)
		{
			ForwardDeclarations.Add(field);
		}

		/// <inheritdoc/>
		public void AddForwardDeclaration(UhtNamespace? namespaceObj, string? declaration)
		{
			if (!String.IsNullOrEmpty(declaration))
			{
				if (namespaceObj == null || namespaceObj.IsGlobal)
				{
					ForwardDeclarationStrings.Add(declaration);
				}
				else
				{
					// This is hardly used so just wrap the declaration in the namespace instead of 
					// trying to group them all together in a multiple line namespace declaration.
					StringBuilder builder = new();
					namespaceObj.AppendSingleLine(builder, (builder) => builder.Append(declaration));
					ForwardDeclarationStrings.Add(builder.ToString().TrimEnd());
				}
			}
		}

		/// <summary>
		/// Finalize the contents of the references.  This primarily sorts the objects so it
		/// doesn't need to be done each call.
		/// </summary>
		public void CollectionComplete()
		{
			// Sort the internal references
			_sortedInternalObjects.AddRange(_internalObjects.Select(p => new UhtObjectAndSingletonType(p.Key, p.Value)));
			_sortedInternalObjects.Sort((x, y) => Comparer<int>.Default.Compare(x.Object.ObjectSortIndex, y.Object.ObjectSortIndex));

			// Sort the external references
			_sortedExternalObjects.AddRange(_externalObjects.Select(p => new UhtObjectAndSingletonType(p.Key, p.Value)));
			_sortedExternalObjects.Sort((x, y) => Comparer<int>.Default.Compare(x.Object.ObjectSortIndex, y.Object.ObjectSortIndex));

			// Sort the declarations
			_sortedDeclarations.AddRange(_declarations);
			_sortedDeclarations.Sort((x, y) => Comparer<int>.Default.Compare(x.ObjectSortIndex, y.ObjectSortIndex));

			// Sort the referenced modules
			_sortedReferencedModules.AddRange(_referencedModules);
			_sortedReferencedModules.Sort((lhs, rhs) => String.CompareOrdinal(lhs.ShortName, rhs.ShortName));
		}

		/// <summary>
		/// Add the given object to the references
		/// </summary>
		/// <param name="references">Reference collect to add to</param>
		/// <param name="obj">Object to be added</param>
		/// <param name="type">Type of reference required</param>
		private static void Add(Dictionary<UhtObject, UhtSingletonType> references, UhtObject? obj, UhtSingletonType type)
		{
			if (obj != null)
			{
				ref UhtSingletonType existingType = ref CollectionsMarshal.GetValueRefOrAddDefault(references, obj, out bool exists);
				if (exists)
				{
					existingType = (existingType, type) switch
					{
						(UhtSingletonType.Registered, _) or (_, UhtSingletonType.Registered) => UhtSingletonType.Registered,
						(UhtSingletonType.Unregistered, _) or (_, UhtSingletonType.Unregistered) => UhtSingletonType.Unregistered,
						_ => UhtSingletonType.ConstInit,
					};
				}
				else
				{
					existingType = type;
				}
			}
		}
	}
}
