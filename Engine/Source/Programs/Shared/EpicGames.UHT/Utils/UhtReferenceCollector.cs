// Copyright Epic Games, Inc. All Rights Reserved.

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
	/// Maintains a list of referenced object indices.
	/// </summary>
	public class UhtUniqueReferenceCollection
	{
		/// <summary>
		/// Returns whether there is anything in this collection
		/// </summary>
		public bool IsEmpty => _uniques.Count == 0;

		/// <summary>
		/// List of all unique references and the types required.
		/// </summary>
		private readonly HashSet<UhtObject> _uniques = [];

		/// <summary>
		/// Return the sorted references.  This is only valid after collection is complete
		/// </summary>
		public UhtObject[] SortedReferences { get; internal set; } = [];

		/// <summary>
		/// Add the given object to the references
		/// </summary>
		/// <param name="obj">Object to be added</param>
		public void Add(UhtObject? obj)
		{
			if (obj != null)
			{
				_uniques.Add(obj);
			}
		}

		/// <summary>
		/// Sort the collection
		/// </summary>
		public void CollectionComplete()
		{
			SortedReferences = [.. _uniques];
			Array.Sort(SortedReferences, (x, y) => Comparer<int>.Default.Compare(x.ObjectSortIndex, y.ObjectSortIndex));
		}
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
	/// Maintains a list of referenced object indices.
	/// </summary>
	public class UhtUniqueReferenceCollectionWithFlags
	{
		/// <summary>
		/// Returns whether there is anything in this collection
		/// </summary>
		public bool IsEmpty => _uniques.Count == 0;

		/// <summary>
		/// List of all unique references and the types required.
		/// </summary>
		private readonly Dictionary<UhtObject, UhtSingletonType> _uniques = [];

		/// <summary>
		/// Return the sorted references.  This is only valid after collection is complete
		/// </summary>
		public UhtObjectAndSingletonType[] SortedReferences { get; internal set; } = [];

		/// <summary>
		/// Add the given object to the references
		/// </summary>
		/// <param name="obj">Object to be added</param>
		/// <param name="type">Type of reference required</param>
		public void Add(UhtObject? obj, UhtSingletonType type)
		{
			if (obj != null)
			{
				ref UhtSingletonType existingType = ref CollectionsMarshal.GetValueRefOrAddDefault(_uniques, obj, out bool exists);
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

		/// <summary>
		/// Sort the collection
		/// </summary>
		public void CollectionComplete()
		{
			SortedReferences = [.. _uniques.Select(p => new UhtObjectAndSingletonType(p.Key, p.Value))];
			Array.Sort(SortedReferences, (x, y) => Comparer<int>.Default.Compare(x.Object.ObjectSortIndex, y.Object.ObjectSortIndex));
		}
	}

	/// <summary>
	/// Standard implementation of the reference collector interface. Used by a single header file in
	/// a module to collect references which are needed for the generated code for that particular header.
	/// </summary>
	public class UhtReferenceCollector(UhtModule thisModule) : IUhtReferenceCollector
	{
		/// <summary>
		/// Other modules encountered during reference collection for building module-to-module links
		/// </summary>
		public HashSet<UhtModule> Modules { get; } = [];

		/// <summary>
		/// Collection of unique object references in this module
		/// </summary>
		public UhtUniqueReferenceCollectionWithFlags InternalObjects { get; set; } = new();

		/// <summary>
		/// Collection of unique object references in other modules
		/// </summary>
		public UhtUniqueReferenceCollectionWithFlags ExternalObjects { get; set; } = new();

		/// <summary>
		/// Collection of unique declarations
		/// </summary>
		public UhtUniqueReferenceCollection Declarations { get; set; } = new();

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
				if (obj.Module == thisModule)
				{
					InternalObjects.Add(obj, type);
				}
				else
				{
					ExternalObjects.Add(obj, type);
					Modules.Add(obj.Module);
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
			Declarations.Add(obj);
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
				}
			}
		}

		/// <summary>
		/// Finalize the contents of the references.  This primarily sorts the objects so it
		/// doesn't need to be done each call.
		/// </summary>
		public void CollectionComplete()
		{
			InternalObjects.CollectionComplete();
			ExternalObjects.CollectionComplete();
			Declarations.CollectionComplete();
		}
	}
}
