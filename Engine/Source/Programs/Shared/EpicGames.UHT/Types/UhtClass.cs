// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.Linq;
using System.Text;
using System.Text.Json.Serialization;
using System.Threading;
using EpicGames.Core;
using EpicGames.UHT.Parsers;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Types;

namespace EpicGames.UHT.Types
{
	/// <summary>
	/// Series of flags not part of the engine's class flags that affect code generation or verification
	/// </summary>
	[Flags]
	[EpicFlags]
	public enum UhtClassExportFlags : int
	{

		/// <summary>
		/// No export flags
		/// </summary>
		None = 0,

		/// <summary>
		/// If set, the class itself has replicated properties.
		/// </summary>
		SelfHasReplicatedProperties = 1 << 0,

		/// <summary>
		/// If set, some super class has replicated properties.
		/// </summary>
		SuperHasReplicatedProperties = 1 << 1,

		/// <summary>
		/// If set, either the class itself or a super class has replicated properties
		/// </summary>
		HasReplciatedProperties = SelfHasReplicatedProperties | SuperHasReplicatedProperties,

		/// <summary>
		/// Custom constructor specifier present
		/// </summary>
		HasCustomConstructor = 1 << 2,

		/// <summary>
		/// A default constructor was found in the class
		/// </summary>
		HasDefaultConstructor = 1 << 3,

		/// <summary>
		/// An object initializer constructor was found in the class
		/// </summary>
		HasObjectInitializerConstructor = 1 << 4,

		/// <summary>
		/// A custom vtable helper constructor was found
		/// </summary>
		HasCustomVTableHelperConstructor = 1 << 5,

		/// <summary>
		/// A constructor was found
		/// </summary>
		HasConstructor = 1 << 6,

		/// <summary>
		/// GetLifetimeReplicatedProps was found in the class
		/// </summary>
		HasGetLifetimeReplicatedProps = 1 << 7,

		/// <summary>
		/// Class should not be exported
		/// </summary>
		NoExport = 1 << 8,

		/// <summary>
		/// Class has a custom field notify
		/// </summary>
		HasCustomFieldNotify = 1 << 9,

		/// <summary>
		/// Class has a field notify
		/// </summary>
		HasFieldNotify = 1 << 10,

		/// <summary>
		/// Class has destructor
		/// </summary>
		HasDestructor = 1 << 11,

		/// <summary>
		/// The GENERATED_UCLASS_BODY, GENERATED_UINTERFACE_BODY, and GENERATED_IINTERFACE_BODY macros use the 
		/// legacy generated body.  If this flag is set, generate the legacy instead of the GENERATED_BODY macros.
		/// </summary>
		UsesGeneratedBodyLegacy = 1 << 12,

		/// <summary>
		/// Class is marked as final
		/// </summary>
		Final = 1 << 13,

		/// <summary>
		/// Class is a verse root module.
		/// </summary>
		VerseIsRootModule = 1 << 14,
	}

	/// <summary>
	/// Type of the class
	/// </summary>
	public enum UhtClassType
	{
		/// <summary>
		/// Class is a UCLASS
		/// </summary>
		Class,

		/// <summary>
		/// Class is a UINTERFACE
		/// </summary>
		Interface,

		/// <summary>
		/// Class is the native interface for a UINTERFACE
		/// </summary>
		NativeInterface,

		/// <summary>
		/// Class is an implementation detail for a Verse module
		/// </summary>
		VModule,
	}

	/// <summary>
	/// Type of archive serializer found
	/// </summary>
	[Flags]
	[EpicFlags]
	public enum UhtSerializerArchiveType
	{

		/// <summary>
		/// No serializer found
		/// </summary>
		None = 0,

		/// <summary>
		/// Archive serializer found
		/// </summary>
		Archive = 1 << 0,

		/// <summary>
		/// Structured archive serializer found
		/// </summary>
		StructuredArchiveRecord = 1 << 1,

		/// <summary>
		/// Mask of all serializer types
		/// </summary>
		All = Archive | StructuredArchiveRecord,
	}

	/// <summary>
	/// A skipped declaration
	/// </summary>
	public struct UhtDeclaration
	{

		/// <summary>
		/// Compiler directives when declaration was parsed
		/// </summary>
		public UhtCompilerDirective CompilerDirectives { get; }

		/// <summary>
		/// Collection of tokens parsed in the declaration
		/// </summary>
		[System.Diagnostics.CodeAnalysis.SuppressMessage("Design", "CA1051:Do not declare visible instance fields", Justification = "Part of the public EpicGames.UHT API")]
		public UhtToken[] Tokens;

		/// <summary>
		/// If this declaration is part of a UFUNCTION, this will be set
		/// </summary>
		public UhtFunction? Function { get; }

		/// <summary>
		/// Is true if "virtual" was seen prior to the argument list
		/// </summary>
		public bool IsVirtual { get; }

		/// <summary>
		/// The function name found before the argument list start
		/// </summary>
		public string FunctionName { get; }

		/// <summary>
		/// The index of the first '(' found in the token stream
		/// </summary>
		public int ArgumentListStart { get; }

		/// <summary>
		/// Construct an instance from a collection of tokens
		/// </summary>
		/// <param name="compilerDirectives">Compiler directives when the declaration is parsed</param>
		/// <param name="tokens">The collection of tokens</param>
		/// <param name="function">Optionally associated function</param>
		public UhtDeclaration(UhtCompilerDirective compilerDirectives, UhtToken[] tokens, UhtFunction? function)
		{
			CompilerDirectives = compilerDirectives;
			Tokens = tokens;
			Function = function;
			IsVirtual = false;
			ArgumentListStart = -1;
			for (int index = 0; index < Tokens.Length; index++)
			{
				if (tokens[index].IsSymbol('('))
				{
					ArgumentListStart = index;
					break;
				}
				else if (tokens[index].IsIdentifier("virtual"))
				{
					IsVirtual = true;
				}
			}
			FunctionName = ArgumentListStart > 0 ? Tokens[ArgumentListStart - 1].Value.ToString() : String.Empty;
		}

		/// <summary>
		/// Construct a type from the cache
		/// </summary>
		/// <param name="reader">Reader</param>
		public UhtDeclaration(UhtInputCacheReader reader)
		{
			CompilerDirectives = (UhtCompilerDirective)reader.ReadUInt64();
			Tokens = reader.ReadTokenArray()!;
			Function = reader.ReadType() as UhtFunction;
			IsVirtual = reader.ReadBoolean();
			FunctionName = reader.ReadString();
			ArgumentListStart = reader.ReadInt32();
		}

		/// <summary>
		/// Write the output type
		/// </summary>
		/// <param name="writer"></param>
		public readonly void Write(UhtInputCacheWriter writer)
		{
			writer.WriteUInt64((ulong)CompilerDirectives);
			writer.WriteVariableLengthTokenArray(Tokens);
			writer.WriteType(Function);
			writer.WriteBoolean(IsVirtual);
			writer.WriteString(FunctionName);
			writer.WriteInt32(ArgumentListStart);
		}
	}

	/// <summary>
	/// Represents a declaration found by name
	/// </summary>
	public struct UhtFoundDeclaration
	{

		/// <summary>
		/// Compiler directives when declaration was parsed
		/// </summary>
		public UhtCompilerDirective CompilerDirectives { get; set; }

		/// <summary>
		/// Collection of tokens parsed in the declaration
		/// </summary>
		[System.Diagnostics.CodeAnalysis.SuppressMessage("Design", "CA1051:Do not declare visible instance fields", Justification = "Part of the public EpicGames.UHT API")]
		public UhtToken[] Tokens;

		/// <summary>
		/// Token index for the matching name
		/// </summary>
		public int NameTokenIndex { get; set; }

		/// <summary>
		/// True if "virtual" was found prior to the matching name
		/// </summary>
		public bool IsVirtual { get; set; }
	}

	/// <summary>
	/// Instance of a UCLASS, UINTERFACE, or a native interface
	/// </summary>
	[UhtEngineClass(Name = "Class")]
	public partial class UhtClass : UhtStruct
	{
		[UhtElement]
		private List<UhtDeclaration>? _declarations = null;

		/// <summary>
		/// Configuration section
		/// </summary>
		[UhtElement]
		public string Config { get; set; } = String.Empty;

		/// <summary>
		/// If needed, the #if block define for the serializer
		/// </summary>
		[JsonConverter(typeof(JsonStringEnumConverter))]
		[UhtElement]
		public UhtDefineScope SerializerDefineScope { get; set; } = UhtDefineScope.None;

		/// <summary>
		/// The class within
		/// </summary>
		[JsonConverter(typeof(UhtTypeSourceNameJsonConverter<UhtClass>))]
		public UhtClass ClassWithin { get; set; }

		/// <summary>
		/// Class flags used to populate UMyClass::StaticClassFlags. 
		/// Note that these may be different to those in the instance field UClass::ClassFlags which
		/// does not respect removing class flags in a derived class.
		/// </summary>
		[JsonConverter(typeof(JsonStringEnumConverter))]
		[UhtElement]
		public EClassFlags ClassFlags { get; set; } = EClassFlags.None;

		/// <summary>
		/// Class cast flags
		/// </summary>
		[JsonConverter(typeof(JsonStringEnumConverter))]
		[UhtElement]
		public EClassCastFlags ClassCastFlags { get; set; } = EClassCastFlags.None;

		/// <summary>
		/// Export flags not present in the engine
		/// </summary>
		[JsonConverter(typeof(JsonStringEnumConverter))]
		[UhtElement]
		public UhtClassExportFlags ClassExportFlags { get; set; } = UhtClassExportFlags.None;

		/// <summary>
		/// Type of the class
		/// </summary>
		[JsonConverter(typeof(JsonStringEnumConverter))]
		[UhtElement]
		public UhtClassType ClassType { get; set; } = UhtClassType.Class;

		/// <summary>
		/// Type of archivers present
		/// </summary>
		[JsonConverter(typeof(JsonStringEnumConverter))]
		[UhtElement]
		public UhtSerializerArchiveType SerializerArchiveType { get; set; } = UhtSerializerArchiveType.None;

		/// <summary>
		/// Number of preprocessor blocks open at the class declaration, while its header is parsed
		/// </summary>
		[JsonIgnore]
		internal int CompilerDirectiveDepth { get; set; } = 0;

		/// <summary>
		/// Composite compiler directive at the class declaration, while its header is parsed
		/// </summary>
		[JsonIgnore]
		internal UhtCompilerDirective CompilerDirectives { get; set; } = UhtCompilerDirective.None;

		/// <summary>
		/// Line number of the prolog
		/// </summary>
		[UhtElement]
		public int PrologLineNumber { get; set; } = -1;

		/// <summary>
		/// Collection of functions and other declarations found in the class
		/// </summary>
		[JsonIgnore]
		public IList<UhtDeclaration>? Declarations => _declarations;

		/// <summary>
		/// Line number o the generated body statement
		/// </summary>
		[UhtElement]
		public int GeneratedBodyLineNumber { get; set; } = -1;

		/// <summary>
		/// Access of the generated body
		/// </summary>
		[JsonConverter(typeof(JsonStringEnumConverter))]
		[UhtElement]
		public UhtAccessSpecifier GeneratedBodyAccessSpecifier { get; set; } = UhtAccessSpecifier.None;

		/// <summary>
		/// True if GENERATED_BODY was used.  If false, GENERATED_UCLASS_BODY was used.
		/// </summary>
		[UhtElement]
		public bool HasGeneratedBody { get; set; } = false;

		#region Class specifier parse time values (not interfaces)
		/// <summary>
		/// Engine class flags removed
		/// </summary>
		[UhtElement]
		public EClassFlags RemovedClassFlags { get; set; } = EClassFlags.None;

		/// <summary>
		/// Class within identifier
		/// </summary>
		[JsonIgnore]
		[UhtElement]
		public string ClassWithinIdentifier { get; set; } = String.Empty;

		/// <summary>
		/// Collection of show categories
		/// </summary>
		[JsonIgnore]
		[UhtElement]
		public List<string> ShowCategories { get; } = [];

		/// <summary>
		/// Collection of hide categories
		/// </summary>
		[JsonIgnore]
		[UhtElement]
		public List<string> HideCategories { get; } = [];

		/// <summary>
		/// Collection of auto expand categories
		/// </summary>
		[JsonIgnore]
		[UhtElement]
		public List<string> AutoExpandCategories { get; } = [];

		/// <summary>
		/// Collection of auto collapse categories
		/// </summary>
		[JsonIgnore]
		[UhtElement]
		public List<string> AutoCollapseCategories { get; } = [];

		/// <summary>
		/// Collection of prioritize categories
		/// </summary>
		[JsonIgnore]
		[UhtElement]
		public List<string> PrioritizeCategories { get; } = [];

		/// <summary>
		/// Collection of show functions
		/// </summary>
		[JsonIgnore]
		[UhtElement]
		public List<string> ShowFunctions { get; } = [];

		/// <summary>
		/// Collection of hide functions
		/// </summary>
		[JsonIgnore]
		[UhtElement]
		public List<string> HideFunctions { get; } = [];

		/// <summary>
		/// Sparse class data types
		/// </summary>
		[JsonIgnore]
		[UhtElement]
		public List<string> SparseClassDataTypes { get; } = [];

		/// <summary>
		/// Class group names
		/// </summary>
		[JsonIgnore]
		[UhtElement]
		public List<string> ClassGroupNames { get; } = [];

		/// <summary>
		/// Add the given class flags
		/// </summary>
		/// <param name="flags">Flags to add</param>
		public void AddClassFlags(EClassFlags flags)
		{
			ClassFlags |= flags;
			RemovedClassFlags &= ~flags;
		}

		/// <summary>
		/// Remove the given class flags
		/// </summary>
		/// <param name="flags">Flags to remove</param>
		public void RemoveClassFlags(EClassFlags flags)
		{
			RemovedClassFlags |= flags;
			ClassFlags &= ~flags;
		}
		#endregion

		/// <inheritdoc/>
		[JsonIgnore]
		public override UhtEngineType EngineType
		{
			get
			{
				switch (ClassType)
				{
					case UhtClassType.Class:
					case UhtClassType.VModule:
						return UhtEngineType.Class;
					case UhtClassType.Interface:
						return UhtEngineType.Interface;
					case UhtClassType.NativeInterface:
						return UhtEngineType.NativeInterface;
					default:
						throw new UhtIceException($"UhtEngineType: Unknown class type {ClassType}");
				}
			}
		}

		/// <inheritdoc/>
		public override string EngineClassName => IsVerseField ? "VerseClass" : "Class";

		/// <inheritdoc/>
		public override string EngineLinkClassName => "Class";

		/// <inheritdoc/>
		[JsonIgnore]
		public override UhtClass? EngineClass => IsVerseField ? Session.UVerseClass : Session.UClass;

		///<inheritdoc/>
		[JsonIgnore]
		public override bool Deprecated => ClassFlags.HasAnyFlags(EClassFlags.Deprecated);

		///<inheritdoc/>
		[JsonIgnore]
		protected override UhtSpecifierValidatorTable? SpecifierValidatorTable
		{
			get
			{
				switch (ClassType)
				{
					case UhtClassType.Class:
						return Session.GetSpecifierValidatorTable(UhtTableNames.Class);
					case UhtClassType.Interface:
						return Session.GetSpecifierValidatorTable(UhtTableNames.Interface);
					case UhtClassType.NativeInterface:
						return Session.GetSpecifierValidatorTable(UhtTableNames.NativeInterface);
					case UhtClassType.VModule:
						return Session.GetSpecifierValidatorTable(UhtTableNames.VModule);
					default:
						throw new UhtIceException($"SpecifierValidatorTable: Unknown class type {ClassType}");
				}
			}
		}

		/// <summary>
		/// The super class
		/// </summary>
		[JsonConverter(typeof(UhtNullableTypeSourceNameJsonConverter<UhtClass>))]
		public UhtClass? SuperClass => (UhtClass?)Super;

		/// <summary>
		/// The functions UHT generates native_callable wrappers for.  These are the native_callable functions and the wrappers
		/// of the functions that are both &lt;native&gt; and &lt;native_callable&gt; (see UhtFunction.VerseNativeCallableWrapper).
		/// </summary>
		[JsonIgnore]
		public IEnumerable<UhtFunction> VerseNativeCallableFunctions =>
			Functions.Select(x => x.FunctionExportFlags.HasAnyFlags(UhtFunctionExportFlags.VerseNativeCallable) ? x : x.VerseNativeCallableWrapper).OfType<UhtFunction>();

		/// <summary>
		/// True if this class inherits from AActor
		/// </summary>
		[JsonIgnore]
		public bool IsActorClass => IsChildOf(Session.AActor);

		///<inheritdoc/>
		[JsonIgnore]
		public override string EngineNamePrefix
		{
			get
			{
				if (IsVerseField)
				{
					return "";
				}
				switch (ClassType)
				{
					case UhtClassType.Class:
						if (IsActorClass)
						{
							return ClassFlags.HasAnyFlags(EClassFlags.Deprecated) ? "ADEPRECATED_" : "A";
						}
						else
						{
							return ClassFlags.HasAnyFlags(EClassFlags.Deprecated) ? "UDEPRECATED_" : "U";
						}

					case UhtClassType.Interface:
						return "U";

					case UhtClassType.NativeInterface:
						return "I";

					case UhtClassType.VModule:
						return "";

					default:
						throw new NotImplementedException();
				}
			}
		}

		/// <summary>
		/// When the class is a native interface (IInterface), this is the associated interface (UInterface)
		/// </summary>
		[JsonIgnore]
		public UhtClass InterfaceClass
		{
			get
			{
				if (ClassType != UhtClassType.NativeInterface)
				{
					throw new UhtException(this, "Attempt to fetch the interface from something that isn't a native interface");
				}
				if (_interfaceClass == null)
				{
					throw new UhtException(this, "Attempting to access a native interface's interface class when it hasn't been set");
				}
				return _interfaceClass;
			}
		}

		/// <summary>
		/// When the class is an interface (UInterface), this is the associated native interface (IInterface)
		/// </summary>
		[JsonIgnore]
		public UhtClass NativeInterfaceClass
		{
			get
			{
				if (ClassType != UhtClassType.Interface)
				{
					throw new UhtException(this, "Attempt to fetch the native interface from something that isn't an interface");
				}
				if (_nativeInterfaceClass == null)
				{
					throw new UhtException(this, "Attempting to access an interface's native interface class when it hasn't been set");
				}
				return _nativeInterfaceClass;
			}
		}

		/// <summary>
		/// For classes and interfaces, return this.  If a native interface, return the associated interface
		/// </summary>
		[JsonIgnore]
		public UhtClass SelfOrInterface => ClassType == UhtClassType.NativeInterface ? InterfaceClass : this;

		/// <summary>
		/// For classes and native interfaces, return this.  If an interface, return the associated native interface
		/// </summary>
		[JsonIgnore]
		public UhtClass SelfOrNativeInterface => ClassType == UhtClassType.Interface ? NativeInterfaceClass : this;

		/// <summary>
		/// Line number containing the VINTERFACES macro
		/// </summary>
		[UhtElement]
		public int VerseInterfacesLine { get; set; } = 0;

		/// <summary>
		/// Verse interfaces directly specified on the interface definition
		/// </summary>
		[JsonConverter(typeof(UhtTypeReadOnlyListSourceNameJsonConverter<UhtClass>))]
		public IReadOnlyList<UhtClass> VerseInterfaces => _verseInterfaces ?? s_emptyVerseInterfaces;

		/// <summary>
		/// Collection of all verse interfaces including those referenced by those interfaces
		/// </summary>
		[JsonConverter(typeof(UhtTypeReadOnlyListSourceNameJsonConverter<UhtClass>))]
		public IReadOnlyList<UhtClass> AllVerseInterfaces => _allVerseInterfaces ?? s_emptyVerseInterfaces;

		/// <summary>
		/// Collection of all verse interfaces including those referenced by those interfaces but excluding
		/// those that already appear in the super class
		/// </summary>
		[JsonConverter(typeof(UhtTypeReadOnlyListSourceNameJsonConverter<UhtClass>))]
		public IReadOnlyList<UhtClass> UniqueVerseInterfaces => _uniqueVerseInterfaces ?? s_emptyVerseInterfaces;

		/// <summary>
		/// List of all verse interfaces implemented by this interface
		/// </summary>
		[JsonIgnore]
		[SuppressMessage("Usage", "CA2227:Collection properties should be read only", Justification = "The parser assigns the list it collects, and it stays null when there is none")]
		[UhtElement]
		public List<UhtTokenList>? VerseInterfaceIdentifiers { get; set; } = null;

		private static readonly List<UhtClass> s_emptyVerseInterfaces = [];
		private List<UhtClass>? _verseInterfaces = null;
		private List<UhtClass>? _allVerseInterfaces = null;
		private List<UhtClass>? _uniqueVerseInterfaces = null;
		private UhtClass? _interfaceClass = null;
		private UhtClass? _nativeInterfaceClass = null;
		private static readonly Lock s_partialsLock = new();
		private List<UhtPartial>? _partials = null;

		// Only set when the class has partials in other modules, otherwise _partials is the list of the module too
		private List<UhtPartial>? _modulePartials = null;

		/// <summary>
		/// Construct a new instance of the class
		/// </summary>
		/// <param name="headerFile">Header being parsed</param>
		/// <param name="namespaceObj">Namespace where the field was defined</param>
		/// <param name="outer">The outer type</param>
		/// <param name="lineNumber">Line number where class begins</param>
		public UhtClass(UhtHeaderFile headerFile, UhtNamespace namespaceObj, UhtType outer, int lineNumber) : base(headerFile, namespaceObj, outer, lineNumber)
		{
			ClassWithin = this;
		}

		#region Input cache support methods
		[SuppressMessage("Style", "IDE0051:Remove unused private members", Justification = "This method is referenced by generated code")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "This method is referenced by generated code")]
		private void OnCacheReadBegin(UhtInputCacheReader reader)
		{
			ClassWithin = this;
		}
		#endregion

		/// <summary>
		/// Returns all the partials of the class, from every module. Only valid once the bases are resolved.
		/// Use this to validate the class and its partials. The generated code of the class must not depend on partials in other modules,
		/// see <see cref="GetModulePartials"/>.
		/// </summary>
		/// <returns>Partials sorted by name</returns>
		public IReadOnlyList<UhtPartial> GetPartials()
		{
			return ClassFlags.HasAnyFlags(EClassFlags.Partial) && _partials != null ? _partials : [];
		}

		/// <summary>
		/// Returns the partials of the class declared in the class's own module. Only valid once the bases are resolved.
		/// These are the only partials the generated code of the class knows about, so the module of the class doesn't have to be
		/// rebuilt when another module adds a partial.
		/// </summary>
		/// <returns>Partials sorted by name, the order their properties follow the class's own properties in</returns>
		public IReadOnlyList<UhtPartial> GetModulePartials()
		{
			return _modulePartials != null && ClassFlags.HasAnyFlags(EClassFlags.Partial) ? _modulePartials : GetPartials();
		}

		/// <summary>
		/// True if the class declares replicated properties itself, rather than only through its partials
		/// </summary>
		[JsonIgnore]
		public bool HasOwnReplicatedProperties => Properties.Any(x => x.PropertyFlags.HasAnyFlags(EPropertyFlags.Net));

		/// <summary>
		/// Add a partial of the class, called by the partial when it resolves the class
		/// </summary>
		/// <param name="partial">Partial extending the class, from any module</param>
		internal void AddPartial(UhtPartial partial)
		{
			// Partials in other headers resolve concurrently
			lock (s_partialsLock)
			{
				_partials ??= [];
				if (partial.Module == Module)
				{
					if (_modulePartials != null)
					{
						InsertPartialSorted(_modulePartials, partial);
					}
				}
				// First partial from another module, the lists differ from now on
				else
				{
					_modulePartials ??= [.. _partials];
				}
				InsertPartialSorted(_partials, partial);
			}
		}

		private static void InsertPartialSorted(List<UhtPartial> partials, UhtPartial partial)
		{
			int index = 0;
			while (index < partials.Count && String.CompareOrdinal(partials[index].SourceName, partial.SourceName) < 0)
			{
				++index;
			}
			partials.Insert(index, partial);
		}

		/// <summary>
		/// Add the given list of tokens as a possible declaration
		/// </summary>
		/// <param name="compilerDirectives">Currently active compiler directives</param>
		/// <param name="tokens">List of declaration tokens</param>
		/// <param name="function">If parsed as part of a UFUNCTION, this will reference it</param>
		public void AddDeclaration(UhtCompilerDirective compilerDirectives, List<UhtToken> tokens, UhtFunction? function)
		{
			_declarations ??= [];
			_declarations.Add(new(compilerDirectives, [.. tokens], function));
		}

		/// <summary>
		/// Search the declarations for a possible declaration match with the given name
		/// </summary>
		/// <param name="name">Name to be located</param>
		/// <param name="foundDeclaration">Information about the matched declaration</param>
		/// <returns>True if a declaration was found with the name.</returns>
		public bool TryGetDeclaration(string name, out UhtFoundDeclaration foundDeclaration)
		{
			if (name.Length > 0)
			{
				if (Declarations != null)
				{
					foreach (UhtDeclaration declaration in Declarations)
					{
						if (declaration.FunctionName.Equals(name, StringComparison.Ordinal))
						{
							foundDeclaration = new UhtFoundDeclaration
							{
								CompilerDirectives = declaration.CompilerDirectives,
								Tokens = declaration.Tokens,
								NameTokenIndex = declaration.ArgumentListStart - 1,
								IsVirtual = declaration.IsVirtual,
							};
							return true;
						}
					}
				}
			}
			if (ClassType == UhtClassType.Interface)
			{
				return NativeInterfaceClass.TryGetDeclaration(name, out foundDeclaration);
			}
			foundDeclaration = new UhtFoundDeclaration();
			return false;
		}

		/// <summary>
		/// Checks to see if the class or any super class has the given flags.
		/// </summary>
		/// <param name="flagsToCheck"></param>
		/// <returns>True if the flags are found</returns>
		public bool HierarchyHasAnyClassFlags(EClassFlags flagsToCheck)
		{
			for (UhtClass? current = this; current != null; current = current.SuperClass)
			{
				if (current.ClassFlags.HasAnyFlags(flagsToCheck))
				{
					return true;
				}
			}
			return false;
		}

		#region Resolution support
		struct GetterSetterToResolve
		{
			public UhtProperty Property { get; set; }
			public bool Setter { get; set; }
			public bool Found { get; set; }
		}

		/// <inheritdoc/>
		protected override void ResolveSuper(UhtResolvePhase resolvePhase)
		{
			base.ResolveSuper(resolvePhase);

			if (_verseInterfaces != null)
			{
				foreach (UhtClass verseInterface in _verseInterfaces)
				{
					verseInterface.Resolve(resolvePhase);
					verseInterface.InterfaceClass.Resolve(resolvePhase);
				}
			}

			// Make sure the class within is resolved.  We have to make sure we don't try to resolve ourselves.
			if (ClassWithin != null && ClassWithin != this)
			{
				ClassWithin.Resolve(resolvePhase);
			}

			switch (resolvePhase)
			{
				case UhtResolvePhase.Bases:
					UhtClass? superClass = SuperClass;

					// Collect all the referenced interfaces
					if (_verseInterfaces?.Count > 0)
					{

						// Collect all referenced interfaces
						_allVerseInterfaces = [.. _verseInterfaces];
						for (int index = 0; index < _allVerseInterfaces.Count; index++)
						{
							UhtClass verseInterface = _allVerseInterfaces[index].InterfaceClass;
							if (verseInterface._verseInterfaces?.Count > 0)
							{
								foreach (UhtClass subInterface in verseInterface._verseInterfaces)
								{
									if (!_allVerseInterfaces.Contains(subInterface))
									{
										_allVerseInterfaces.Add(subInterface);
									}
								}
							}
						}
						
						// Create the collection of unique interfaces
						if (superClass?.AllVerseInterfaces.Count > 0)
						{
							_uniqueVerseInterfaces = [];
							foreach (UhtClass verseInterface in _allVerseInterfaces)
							{
								if (!superClass.AllVerseInterfaces.Contains(verseInterface))
								{
									_uniqueVerseInterfaces.Add(verseInterface);
								}
							}
						}
						else
						{
							_uniqueVerseInterfaces = _allVerseInterfaces;
						}

						foreach (UhtClass subInterface in _allVerseInterfaces)
						{
							HeaderFile.AddReferencedHeader(subInterface);
						}
					}

					switch (ClassType)
					{
						case UhtClassType.Class:
							{
								// Validate some verse settings
								if (!IsVerseField && VerseInterfacesLine != 0)
								{
									this.LogError($"VINTERFACES can only appear of classes marked as Verse classes");
								}

								// Merge the super class flags
								if (superClass != null)
								{
									ClassFlags |= superClass.ClassFlags & EClassFlags.ScriptInherit & ~RemovedClassFlags;
								}

								foreach (UhtStruct baseStruct in Bases)
								{
									if (baseStruct is UhtClass baseClass)
									{
										if (!baseClass.ClassFlags.HasAnyFlags(EClassFlags.Interface))
										{
											this.LogError($"Class '{baseClass.SourceName}' is not an interface; Can only inherit from non-UObjects or UInterface derived interfaces");
										}
										if (baseClass.IsVerseField)
										{
											if (IsVerseField)
											{
												this.LogError($"Interface '{baseClass.SourceName}' must be listed in a VINTERFACES() macro");
											}
											else
											{
												this.LogError($"Non-Verse classes can not inherit the Verse interface '{baseClass.SourceName}");
											}
										}
										ClassFlags |= baseClass.ClassFlags & EClassFlags.ScriptInherit & ~RemovedClassFlags;
									}
								}

								ValidateVerseInterfaces();

								// These following collections only inherit from he parent if they are empty in this class
								if (SparseClassDataTypes.Count == 0)
								{
									AppendStringListMetaData(SuperClass, UhtNames.SparseClassDataTypes, SparseClassDataTypes);
								}
								if (PrioritizeCategories.Count == 0)
								{
									AppendStringListMetaData(SuperClass, UhtNames.PrioritizeCategories, PrioritizeCategories);
								}

								// Merge with categories inherited from the parent.
								MergeCategories();

								SetAndValidateWithinClass(resolvePhase);
								SetAndValidateConfigName();

								// Copy all of the lists back to the meta data
								MetaData.AddIfNotEmpty(UhtNames.ClassGroupNames, ClassGroupNames);
								MetaData.AddIfNotEmpty(UhtNames.AutoCollapseCategories, AutoCollapseCategories);
								MetaData.AddIfNotEmpty(UhtNames.AutoExpandCategories, AutoExpandCategories);
								MetaData.AddIfNotEmpty(UhtNames.PrioritizeCategories, PrioritizeCategories);
								MetaData.AddIfNotEmpty(UhtNames.HideCategories, HideCategories);
								MetaData.AddIfNotEmpty(UhtNames.ShowCategories, ShowCategories);
								MetaData.AddIfNotEmpty(UhtNames.SparseClassDataTypes, SparseClassDataTypes);
								MetaData.AddIfNotEmpty(UhtNames.HideFunctions, HideFunctions);

								MetaData.Add(UhtNames.IncludePath, HeaderFile.IncludeFilePath);
							}
							break;

						case UhtClassType.Interface:
							{
								if (IsVerseField)
								{
									ValidateVerseInterfaces();
								}

								if (superClass != null)
								{
									ClassFlags |= superClass.ClassFlags & EClassFlags.ScriptInherit;
									if (!superClass.ClassFlags.HasAnyFlags(EClassFlags.Native))
									{
										throw new UhtException(this, $"Native classes cannot extend non-native classes");
									}
									ClassWithin = superClass.ClassWithin;
								}
								else
								{
									ClassWithin = Session.UObject;
								}
							}
							break;

						case UhtClassType.NativeInterface:
							if (_interfaceClass is not null && _interfaceClass.IsVerseField)
							{
								if (superClass != Session.IInterface)
								{
									this.LogError($"Verse native interface must derived from IInterface");
								}
							}
							break;

						case UhtClassType.VModule:
							ClassWithin = superClass != null ? superClass.ClassWithin : Session.UObject;

							foreach (UhtFunction function in Functions)
							{
								if (!function.FunctionFlags.HasAnyFlags(EFunctionFlags.Static) ||
									!function.FunctionExportFlags.HasAnyFlags(UhtFunctionExportFlags.CppStatic))
								{
									this.LogError($"Verse modules class's '{SourceName}' function '{function.SourceName}' must be declared as static");
								}
							}
							break;

						default:
							throw new UhtIceException("Unexpected class type");
					}
					break;

				case UhtResolvePhase.Properties:

					// The new VM requires that we propagate properties to sub interfaces
					if ((ClassType == UhtClassType.Class || ClassType == UhtClassType.Interface) && IsVerseField)
					{
						foreach (UhtClass verseInterface in UniqueVerseInterfaces)
						{
							foreach (UhtProperty property in verseInterface.InterfaceClass.Properties)
							{

								// If this property is already cloned, skip since it is just one cloned from
								// the base interface.
								if (property.IsAutoGenerated)
								{
									continue;
								}

								// Check for duplicate engine name
								if (FindEngineType(UhtFindOptions.Property | UhtFindOptions.SelfOnly, property.EngineName) != null)
								{
									continue;
								}

								// Check for duplicate source name.
								UhtToken token = new(UhtTokenType.Identifier);
								token.Value = property.SourceName;
								UhtTokenList tokenList = new();
								tokenList.AddToken(token);
								if (FindSourceType(UhtFindOptions.Property | UhtFindOptions.SelfOnly, tokenList) != null)
								{
									continue;
								}

								// Clone the property
								UhtProperty clone = (UhtProperty)property.Clone(this);
								clone.TypeExportFlags |= UhtTypeExportFlags.AutoGenerated;
								AddChild(clone); // adding the child will also add to the class's symbol tables when cloned is set
							}
						}
					}
					break;
			}
		}

		private void ValidateVerseInterfaces()
		{
			foreach (UhtClass verseInterface in VerseInterfaces)
			{
				if (verseInterface.ClassType != UhtClassType.NativeInterface)
				{
					this.LogError($"Class '{verseInterface.SourceName}' is not a native interface");
				}
				if (!verseInterface.IsVerseField)
				{
					this.LogError($"Class '{verseInterface.SourceName}' is not a Verse interface");
				}
			}
		}

		/// <summary>
		/// Locate the native interface for the given interface
		/// </summary>
		/// <param name="nativeInterfaces">Collection of native interfaces found in the same header</param>
		public void ResolveInterface(Dictionary<string, UhtClass> nativeInterfaces)
		{
			if (ClassType != UhtClassType.Interface)
			{
				throw new UhtIceException("Calling ResolveInterface on something that isn't an interface");
			}

			string nativeInterfaceName = $"I{SourceName.AsSpan()[1..]}";
			string verseNativeInterfaceName = $"I{SourceName}";
			if (!nativeInterfaces.TryGetValue(nativeInterfaceName, out UhtClass? nativeInterface) && IsVerseField)
			{
				nativeInterfaces.TryGetValue(verseNativeInterfaceName, out nativeInterface);
			}

			if (nativeInterface == null)
			{
				if (IsVerseField)
				{
					this.LogError($"UInterface '{SourceName}' parsed without a corresponding '{nativeInterfaceName}' or Verse's name '{verseNativeInterfaceName}' in the same header");
				}
				else
				{
					this.LogError($"UInterface '{SourceName}' parsed without a corresponding '{nativeInterfaceName}' in the same header");
				}
			}
			else if (nativeInterface.ClassType != UhtClassType.NativeInterface)
			{
				this.LogError($"UInterface '{SourceName}' expected native interface '{nativeInterfaceName}' is not a native interface");
			}
			else
			{

				// Associate the two
				_nativeInterfaceClass = nativeInterface;
				nativeInterface._interfaceClass = this;
				nativeInterface.Outer = Outer;
				if (IsVerseField)
				{
					nativeInterface.VerseName = nativeInterface.SourceName;
					nativeInterface.FieldExportFlags |= UhtFieldExportFlags.VerseField;
				}

				// Move native interface children into the interface
				foreach (UhtType child in nativeInterface.Children)
				{
					child.Outer = this;
					AddChild(child);
				}
				nativeInterface.ClearChildren();

				//COMPATIBILITY-TODO - Use the native interface access specifier
				GeneratedBodyAccessSpecifier = nativeInterface.GeneratedBodyAccessSpecifier;

				if (nativeInterface.GeneratedBodyLineNumber == -1)
				{
					nativeInterface.LogError("Expected a GENERATED_BODY() at the start of the native interface");
				}
			}
		}

		/// <summary>
		/// Check to see if the native interface has been attached to an interface
		/// </summary>
		/// <returns>True if the native interface is to remain a child</returns>
		/// <exception cref="UhtIceException"></exception>
		public bool ResolveNativeInterface()
		{
			if (ClassType != UhtClassType.NativeInterface)
			{
				throw new UhtIceException("Calling ResolveNativeInterface on something that isn't a native interface");
			}

			if (_interfaceClass != null)
			{
				return true;
			}

			if (HasGeneratedBody || Children.Count != 0)
			{
				this.LogError($"Native interface '{SourceName}' parsed without a corresponding UInterface");
				return true;
			}
			return false;
		}

		/// <inheritdoc/>
		protected override void ResolveSelf(UhtResolvePhase phase)
		{
			base.ResolveSelf(phase);

			switch (phase)
			{
				case UhtResolvePhase.Bind:
					if (this != Session.UObject) // Don't try to find UObjectBaseUtility
					{
						BindSuper(SuperIdentifier, UhtFindOptions.Class);
					}
					BindBases(BaseIdentifiers, UhtFindOptions.Class);
					BindVerseInterfaces();
					break;

				case UhtResolvePhase.Bases:

					// Check to see if this class matches an entry in the ClassCastFlags.  If it does, that
					// becomes our ClassCastFlags.  If not, then we inherit the flags from the super.
					if (Enum.TryParse<EClassCastFlags>(SourceName, false, out EClassCastFlags found))
					{
						if (found != EClassCastFlags.None)
						{
							ClassCastFlags = found;
						}
					}
					if (ClassCastFlags == EClassCastFlags.None && SuperClass != null)
					{
						ClassCastFlags = SuperClass.ClassCastFlags;
					}

					// force members to be 'blueprint read only' if in a const class
					// This must be done after the Const flag has been propagated from the parent
					// and before properties have been finalized.
					if (ClassType == UhtClassType.Class && ClassFlags.HasAnyFlags(EClassFlags.Const))
					{
						foreach (UhtProperty property in Properties)
						{
							property.PropertyFlags |= EPropertyFlags.BlueprintReadOnly;
							property.PropertyExportFlags |= UhtPropertyExportFlags.ImpliedBlueprintPure;
						}
					}
					break;

				case UhtResolvePhase.Properties:
					ResolveProperties(UhtPropertyParseOptions.AddModuleRelativePath);
					break;

				case UhtResolvePhase.Final:
					foreach (UhtProperty property in Properties)
					{
						if (property.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.FieldNotify))
						{
							ClassExportFlags |= UhtClassExportFlags.HasFieldNotify;
						}

						if (property.PropertyFlags.HasAnyFlags(EPropertyFlags.Net))
						{
							ClassExportFlags |= UhtClassExportFlags.SelfHasReplicatedProperties;
						}
					}

					foreach (UhtFunction function in Functions)
					{
						if (function.FunctionExportFlags.HasAnyFlags(UhtFunctionExportFlags.FieldNotify))
						{
							ClassExportFlags |= UhtClassExportFlags.HasFieldNotify;
						}
					}

					// Replicated properties of partials are replicated as part of this class, so the class declares their net fields
					if (!ClassExportFlags.HasAnyFlags(UhtClassExportFlags.SelfHasReplicatedProperties) && GetModulePartials().Any(x => x.NetProperties.Any()))
					{
						ClassExportFlags |= UhtClassExportFlags.SelfHasReplicatedProperties;
					}

					// Config properties of partials are loaded as part of the owner class and the classes deriving from it.
					// Partial properties aren't parsed yet when SetAndValidateConfigName runs, so the flag is set here.
					if (!ClassFlags.HasAnyFlags(EClassFlags.Config))
					{
						for (UhtClass? classObj = this; classObj != null; classObj = classObj.SuperClass)
						{
							if (classObj.GetModulePartials().Any(x => x.Properties.Any(p => p.PropertyFlags.HasAnyFlags(EPropertyFlags.Config))))
							{
								ClassFlags |= EClassFlags.Config;
								break;
							}
						}

						if (ClassFlags.HasAnyFlags(EClassFlags.Config) && Config.Length == 0)
						{
							for (UhtClass? superClass = SuperClass; superClass != null && Config.Length == 0; superClass = superClass.SuperClass)
							{
								Config = superClass.Config;
							}
							if (Config.Length == 0)
							{
								this.LogError("Classes with config / globalconfig member variables need to specify config file.");
								Config = "Engine";
							}
						}
					}

					if (SuperClass != null)
					{
						if (SuperClass.ClassExportFlags.HasAnyFlags(UhtClassExportFlags.HasReplciatedProperties))
						{
							ClassExportFlags |= UhtClassExportFlags.SuperHasReplicatedProperties;
						}
					}

					if (!ClassFlags.HasAnyFlags(EClassFlags.Interface))
					{
						if (ClassExportFlags.HasAnyFlags(UhtClassExportFlags.SelfHasReplicatedProperties))
						{
							if (TryGetDeclaration("GetLifetimeReplicatedProps", out UhtFoundDeclaration _))
							{
								ClassExportFlags |= UhtClassExportFlags.HasGetLifetimeReplicatedProps;
							}
						}
					}

					ResolveGetterSetters(Properties, Declarations);
					break;
			}
		}

		/// <summary>
		/// Match the getters and setters the properties ask for with the declarations of the type declaring them
		/// </summary>
		/// <param name="properties">Properties of the type</param>
		/// <param name="declarations">Declarations recorded in the type</param>
		internal static void ResolveGetterSetters(IEnumerable<UhtProperty> properties, IList<UhtDeclaration>? declarations)
		{
			Dictionary<string, List<GetterSetterToResolve>>? getterSettersToResolve = null;
			foreach (UhtProperty property in properties)
			{
				AddGetterSettersToResolve(ref getterSettersToResolve, property);
			}
			if (getterSettersToResolve != null && declarations != null)
			{
				MatchGetterSetters(getterSettersToResolve, declarations);
			}
		}

		private static void AddGetterSettersToResolve(ref Dictionary<string, List<GetterSetterToResolve>>? getterSettersToResolve, UhtProperty property)
		{
			if (!property.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.GetterSpecifiedNone))
			{
				if (property.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.GetterSpecified))
				{
					// if it's Auto, it will be generated so no need to look for a user implementation
					if (property.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.GetterSpecifiedAuto))
					{
						property.PropertyExportFlags |= UhtPropertyExportFlags.GetterFound;
						property.Getter = "Get" + property.SourceName;
					}
					else
					{
						getterSettersToResolve = AddGetterSetter(getterSettersToResolve, property.Getter ?? $"Get{property.SourceName}", property, false);
					}
				}
			}

			if (!property.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.SetterSpecifiedNone))
			{
				if (property.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.SetterSpecified))
				{
					// if it's Auto, it will be generated so no need to look for a user implementation
					if (property.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.SetterSpecifiedAuto))
					{
						property.PropertyExportFlags |= UhtPropertyExportFlags.SetterFound;
						property.Setter = "Set" + property.SourceName;
					}
					else
					{
						getterSettersToResolve = AddGetterSetter(getterSettersToResolve, property.Setter ?? $"Set{property.SourceName}", property, true);
					}
				}
			}
		}

		private static void MatchGetterSetters(Dictionary<string, List<GetterSetterToResolve>> getterSettersToResolve, IList<UhtDeclaration> declarations)
		{
			foreach (UhtDeclaration declaration in declarations)
			{

				// Locate the index of the name
				int nameIndex = 0;
				for (; nameIndex < declaration.Tokens.Length - 1; ++nameIndex)
				{
					if (declaration.Tokens[nameIndex + 1].IsValue('('))
					{
						break;
					}
				}

				string name = declaration.Tokens[nameIndex].Value.ToString();
				if (getterSettersToResolve.TryGetValue(name, out List<GetterSetterToResolve>? getterSetters))
				{
					for (int index = 0; index < getterSetters.Count; ++index)
					{
						GetterSetterToResolve gs = getterSetters[index];
						if (!gs.Found)
						{
							if (TryMatchGetterSetter(gs.Property, gs.Setter, declaration, nameIndex))
							{
								gs.Found = true;
								getterSetters[index] = gs;
								gs.Property.PropertyExportFlags |= gs.Setter ? UhtPropertyExportFlags.SetterFound : UhtPropertyExportFlags.GetterFound;
								if (gs.Setter)
								{
									gs.Property.Setter = name;
								}
								else
								{
									gs.Property.Getter = name;
								}
							}
						}
					}
				}
			}
		}

		/// <inheritdoc/>
		protected override void ResolveChildren(UhtResolvePhase phase)
		{
			base.ResolveChildren(phase);

			switch (phase)
			{
				case UhtResolvePhase.Final:
					if (ScanForInstancedReferenced(false))
					{
						ClassFlags |= EClassFlags.HasInstancedReference;
					}
					break;
			}
		}

		/// <inheritdoc/>
		protected override bool ScanForInstancedReferencedInternal(bool deepScan)
		{
			if (ClassFlags.HasAnyFlags(EClassFlags.HasInstancedReference))
			{
				return true;
			}

			if (SuperClass != null && SuperClass.ScanForInstancedReferenced(deepScan))
			{
				return true;
			}

			return base.ScanForInstancedReferencedInternal(deepScan);
		}

		private void MergeCategories()
		{
			MergeShowCategories();

			// Merge ShowFunctions and HideFunctions
			AppendStringListMetaData(SuperClass, UhtNames.HideFunctions, HideFunctions);
			foreach (string value in ShowFunctions)
			{
				HideFunctions.RemoveSwap(value);
			}
			ShowFunctions.Clear();

			// Merge AutoExpandCategories and AutoCollapseCategories (we still want to keep AutoExpandCategories though!)
			List<string> parentAutoExpandCategories = GetStringListMetaData(SuperClass, UhtNames.AutoExpandCategories);
			List<string> parentAutoCollapseCategories = GetStringListMetaData(SuperClass, UhtNames.AutoCollapseCategories);

			foreach (string value in AutoExpandCategories)
			{
				AutoCollapseCategories.RemoveSwap(value);
				parentAutoCollapseCategories.RemoveSwap(value);
			}

			// Do the same as above but the other way around
			foreach (string value in AutoCollapseCategories)
			{
				AutoExpandCategories.RemoveSwap(value);
				parentAutoExpandCategories.RemoveSwap(value);
			}

			// Once AutoExpandCategories and AutoCollapseCategories for THIS class have been parsed, add the parent inherited categories
			AutoCollapseCategories.AddRange(parentAutoCollapseCategories);
			AutoExpandCategories.AddRange(parentAutoExpandCategories);
		}

		private void MergeShowCategories()
		{

			// Add the super class hide categories and prime the output show categories with the parent
			List<string> outShowCategories = GetStringListMetaData(SuperClass, UhtNames.ShowCategories);
			AppendStringListMetaData(SuperClass, UhtNames.HideCategories, HideCategories);

			// If this class has new show categories, then merge them
			if (ShowCategories.Count != 0)
			{
				StringBuilder subCategoryPath = new();
				foreach (string value in ShowCategories)
				{

					// if we didn't find this specific category path in the HideCategories metadata
					if (!HideCategories.RemoveSwap(value))
					{
						string[] subCategories = value.ToString().Split('|', StringSplitOptions.RemoveEmptyEntries);

						subCategoryPath.Clear();
						// look to see if any of the parent paths are excluded in the HideCategories list
						for (int categoryPathIndex = 0; categoryPathIndex < subCategories.Length - 1; ++categoryPathIndex)
						{
							subCategoryPath.Append(subCategories[categoryPathIndex]);
							// if we're hiding a parent category, then we need to flag this sub category for show
							if (HideCategories.Contains(subCategoryPath.ToString()))
							{
								outShowCategories.AddUnique(value);
								break;
							}
							subCategoryPath.Append('|');
						}
					}
				}
			}

			// Replace the show categories
			ShowCategories.Clear();
			ShowCategories.AddRange(outShowCategories);
		}

		private void SetAndValidateWithinClass(UhtResolvePhase resolvePhase)
		{
			// The class within must be a child of any super class within
			UhtClass expectedClassWithin = SuperClass != null ? SuperClass.ClassWithin : Session.UObject;

			// Process all of the class specifiers
			if (!String.IsNullOrEmpty(ClassWithinIdentifier))
			{
				UhtClass? specifiedClassWithin = (UhtClass?)Session.EngineSymbolTable.FindType(null, UhtFindOptions.Class, ClassWithinIdentifier);

				if (specifiedClassWithin == null)
				{
					this.LogError($"Within class '{ClassWithinIdentifier}' not found");
				}
				else
				{

					// Make sure the class within has been resolved to this phase.  We don't need to worry about the super since we know 
					// that it has already been resolved.
					if (specifiedClassWithin != this)
					{
						specifiedClassWithin.Resolve(resolvePhase);
					}

					if (specifiedClassWithin.IsChildOf(Session.UInterface))
					{
						this.LogError("Classes cannot be 'within' interfaces");
					}
					else if (!specifiedClassWithin.IsChildOf(expectedClassWithin))
					{
						this.LogError($"Cannot override within class with '{specifiedClassWithin.SourceName}' since it isn't a child of parent class's expected within '{expectedClassWithin.SourceName}'");
					}
					else
					{
						ClassWithin = specifiedClassWithin;
					}
				}
			}

			// If we don't have a class within set, then just use the expected within
			else
			{
				ClassWithin = expectedClassWithin;
			}
		}

		private void SetAndValidateConfigName()
		{
			// Since this flag is computed in this method, we have to re-propagate the flag from the super
			// just in case they were defined in this source file.
			if (SuperClass != null)
			{
				ClassFlags |= SuperClass.ClassFlags & EClassFlags.Config;
			}

			// Set the class config flag if any properties have config
			if (!ClassFlags.HasAnyFlags(EClassFlags.Config))
			{
				foreach (UhtProperty property in Properties)
				{
					if (property.PropertyFlags.HasAnyFlags(EPropertyFlags.Config))
					{
						ClassFlags |= EClassFlags.Config;
						break;
					}
				}
			}

			if (Config.Length > 0)
			{
				// if the user specified "inherit", we're just going to use the parent class's config filename
				// this is not actually necessary but it can be useful for explicitly communicating config-ness
				if (Config.Equals("inherit", StringComparison.OrdinalIgnoreCase))
				{
					if (SuperClass == null)
					{
						this.LogError($"Cannot inherit config filename for class '{SourceName}' when it has no super class");
					}
					else if (SuperClass.Config.Length == 0)
					{
						this.LogError($"Cannot inherit config filename for class '{SourceName}' when parent class '{SuperClass.SourceName}' has no config filename");
					}
					else
					{
						Config = SuperClass.Config;
					}
				}
			}
			else if (ClassFlags.HasAnyFlags(EClassFlags.Config) && SuperClass != null)
			{
				Config = SuperClass.Config;
			}

			if (ClassFlags.HasAnyFlags(EClassFlags.Config) && Config.Length == 0)
			{
				this.LogError("Classes with config / globalconfig member variables need to specify config file.");
				Config = "Engine";
			}
		}

		private static List<string> GetStringListMetaData(UhtType? type, string key)
		{
			List<string> outStrings = [];
			AppendStringListMetaData(type, key, outStrings);
			return outStrings;
		}

		private static void AppendStringListMetaData(UhtType? type, string key, List<string> stringList)
		{
			if (type != null)
			{
				string[]? values = type.MetaData.GetStringArray(key);
				if (values != null)
				{
					foreach (string value in values)
					{
						//COMPATIBILITY-TODO - TEST - This preserves duplicates that are in old UHT
						//StringList.AddUnique(Value);
						stringList.Add(value);
					}
				}
			}
		}

		/// <inheritdoc/>
		public override StringBuilder AppendForwardDeclaration(StringBuilder builder)
		{
			return builder.Append($"class {SourceName};");
		}

		/// <summary>
		/// Given a token stream, verify that it matches the expected signature for a getter/setter
		/// </summary>
		/// <param name="property">Property requesting the setter/getter</param>
		/// <param name="setter">If true, a setter is expected</param>
		/// <param name="declaration">The declaration being tested</param>
		/// <param name="nameIndex">The index of the token with the expected getter/setter name</param>
		/// <returns>True if the declaration matches</returns>
		private static bool TryMatchGetterSetter(UhtProperty property, bool setter, UhtDeclaration declaration, int nameIndex)
		{
			UhtToken[] tokens = declaration.Tokens;
			int tokenIndex = 0;
			int tokenCount = tokens.Length;

			// Skip all of the API and virtual keywords
			for (; tokenIndex < tokenCount && (tokens[tokenIndex].IsValue("virtual") || tokens[tokenIndex].Value.Span.EndsWith("_API", StringComparison.Ordinal)); ++tokenIndex)
			{
				// Nothing to do in the body
			}

			int typeIndex;
			int typeCount;

			// Verify the format of the function declaration and extract the type
			if (setter)
			{

				// The return type must be 'void'
				if (tokenIndex == tokenCount || !tokens[tokenIndex].IsValue("void"))
				{
					return false;
				}
				tokenIndex++;

				// Followed by the name
				if (tokenIndex == tokenCount || tokenIndex != nameIndex)
				{
					return false;
				}
				tokenIndex++;

				// Followed by the '('
				if (tokenIndex == tokenCount || !tokens[tokenIndex].IsValue('('))
				{
					return false;
				}
				tokenIndex++;

				// Skip any UPARAM only in actual functions
				if (declaration.Function != null && tokenIndex < tokenCount && tokens[tokenIndex].IsIdentifier("UPARAM"))
				{
					tokenIndex++;
					if (tokenIndex == tokenCount || !tokens[tokenIndex].IsValue('('))
					{
						return false;
					}
					tokenIndex++;
					int paramCount = 1;
					while (tokenIndex < tokenCount && paramCount > 0)
					{
						if (tokens[tokenIndex].IsValue(')'))
						{
							paramCount--;
						}
						else if (tokens[tokenIndex].IsValue('('))
						{
							paramCount++;
						}
						tokenIndex++;
					}
					if (paramCount > 0)
					{
						return false;
					}
				}

				// Find the ')'
				typeIndex = tokenIndex;
				while (true)
				{
					if (tokenIndex == tokenCount)
					{
						return false;
					}
					if (tokens[tokenIndex].IsValue(')'))
					{
						typeCount = tokenIndex - typeIndex;
						break;
					}
					tokenIndex++;
				}
			}
			else
			{
				// Get the type range
				typeIndex = tokenIndex;
				typeCount = nameIndex - typeIndex;
				tokenIndex = nameIndex + 1;

				// Followed by the '('
				if (tokenIndex == tokenCount || !tokens[tokenIndex].IsValue('('))
				{
					return false;
				}
				tokenIndex++;

				// Followed by the ')'
				if (tokenIndex == tokenCount || !tokens[tokenIndex].IsValue(')'))
				{
					return false;
				}
				tokenIndex++;

				// Followed by the "const"
				if (tokenIndex == tokenCount || !tokens[tokenIndex].IsValue("const"))
				{
					return false;
				}
#pragma warning disable IDE0059 // Unnecessary assignment of a value
				tokenIndex++;
#pragma warning restore IDE0059 // Unnecessary assignment of a value
			}

			// Verify the type
			{
				using BorrowStringBuilder borrower = new(StringBuilderCache.Small);
				StringBuilder builder = borrower.StringBuilder;
				builder.Append($"{property.TypeText.GetterSetterArg}");
				if (property.IsStaticArray)
				{
					if (declaration.Function == null)
					{
						builder.Append('*');
					}
					else
					{
						builder.Append($"[{property.ArrayDimensions}]");
					}
				}
				string expectedType = builder.ToString();
				int typeEnd = typeIndex + typeCount;

				// We will do a somewhat brute force string compare to avoid constructing an expected
				// string or parsing the required string
				ReadOnlySpan<char> expectedSpan = expectedType.AsSpan().Trim();

				// skip const. We allow const in parameter and return values even if the property is not const
				if (typeIndex < typeEnd && tokens[typeIndex].IsIdentifier("const"))
				{
					typeIndex++;
				}

				// Loop until we are done
				while (typeIndex < typeEnd && expectedSpan.Length > 0)
				{
					UhtToken token = tokens[typeIndex];
					ReadOnlySpan<char> tokenSpan = token.Value.Span;

					// Make sure we match the expected type
					if (tokenSpan.Length > expectedSpan.Length ||
						!expectedSpan.StartsWith(tokenSpan, StringComparison.Ordinal))
					{
						return false;
					}

					// Extract the remaining part of the string we expect to match
					expectedSpan = expectedSpan[tokenSpan.Length..].TrimStart();
					typeIndex++;
				}

				// Consume any '&' for reference support
				if (typeIndex < typeEnd && tokens[typeIndex].IsSymbol('&'))
				{
					typeIndex++;
				}

				// For setters, there can be an identifier
				if (setter && typeIndex < typeEnd && tokens[typeIndex].IsIdentifier())
				{
					typeIndex++;
				}

				// We must be at the end for a match
				if (typeIndex != typeEnd)
				{
					return false;
				}
			}

			// Validate the #if blocks.  This should really be done during validation
			string funcType = setter ? "setter" : "getter";
			UhtPropertyExportFlags testFlag = setter ? UhtPropertyExportFlags.SetterSpecified : UhtPropertyExportFlags.GetterSpecified;
			if (declaration.CompilerDirectives.HasAnyFlags(UhtCompilerDirective.WithEditor))
			{
				if (property.PropertyExportFlags.HasAnyFlags(testFlag))
				{
					property.LogError(tokens[0].InputLine, $"Property {property.SourceName} {funcType} function {tokens[nameIndex].Value} "
						+ "cannot be declared within WITH_EDITOR block. Use WITH_EDITORONLY_DATA instead.");
				}
				return false;
			}
			if (declaration.CompilerDirectives.HasAnyFlags(UhtCompilerDirective.WithEditorOnlyData) && !property.PropertyFlags.HasAnyFlags(EPropertyFlags.EditorOnly))
			{
				if (property.PropertyExportFlags.HasAnyFlags(testFlag))
				{
					property.LogError(tokens[0].InputLine, $"Property {property.SourceName} is not editor-only but its {funcType} function '{tokens[nameIndex].Value}' is");
				}
				return false;
			}
			if (declaration.Function != null)
			{
				if (!declaration.Function.FunctionFlags.HasAnyFlags(EFunctionFlags.Native))
				{
					property.LogError(tokens[0].InputLine, $"Property {property.SourceName} {funcType} function '{tokens[nameIndex].Value}' has to be native");
				}
				if (declaration.Function.FunctionFlags.HasAnyFlags(EFunctionFlags.Net | EFunctionFlags.Event))
				{
					property.LogError(tokens[0].InputLine, $"Property {property.SourceName} {funcType} function '{tokens[nameIndex].Value}' cannot be a net or an event");
				}
			}
			return true;
		}

		/// <summary>
		/// Add a requested getter/setter function name
		/// </summary>
		/// <param name="getterSettersToResolve">Dictionary containing the lookup by function name.  Will be created if null.</param>
		/// <param name="name">Name of the getter/setter</param>
		/// <param name="property">Property requesting the getter/setter</param>
		/// <param name="setter">True if this is a setter</param>
		/// <returns>Resulting dictionary</returns>
		private static Dictionary<string, List<GetterSetterToResolve>> AddGetterSetter(Dictionary<string, List<GetterSetterToResolve>>? getterSettersToResolve, string name, UhtProperty property, bool setter)
		{
			getterSettersToResolve ??= [];
			if (!getterSettersToResolve.TryGetValue(name, out List<GetterSetterToResolve>? getterSetters))
			{
				getterSetters = [];
				getterSettersToResolve.Add(name, getterSetters);
			}
			getterSetters.Add(new GetterSetterToResolve { Property = property, Setter = setter });
			return getterSettersToResolve;
		}
		#endregion

		#region Validation support
		/// <inheritdoc/>
		protected override UhtValidationOptions Validate(UhtValidationOptions options)
		{
			options = base.Validate(options);

			// Classes must start with a valid prefix
			if (!IsVerseField)
			{
				string expectedClassName = EngineNamePrefix + EngineName;
				if (expectedClassName != SourceName)
				{
					this.LogError($"Class '{SourceName}' has an invalid Unreal prefix, expecting '{expectedClassName}'");
				}
			}

			// Make sure the verse functions match up
			ValidateVerseFunctions();

			// A developer module's class in a runtime module's package must never be needed by a cooked game
			if (Outer is UhtPackage package && UhtModule.IsDeveloperShareOfRuntimePackage(package) && !ClassFlags.HasAnyFlags(EClassFlags.Optional))
			{
				this.LogError($"Class '{SourceName}' of developer module {Module.ShortName} is in the package of runtime module {package.SourceName["/Script/".Length..]}, so it must be Optional");
			}

			// If we have a super class
			if (SuperClass != null)
			{
				if (!ClassFlags.HasAnyFlags(EClassFlags.NotPlaceable) && SuperClass.ClassFlags.HasAnyFlags(EClassFlags.NotPlaceable))
				{
					this.LogError("The 'placeable' specifier cannot override a 'nonplaceable' base class. Classes are assumed to be placeable by default. "
						+ "Consider whether using the 'abstract' specifier on the base class would work.");
				}

				// Native interfaces don't require a super class, but UHT technically allows it.
				if (ClassType == UhtClassType.Interface || ClassType == UhtClassType.NativeInterface)
				{
					if (IsVerseField)
					{
						if (ClassType == UhtClassType.Interface && SuperClass != Session.UInterface)
						{
							this.LogError($"Verse Interface class '{SourceName}' must inherit from UInterface'");
						}
						else if (ClassType == UhtClassType.NativeInterface && SuperClass != Session.IInterface)
						{
							this.LogError($"Verse Native Interface class '{SourceName}' must inherit from IInterface'");
						}
					}
					else if (this != Session.UInterface && !SuperClass.ClassFlags.HasAnyFlags(EClassFlags.Interface))
					{
						this.LogError($"Interface class '{SourceName}' cannot inherit from non-interface class '{SuperClass.SourceName}'");
					}
				}
			}

			// If we don't have a super class
			else
			{
				if (ClassType == UhtClassType.Interface)
				{
					this.LogError($"Interface '{SourceName}' must derive from an interface or UInterface");
				}
				else if (ClassType == UhtClassType.Class && this != Session.UObject)
				{
					this.LogError($"UClass '{SourceName}' should derive from UObject or another UClass");
				}
			}

			if (ClassFlags.HasAnyFlags(EClassFlags.NeedsDeferredDependencyLoading) && !IsChildOf(Session.UClass))
			{
				// CLASS_NeedsDeferredDependencyLoading can only be set on classes derived from UClass
				this.LogError($"'NeedsDeferredDependencyLoading' is set on '{SourceName}' but the flag can only be used with classes derived from UClass.");
			}

			if (ClassExportFlags.HasAnyFlags(UhtClassExportFlags.HasFieldNotify))
			{
				if (Session.INotifyFieldValueChanged == null)
				{
					this.LogError($"UClass '{SourceName}' has FieldNotify elements but the interface 'INotifyFieldValueChanged' is not defined.");
				}
				else if (!ImplementsInterface(Session.INotifyFieldValueChanged))
				{
					this.LogError($"UClass '{SourceName}' need to implement the interface INotifyFieldValueChanged' to support FieldNotify.");
				}
			}

			ValidateProperties();

			if (ClassFlags.HasAnyFlags(EClassFlags.Partial))
			{
				ValidatePartialMemberNames();
			}

			// Perform any validation specific to the class type
			switch (ClassType)
			{
				case UhtClassType.Class:
					{
						// Don't allow actor classes to be declared EditInlineNew.  Verse classes are the exception: like the classes
						// the runtime generates for Verse (FSolClassGenerator::Prepare), which validates the flag, every Verse class is
						// EditInlineNew (see UhtClassParser), including the Verse classes derived from actors.
						if (ClassFlags.HasAnyFlags(EClassFlags.EditInlineNew))
						{                           
							if (!IsVerseField && IsChildOf(Session.AActor))
							{
								this.LogError("Invalid class attribute: Creating actor instances via the property window is not allowed");
							}
						}

						// Make sure both RequiredAPI and MinimalAPI aren't specified
						if (ClassFlags.HasAllFlags(EClassFlags.MinimalAPI | EClassFlags.RequiredAPI))
						{
							this.LogError("MinimalAPI cannot be specified when the class is fully exported using a MODULENAME_API macro");
						}

						// Make sure that all interface functions are implemented property
						// Iterate over all the bases looking for any interfaces
						foreach (UhtStruct baseStruct in Bases)
						{

							// Skip children that aren't interfaces or if a common ancestor
							UhtClass? baseClass = baseStruct as UhtClass;
							if (baseClass == null || baseClass.ClassType == UhtClassType.Class || IsChildOf(baseClass))
							{
								continue;
							}

							// Loop through the function to make sure they are implemented
							foreach (UhtFunction baseFunction in SelfOrInterface.Functions)
							{
								// Delegate signature functions are simple stubs and aren't required to be implemented (they are not callable)
								bool implemented = baseFunction.FunctionFlags.HasAnyFlags(EFunctionFlags.Delegate);

								// Try to find an existing function
								foreach (UhtFunction function in Functions)
								{
									if (function.SourceName != baseFunction.SourceName)
									{
										continue;
									}

									if (baseFunction.FunctionFlags.HasAnyFlags(EFunctionFlags.Event) && !function.FunctionFlags.HasAnyFlags(EFunctionFlags.Event))
									{
										function.LogError($"Implementation of function '{function.SourceName}' must be declared as 'event' to match declaration in interface '{baseClass.SourceName}'");
									}

									if (baseFunction.FunctionFlags.HasAnyFlags(EFunctionFlags.Delegate) && !function.FunctionFlags.HasAnyFlags(EFunctionFlags.Delegate))
									{
										function.LogError($"Implementation of function '{function.SourceName}' must be declared as 'delegate' to match declaration in interface '{baseClass.SourceName}'");
									}

									implemented = true;

									if (baseFunction.Properties.Count != function.Properties.Count)
									{
										function.LogError($"Implementation of function '{function.SourceName}' conflicts with interface '{baseClass.SourceName}' - different number of parameters ({function.Properties.Count}/{baseFunction.Properties.Count})");
										continue;
									}

									for (int index = 0; index < function.Properties.Count; ++index)
									{
										UhtProperty baseProperty = baseFunction.Properties[index];
										UhtProperty property = function.Properties[index];
										if (!baseProperty.MatchesType(property))
										{
											if (baseProperty.PropertyFlags.HasAnyFlags(EPropertyFlags.ReturnParm))
											{
												function.LogError($"Implementation of function '{function.SourceName}' conflicts only by return type with interface '{baseClass.SourceName}'");
											}
											else
											{
												function.LogError($"Implementation of function '{function.SourceName}' conflicts type with interface '{baseClass.SourceName}' - parameter {index} '{property.SourceName}'");
											}
										}
									}
								}

								// Verify that if this has blueprint-callable functions that are not implementable events, we've implemented them as a UFunction in the target class
								if (!implemented
									&& baseFunction.FunctionFlags.HasAnyFlags(EFunctionFlags.BlueprintCallable)
									&& !baseFunction.FunctionFlags.HasAnyFlags(EFunctionFlags.BlueprintEvent)
									&& !SelfOrInterface.CannotImplementInBlueprints())
								{
									this.LogError($"Missing UFunction implementation of function '{baseFunction.SourceName}' from interface '{baseClass.SourceName}'.  This function needs a UFUNCTION() declaration.");
								}
							}
						}
					}

					if (!ClassFlags.HasAnyFlags(EClassFlags.Interface))
					{
						// UObject::GetLifetimeReplicatedProps registers the replicated properties of partials, so only the class's own ones need a declaration
						if (ClassExportFlags.HasAnyFlags(UhtClassExportFlags.SelfHasReplicatedProperties) &&
							!ClassExportFlags.HasAnyFlags(UhtClassExportFlags.HasGetLifetimeReplicatedProps) &&
							GeneratedCodeVersion != EGeneratedCodeVersion.V1 &&
							HasOwnReplicatedProperties)
						{
							this.LogError($"Class {SourceName} has Net flagged properties and should declare member function: void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override");
						}
					}
					break;

				case UhtClassType.Interface:
					{

						// Verify that our supers match
						if (NativeInterfaceClass != null && SuperClass != null)
						{
							if (SuperClass == Session.UInterface)
							{
								if (NativeInterfaceClass.SuperClass != null && NativeInterfaceClass.SuperClass != Session.IInterface)
								{
									this.LogError($"Interface {SourceName} derives from {SuperClass.SourceName}, therefore {NativeInterfaceClass.SourceName} can not derive from an another native interface");
								}
							}
							else if (SuperClass.ClassType == UhtClassType.Interface && SuperClass.NativeInterfaceClass != null)
							{
								if (SuperClass.NativeInterfaceClass != NativeInterfaceClass.SuperClass)
								{
									this.LogError($"Interface {SourceName} derives from {SuperClass.SourceName}, therefore {NativeInterfaceClass.SourceName} must derive from {SuperClass.NativeInterfaceClass.SourceName}");
								}
							}
						}

						// Interface with blueprint data should declare explicitly Blueprintable or NotBlueprintable to be clear
						// In the backward compatible case where they declare neither, both of these bools are false
						bool canImplementInBlueprints = CanImplementInBlueprints();
						bool cannotImplementInBlueprints = CannotImplementInBlueprints(canImplementInBlueprints);
						foreach (UhtFunction function in Functions)
						{
							// Verify interfaces with respect to their blueprint accessible functions
							if (function.FunctionFlags.HasAnyFlags(EFunctionFlags.BlueprintEvent) && !function.MetaData.GetBoolean(UhtNames.BlueprintInternalUseOnly))
							{
								// Ensure that blueprint events are only allowed in implementable interfaces. Internal only functions allowed
								if (cannotImplementInBlueprints)
								{
									function.LogError("Interfaces that are not implementable in blueprints cannot have Blueprint Event members.");
								}
								if (!canImplementInBlueprints)
								{
									// We do not currently warn about this case as there are a large number of existing interfaces that do not specify
									// Function.LogWarning(TEXT("Interfaces with Blueprint Events should declare Blueprintable on the interface."));
								}
							}

							if (function.FunctionFlags.HasExactFlags(EFunctionFlags.BlueprintCallable | EFunctionFlags.BlueprintEvent, EFunctionFlags.BlueprintCallable))
							{
								// Ensure that if this interface contains blueprint callable functions that are not blueprint defined, that it must be implemented natively
								if (canImplementInBlueprints)
								{
									function.LogError("Blueprint implementable interfaces cannot contain BlueprintCallable functions that are not "
										+ "BlueprintImplementableEvents. Add NotBlueprintable to the interface if you wish to keep this function.");
								}
								if (!cannotImplementInBlueprints)
								{
									// Lowered this case to a warning instead of error, they will not show up as blueprintable unless they also have events
									function.LogWarning("Interfaces with BlueprintCallable functions but no events should explicitly declare NotBlueprintable on the interface.");
								}
							}
						}
					}
					break;

				case UhtClassType.NativeInterface:
					break;
			}

			return options |= UhtValidationOptions.Shadowing | UhtValidationOptions.Deprecated;
		}

		/// <summary>
		/// Make sure 
		/// </summary>
		private void ValidateVerseFunctions()
		{
			// Skip if this isn't a verse field or Verse types aren't applied
			if (!IsVerseField || !Module.EnableVerseParser)
			{
				return;
			}

			// If we don't have a verse type, then skip. This would have already generated an error
			if (VerseType == null)
			{
				return;
			}

			// Collect the functions 
			UhtResolvableTypes<UhtFunction, UhtVerseFunction> resolvables = CollectVerseFunctionsByName();

			// Loop through the verse functions
			foreach (UhtVerseType verseChild in VerseType.Members)
			{
				if (verseChild is not UhtVerseFunction verseFunction)
				{
					continue;
				}

				if (!verseFunction.IsExported)
				{
					continue;
				}

				UhtResolvedType<UhtFunction> resolved = verseFunction.FindBoundVerseFunction(resolvables);
				UhtFunction? function = resolved.Matches.Count == 1 ? resolved.Matches[0] : null;
				resolvables.AddResolution(function, verseFunction);

				if (function != null)
				{
					function.VerseName = verseFunction.BaseOverriddenFunction.GetDecoratedName(UhtVerseFunctionStringFlags.QualifiedParams);
					verseFunction.BindUEProperties(function);

					// Like VNI, a function that is both <native> and <native_callable> also gets the native_callable wrapper
					if (verseFunction.IsNativeAndNativeCallable)
					{
						function.VerseNativeCallableWrapper = verseFunction.CreateNativeCallableWrapper(this, function);
					}

					// Like VNI (FFunctionInfo::DecoratedVerseName), the function is registered and called with the decorated name of
					// its base overridden Verse function.  The Verse definitions resolve the override, including between overloads,
					// while BaseOverrideFunction is matched by name only.
					function.VerseDecoratedName = verseFunction.GetDecoratedName();
				}
				else if (resolved.Matches.Count == 0)
				{
					using Lock.Scope scope = Session.MessageLock.EnterScope();
					if (resolved.Mismatches.Count > 0)
					{
						foreach ((UhtFunction mismatchFunction, string reason) in resolved.Mismatches)
						{
							mismatchFunction.LogError($"Failed to match with C++ function because {reason}");
						}
					}
					verseFunction.LogError($"Unable to find a match for verse function '{verseFunction.Name}'.  Expected the following code: {verseFunction.GetCppDeclaration()}");
				}
				else
				{
					using Lock.Scope scope = Session.MessageLock.EnterScope();
					foreach (UhtFunction matchedFunction in resolved.Matches)
					{
						matchedFunction.LogError($"Matched with function '{verseFunction.Name}'");
					}
					verseFunction.LogError($"Multiple possibilities looking for a match for '{verseFunction.Name}'.  Expected the following code: {verseFunction.GetCppDeclaration()}");
				}
			}
		}

		internal static void ValidateBlueprintPropertyGetter(UhtProperty property, string functionName, UhtFunction? targetFunction)
		{
			if (targetFunction == null)
			{
				property.LogError($"Blueprint Property getter function '{functionName}' not found");
				return;
			}

			if (targetFunction.ParameterProperties.Length != 0)
			{
				targetFunction.LogError($"Blueprint Property getter function '{targetFunction.SourceName}' must not have parameters.");
			}

			UhtProperty? returnProperty = targetFunction.ReturnProperty;
			if (returnProperty == null || !property.IsSameType(returnProperty))
			{
				targetFunction.LogError($"Blueprint Property getter function '{targetFunction.SourceName}' must have return value of type '{property.TypeText.UserFacingDecl}'.");
			}

			if (targetFunction.FunctionFlags.HasAnyFlags(EFunctionFlags.Event))
			{
				targetFunction.LogError($"Blueprint Property getter function '{targetFunction.SourceName}' cannot be a blueprint event.");
			}

			if (!targetFunction.FunctionFlags.HasAnyFlags(EFunctionFlags.BlueprintPure))
			{
				targetFunction.LogError($"Blueprint Property getter function '{targetFunction.SourceName}' must be pure.");
			}
		}

		internal static void ValidateBlueprintPropertySetter(UhtProperty property, string functionName, UhtFunction? targetFunction)
		{
			if (targetFunction == null)
			{
				property.LogError($"Blueprint Property setter function '{functionName}' not found");
				return;
			}

			if (targetFunction.ReturnProperty != null)
			{
				targetFunction.LogError($"Blueprint Property setter function '{targetFunction.SourceName}' must not have a return value.");
			}

			if (targetFunction.ParameterProperties.Length != 1 || !property.IsSameType((UhtProperty)targetFunction.ParameterProperties.Span[0]))
			{
				targetFunction.LogError($"Blueprint Property setter function '{targetFunction.SourceName}' must have exactly one parameter of type '{property.TypeText.UserFacingDecl}'.");
			}

			if (targetFunction.FunctionFlags.HasAnyFlags(EFunctionFlags.Event))
			{
				targetFunction.LogError($"Blueprint Property setter function '{targetFunction.SourceName}' cannot be a blueprint event.");
			}

			if (!targetFunction.FunctionFlags.HasAnyFlags(EFunctionFlags.BlueprintCallable))
			{
				targetFunction.LogError($"Blueprint Property setter function '{targetFunction.SourceName}' must be a blueprint callable.");
			}

			if (targetFunction.FunctionFlags.HasAnyFlags(EFunctionFlags.BlueprintPure))
			{
				targetFunction.LogError($"Blueprint Property setter function '{targetFunction.SourceName}' must not be pure.");
			}
		}

		internal static void ValidateRepNotifyCallback(UhtProperty property, string functionName, UhtFunction? targetFunction)
		{
			if (targetFunction == null)
			{
				property.LogError($"Replication notification function '{functionName}' not found");
				return;
			}

			if (targetFunction.ReturnProperty != null)
			{
				targetFunction.LogError($"Replication notification function '{targetFunction.SourceName}' must not have a return value.");
			}

			bool isArrayProperty = property.IsStaticArray || property is UhtArrayProperty;
			int maxParms = isArrayProperty ? 2 : 1;
			ReadOnlyMemory<UhtProperty> parameters = targetFunction.ParameterProperties;

			if (parameters.Length > maxParms)
			{
				targetFunction.LogError($"Replication notification function '{targetFunction.SourceName}' has too many parameters.");
			}

			if (parameters.Length >= 1)
			{
				UhtProperty parm = parameters.Span[0];
				// First parameter is always the old value:
				if (!property.IsSameType(parm))
				{
					targetFunction.LogError($"Replication notification function '{targetFunction.SourceName}' first (optional) parameter must be of type '{property.TypeText.UserFacingDecl}'.");
				}
			}

			if (parameters.Length >= 2)
			{
				UhtProperty parm = parameters.Span[1];
				// First parameter is always the old value:
				bool isValid = false;
				if (parm is UhtArrayProperty arrayProperty)
				{
					isValid = arrayProperty.ValueProperty is UhtByteProperty && parm.PropertyFlags.HasAllFlags(EPropertyFlags.ConstParm | EPropertyFlags.ReferenceParm);
				}
				if (!isValid)
				{
					targetFunction.LogError($"Replication notification function '{targetFunction.SourceName}' second (optional) parameter must be of type 'const TArray<uint8>&'.");
				}
			}
		}

		/// <summary>
		/// The runtime adds the properties and functions of partials to their owner class, so their names must be unique across the class
		/// hierarchy and all of its partials. The shadowing checks already cover the members of the classes themselves.
		/// </summary>
		private void ValidatePartialMemberNames()
		{
			bool superHasPartials = SuperClass != null && SuperClass.ClassFlags.HasAnyFlags(EClassFlags.Partial);
			if (superHasPartials)
			{
				foreach (UhtType member in GetPartialMemberNameCandidates(this))
				{
					if (FindSuperPartialMember(member.EngineName) is UhtType existing)
					{
						LogPartialMemberNameClash(member, existing);
					}
				}
			}

			IReadOnlyList<UhtPartial> partials = GetPartials();
			for (int index = 0; index < partials.Count; ++index)
			{
				foreach (UhtType member in GetPartialMemberNameCandidates(partials[index]))
				{
					UhtType? existing = FindEngineType(UhtFindOptions.PropertyOrFunction | UhtFindOptions.SelfAndParentsOnly, member.EngineName);

					// Only check against the partials before this one, so a clash between two partials of the class is reported once
					for (int otherIndex = 0; existing == null && otherIndex < index; ++otherIndex)
					{
						existing = partials[otherIndex].FindEngineType(UhtFindOptions.PropertyOrFunction | UhtFindOptions.SelfOnly, member.EngineName);
					}
					if (existing == null && superHasPartials)
					{
						existing = FindSuperPartialMember(member.EngineName);
					}
					if (existing != null)
					{
						LogPartialMemberNameClash(member, existing);
					}
				}
			}
		}

		private static IEnumerable<UhtType> GetPartialMemberNameCandidates(UhtStruct structObj)
		{
			return structObj.Properties.Cast<UhtType>().Concat(structObj.Functions);
		}

		private UhtType? FindSuperPartialMember(string name)
		{
			// The partial flag is inherited, so a class without it has no partials in its hierarchy
			for (UhtClass? superClass = SuperClass; superClass != null && superClass.ClassFlags.HasAnyFlags(EClassFlags.Partial); superClass = superClass.SuperClass)
			{
				foreach (UhtPartial partial in superClass.GetPartials())
				{
					if (partial.FindEngineType(UhtFindOptions.PropertyOrFunction | UhtFindOptions.SelfOnly, name) is UhtType existing)
					{
						return existing;
					}
				}
			}
			return null;
		}

		private static void LogPartialMemberNameClash(UhtType member, UhtType existing)
		{
			member.LogError($"'{member.SourceName}' in '{member.Outer?.SourceName}' has the same name as '{existing.SourceName}' in '{existing.Outer?.SourceName}'. " +
				"The members of partials are added to their owner class, so their names must be unique across the class hierarchy and its partials");
		}

		void ValidateProperties()
		{
			foreach (UhtProperty property in Properties)
			{
				if (property.PropertyFlags.HasAnyFlags(EPropertyFlags.RepNotify))
				{
					string name = property.RepNotifyName ?? String.Empty;
					ValidateRepNotifyCallback(property, name, (UhtFunction?)FindEngineType(UhtFindOptions.Function, name.ToString()));
				}

				if (property.PropertyFlags.HasAnyFlags(EPropertyFlags.BlueprintVisible))
				{
					if (property.MetaData.TryGetValue(UhtNames.BlueprintGetter, out string? getter) && getter.Length > 0)
					{
						ValidateBlueprintPropertyGetter(property, getter, (UhtFunction?)FindEngineType(UhtFindOptions.Function, getter));
					}

					if (!property.PropertyFlags.HasAnyFlags(EPropertyFlags.BlueprintReadOnly))
					{
						if (property.MetaData.TryGetValue(UhtNames.BlueprintSetter, out string? setter) && setter.Length > 0)
						{
							ValidateBlueprintPropertySetter(property, setter, (UhtFunction?)FindEngineType(UhtFindOptions.Function, setter));
						}
					}

					if (!property.PropertyFlags.HasAnyFlags(EPropertyFlags.BlueprintAssignable | EPropertyFlags.BlueprintCallable) && property is not UhtMulticastDelegateProperty)
					{
						if (property.IsStaticArray)
						{
							property.LogError($"Static array cannot be exposed to blueprint Class: {SourceName} Property: {property.SourceName}");
						}

						if (!property.PropertyCaps.HasAnyFlags(UhtPropertyCaps.IsMemberSupportedByBlueprint))
						{
							property.LogError($"Type '{property.TypeText.UserFacingDecl}' is not supported by blueprint. Class: {SourceName} Property: {property.SourceName}");
						}
					}
				}

				// Validate if we are using editor only data in a class or struct definition
				if (ClassFlags.HasAnyFlags(EClassFlags.Optional))
				{
					if (property.PropertyFlags.HasAnyFlags(EPropertyFlags.EditorOnly))
					{
						property.LogError("Cannot specify an editor only property inside an optional class (adding \"AllowedInOptional\" metadata will not remove this error, as this is a design issue).");
					}
					else if (!property.IsAllowedInOptionalClass(out string? propPath))
					{
						property.LogError($"Do not specify struct property ({propPath}) containing editor only properties inside an optional class. If it's needed, add \"AllowedInOptional\" metadata to the property.");
					}
				}

				ValidateGetterSetterFound(property);
			}
		}

		/// <summary>
		/// Log an error for each getter and setter the property asks for that wasn't found
		/// </summary>
		/// <param name="property">Property to validate</param>
		internal static void ValidateGetterSetterFound(UhtProperty property)
		{
			if (property.PropertyExportFlags.HasExactFlags(UhtPropertyExportFlags.GetterSpecified | UhtPropertyExportFlags.GetterSpecifiedNone | UhtPropertyExportFlags.GetterFound | UhtPropertyExportFlags.GetterSpecifiedAuto, UhtPropertyExportFlags.GetterSpecified))
			{
				using BorrowStringBuilder borrower = new(StringBuilderCache.Small);
				StringBuilder builder = borrower.StringBuilder;
				string expectedName = property.Getter ?? $"Get{property.SourceName}";
				builder.Append($"{property.TypeText.GetterSetterArg}");
				if (property.IsStaticArray)
				{
					builder.Append($"*/[{property.ArrayDimensions}]");
				}
				string expectedType = builder.ToString();
				property.LogError($"Property '{property.SourceName}' expected a getter function '[const] {expectedType} [&] {expectedName}() const', but it was not found");
			}
			if (property.PropertyExportFlags.HasExactFlags(UhtPropertyExportFlags.SetterSpecified | UhtPropertyExportFlags.SetterSpecifiedNone | UhtPropertyExportFlags.SetterFound | UhtPropertyExportFlags.SetterSpecifiedAuto, UhtPropertyExportFlags.SetterSpecified))
			{
				using BorrowStringBuilder borrower = new(StringBuilderCache.Small);
				StringBuilder builder = borrower.StringBuilder;
				string expectedName = property.Setter ?? $"Set{property.SourceName}";
				builder.Append($"{property.TypeText.GetterSetterArg}");
				if (property.IsStaticArray)
				{
					builder.Append($"*/[{property.ArrayDimensions}]");
				}
				string expectedType = builder.ToString();
				property.LogError($"Property '{property.SourceName}' expected a setter function 'void {expectedName}([const] {expectedType} [&] InArg)', but it was not found");
			}
		}

		/// <summary>
		/// Interface with blueprint data should declare explicitly Blueprintable or NotBlueprintable to be clear
		/// In the backward compatible case where they declare neither, both of these bools are false
		/// </summary>
		/// <returns>True if the interface is marked as Blueprintable</returns>
		private bool CanImplementInBlueprints()
		{
			return MetaData.GetBoolean(UhtNames.IsBlueprintBase);
		}

		/// <summary>
		/// Interface with blueprint data should declare explicitly Blueprintable or NotBlueprintable to be clear
		/// In the backward compatible case where they declare neither, both of these bools are false
		/// </summary>
		/// <returns>True if the interface is marked as NotBlueprintable</returns>
		private bool CannotImplementInBlueprints()
		{
			return CannotImplementInBlueprints(CanImplementInBlueprints());
		}

		/// <summary>
		/// Interface with blueprint data should declare explicitly Blueprintable or NotBlueprintable to be clear
		/// In the backward compatible case where they declare neither, both of these bools are false
		/// </summary>
		/// <param name="canImplementInBlueprints">If true, class has already been marked as Blueprintable</param>
		/// <returns>True if the interface is marked as NotBlueprintable</returns>
		private bool CannotImplementInBlueprints(bool canImplementInBlueprints)
		{
			return (!canImplementInBlueprints && MetaData.ContainsKey(UhtNames.IsBlueprintBase))
				|| MetaData.ContainsKey(UhtNames.CannotImplementInterfaceInBlueprint);
		}

		/// <summary>
		/// Collect the list of verse functions by name
		/// </summary>
		UhtResolvableTypes<UhtFunction, UhtVerseFunction> CollectVerseFunctionsByName()
		{
			UhtResolvableTypes<UhtFunction, UhtVerseFunction> resolvables = new();
			foreach (UhtFunction function in Functions)
			{
				if (!function.IsVerseField)
				{
					continue;
				}

				string name = function.SourceName;
				if (!String.IsNullOrEmpty(function.VerseName))
				{
					int paren = function.VerseName.IndexOf('(', StringComparison.Ordinal);
					if (paren < 0)
					{
						name = function.VerseName;
					}
					else if (paren > 0)
					{
						name = function.VerseName[..paren];
					}
				}

				resolvables.AddCppType(name, function);
			}
			return resolvables;
		}
		#endregion

		/// <inheritdoc/>
		public override int AssignAutoGeneratedLineNumbers(int lineNumber)
		{
			PrologLineNumber = lineNumber++;
			lineNumber = base.AssignAutoGeneratedLineNumbers(lineNumber);
			GeneratedBodyLineNumber = lineNumber++;
			if (ClassType == UhtClassType.Interface)
			{
				lineNumber = NativeInterfaceClass.AssignAutoGeneratedLineNumbers(lineNumber);
			}
			return lineNumber;
		}

		/// <inheritdoc/>
		public override void CollectReferences(IUhtReferenceCollector collector)
		{

			// Ignore any intrinsics
			if (ClassFlags.HasAnyFlags(EClassFlags.Intrinsic))
			{
				return;
			}

			// In the original UHT, we don't export IInterface (it wasn't even in the header file)
			if (IsNoExportType && SourceName == "IInterface")
			{
				return;
			}

			base.CollectReferences(collector);

			// For anything excluding native interfaces, add myself as a declaration and a reference
			if (ClassType != UhtClassType.NativeInterface)
			{
				collector.AddDeclaration(this);
				collector.AddObjectReference(this, UhtSingletonType.Registered);
			}

			// Add the super class
			if (SuperClass != null)
			{
				collector.AddDeclaration(SuperClass);
				collector.AddObjectReference(SuperClass, UhtSingletonType.Registered);
			}

			// Add any other base classes
			foreach (UhtStruct baseObj in Bases)
			{
				if (baseObj is UhtClass baseClass)
				{
					collector.AddObjectReference(baseClass, UhtSingletonType.Unregistered);
				}
			}

			// Add any verse interfaces
			foreach (UhtStruct interfaceObj in AllVerseInterfaces)
			{
				collector.AddObjectReference(interfaceObj, UhtSingletonType.Unregistered);
			}

			// Add the package
			collector.AddDeclaration(Package);
			collector.AddObjectReference(Package, UhtSingletonType.Registered);

			// Pointers that are needed for constinit only
			collector.AddObjectReference(Session.UClass, UhtSingletonType.ConstInit);
			collector.AddObjectReference(ClassWithin, UhtSingletonType.ConstInit);
			// Add all parents for constinit initializion of bases array 
			for (UhtClass? super = SuperClass; super is not null; super = super.SuperClass)
			{
				collector.AddObjectReference(super, UhtSingletonType.ConstInit);
			}

			// Collect children references
			foreach (UhtType child in Children)
			{
				child.CollectReferences(collector);
			}

			// Done at the end so any contained delegate functions are added first
			// We also add interfaces in the export type order where the native interface
			// is located.  But we add the interface...
			switch (ClassType)
			{
				case UhtClassType.NativeInterface:
					collector.AddExportType(InterfaceClass);
					break;
				case UhtClassType.Interface:
					break;
				case UhtClassType.Class:
				case UhtClassType.VModule:
					collector.AddExportType(this);
					break;
			}
		}

		/// <inheritdoc/>
		public override void CollectHeaders(UhtHeaders headers, UhtPropertyHeaderMode mode)
		{
			headers.ClassCount++;
			if (IsVerseField)
			{
				headers.HasVerseClass = true;
			}
			if (ClassExportFlags.HasExactFlags(UhtClassExportFlags.HasReplciatedProperties, UhtClassExportFlags.SelfHasReplicatedProperties))
			{
				headers.PushModel = true;
			}
			switch (SerializerArchiveType)
			{
				case UhtSerializerArchiveType.None:
					break;

				case UhtSerializerArchiveType.Archive:
					headers.ArchiveSerializer = true;
					break;

				case UhtSerializerArchiveType.StructuredArchiveRecord:
					headers.StructuredArchiveSerializer = true;
					break;
			}
			if (ClassWithin != Session.UObject)
			{
				headers.ReferencedHeaders.Add(ClassWithin.HeaderFile);
			}
			base.CollectHeaders(headers, mode);
		}

		private bool ImplementsInterface(UhtClass interfaceObj)
		{
			for (UhtClass? superClass = this; superClass != null; superClass = superClass.SuperClass)
			{
				foreach (UhtStruct structObj in superClass.Bases)
				{
					if (structObj.IsChildOf(interfaceObj))
					{
						return true;
					}
				}
			}
			return false;
		}

		private void BindVerseInterfaces()
		{
			if (VerseInterfaceIdentifiers != null)
			{
				foreach (UhtTokenList identifier in VerseInterfaceIdentifiers)
				{
					// We really only case about interfaces, but we can also handle structs
					UhtClass? verseInterface = (UhtClass?)FindSourceType(UhtFindOptions.Class | UhtFindOptions.NoSelf, identifier);
					if (verseInterface != null)
					{
						_verseInterfaces ??= [];
						_verseInterfaces.Add(verseInterface);
					}
					else
					{
						this.LogError($"Verse interface {identifier} not found");
					}
				}
			}
		}

		/// <inheritdoc/>
		protected override void AppendVerseMyScope(StringBuilder builder, UhtVerseNameMode mode, bool isTopLevel)
		{
			if (!ClassExportFlags.HasAnyFlags(UhtClassExportFlags.VerseIsRootModule))
			{
				base.AppendVerseMyScope(builder, mode, isTopLevel);
			}
		}

		/// <inheritdoc/>
		protected override void AppendVerseName(StringBuilder builder, UhtVerseNameMode mode)
		{
			if (!ClassExportFlags.HasAnyFlags(UhtClassExportFlags.VerseIsRootModule))
			{
				base.AppendVerseName(builder, mode);
			}
		}
	}
}
