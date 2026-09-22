// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Text;
using System.Text.Json.Serialization;
using System.Threading;
using EpicGames.Core;
using EpicGames.UHT.Parsers;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Types
{

	/// <summary>
	/// Enumeration for all the different engine types
	/// </summary>
	public enum UhtEngineType
	{

		/// <summary>
		/// Type is a package (UhtPackage)
		/// </summary>
		Package,

		/// <summary>
		/// Type is a class (UhtClass)
		/// </summary>
		Class,

		/// <summary>
		/// Type is an interface (UhtClass)
		/// </summary>
		Interface,

		/// <summary>
		/// Type is a native interface (UhtClass)
		/// </summary>
		NativeInterface,

		/// <summary>
		/// Type is a script struct (UhtScriptStruct)
		/// </summary>
		ScriptStruct,

		/// <summary>
		/// Type is an enumeration (UhtEnum)
		/// </summary>
		Enum,

		/// <summary>
		/// Type is a function (UhtFunction)
		/// </summary>
		Function,

		/// <summary>
		/// Type is a delegate (UhtFunction)
		/// </summary>
		Delegate,

		/// <summary>
		/// Type is a sparse delegate (UhtFunction)
		/// </summary>
		SparseDelegate,

		/// <summary>
		/// Type is a property (UhtProperty)
		/// </summary>
		Property,
	}

	/// <summary>
	/// Collection of extension methods used to query information about the type
	/// </summary>
	public static class UhtEngineTypeExtensions
	{
#pragma warning disable CA1034 // Nested types should not be visible
		extension(UhtEngineType engineType)
#pragma warning restore CA1034 // Nested types should not be visible
		{

			/// <summary>
			/// Get the name of the type where shared distinctions aren't made between different class and function types.
			/// </summary>
			/// <returns>Lowercase name</returns>
			/// <exception cref="UhtIceException">If the requested type isn't supported</exception>
			public string ShortLowercaseText =>
				engineType switch
				{
					UhtEngineType.Package => "package",
					UhtEngineType.Class or UhtEngineType.Interface or UhtEngineType.NativeInterface => "class",
					UhtEngineType.ScriptStruct => "struct",
					UhtEngineType.Enum => "enum",
					UhtEngineType.Function or UhtEngineType.SparseDelegate or UhtEngineType.Delegate => "function",
					UhtEngineType.Property => "property",
					_ => throw new UhtIceException("Invalid engine extended type"),
				};

			/// <summary>
			/// Get the name of the type where shared distinctions aren't made between different class and function types.
			/// </summary>
			/// <returns>Capitalized name</returns>
			/// <exception cref="UhtIceException">If the requested type isn't supported</exception>
			public string ShortCapitalizedText =>
				engineType switch
				{
					UhtEngineType.Package => "Package",
					UhtEngineType.Class or UhtEngineType.Interface or UhtEngineType.NativeInterface => "Class",
					UhtEngineType.ScriptStruct => "Struct",
					UhtEngineType.Enum => "Enum",
					UhtEngineType.Function or UhtEngineType.SparseDelegate or UhtEngineType.Delegate => "Function",
					UhtEngineType.Property => "Property",
					_ => throw new UhtIceException("Invalid engine extended type"),
				};

			/// <summary>
			/// Get the name of the type
			/// </summary>
			/// <returns>Lowercase name</returns>
			/// <exception cref="UhtIceException">If the requested type isn't supported</exception>
			public string LowercaseText =>
				engineType switch
				{
					UhtEngineType.Package => "package",
					UhtEngineType.Class => "class",
					UhtEngineType.Interface => "interface",
					UhtEngineType.NativeInterface => "native interface",
					UhtEngineType.ScriptStruct => "struct",
					UhtEngineType.Enum => "enum",
					UhtEngineType.Function => "function",
					UhtEngineType.Delegate => "delegate",
					UhtEngineType.SparseDelegate => "sparse delegate",
					UhtEngineType.Property => "property",
					_ => throw new UhtIceException("Invalid engine extended type"),
				};

			/// <summary>
			/// Get the name of the type
			/// </summary>
			/// <returns>Capitalized name</returns>
			/// <exception cref="UhtIceException">If the requested type isn't supported</exception>
			public string CapitalizedText =>
				engineType switch
				{
					UhtEngineType.Package => "Package",
					UhtEngineType.Class => "Class",
					UhtEngineType.Interface => "Interface",
					UhtEngineType.NativeInterface => "Native interface",
					UhtEngineType.ScriptStruct => "Struct",
					UhtEngineType.Enum => "Enum",
					UhtEngineType.Function => "Function",
					UhtEngineType.Delegate => "Delegate",
					UhtEngineType.SparseDelegate => "Sparse delegate",
					UhtEngineType.Property => "Property",
					_ => throw new UhtIceException("Invalid engine extended type"),
				};

			/// <summary>
			/// Find options to be used when attempting to find a duplicate engine name within the global symbol table
			/// </summary>
			/// <returns>Find options to be used for search</returns>
			public UhtFindOptions EngineNameGloballyUniqueFindOptions =>
				engineType switch
				{
					UhtEngineType.Class or UhtEngineType.Interface or UhtEngineType.ScriptStruct or UhtEngineType.Enum => UhtFindOptions.Class | UhtFindOptions.ScriptStruct | UhtFindOptions.Enum,
					UhtEngineType.NativeInterface => UhtFindOptions.Class,
					_ => UhtFindOptions.None,
				};

			/// <summary>
			/// Find options to be used when attempting to find a duplicate source name within a local symbol table
			/// </summary>
			/// <returns>Find options to be used for search</returns>
			public UhtFindOptions SourceNameLocallyUniqueFindOptions =>
				engineType switch
				{
					UhtEngineType.Function => UhtFindOptions.Function,
					UhtEngineType.Delegate or UhtEngineType.SparseDelegate => UhtFindOptions.DelegateFunction,
					UhtEngineType.Property => UhtFindOptions.Property,
					_ => UhtFindOptions.None,
				};

			/// <summary>
			/// Find options to be used when attempting to find a duplicate engine name within a local symbol table
			/// </summary>
			/// <returns>Find options to be used for search</returns>
			public UhtFindOptions EngineNameLocallyUniqueFindOptions =>
				engineType switch
				{
					UhtEngineType.Function => UhtFindOptions.Function,
					UhtEngineType.Delegate or UhtEngineType.SparseDelegate => UhtFindOptions.DelegateFunction,
					// NOTE: Engine duplicate checks for properties is done through the shadowing code.
					_ => UhtFindOptions.None,
				};

			/// <summary>
			/// Return true if the type must not be a reserved name.
			/// </summary>
			/// <returns>True if the type must not have a reserved name.</returns>
			public bool MustNotBeReserved =>
				engineType switch
				{
					UhtEngineType.Class or UhtEngineType.Interface or UhtEngineType.NativeInterface or UhtEngineType.ScriptStruct or UhtEngineType.Enum => true,
					_ => false,
				};

			/// <summary>
			/// Return true if the type should be added to the engine symbol table
			/// </summary>
			/// <returns>True if the type should be added to the symbol table</returns>
			public bool HasEngineName => engineType != UhtEngineType.NativeInterface;

			/// <summary>
			/// Convert the engine type to find options
			/// </summary>
			/// <returns>Find options</returns>
			/// <exception cref="UhtIceException">Engine type is invalid</exception>
			public UhtFindOptions ToFindOptions =>
				engineType switch
				{
					UhtEngineType.Package => 0,
					UhtEngineType.Class => UhtFindOptions.Class,
					UhtEngineType.Interface => UhtFindOptions.Class,
					UhtEngineType.NativeInterface => UhtFindOptions.Class,
					UhtEngineType.ScriptStruct => UhtFindOptions.ScriptStruct,
					UhtEngineType.Enum => UhtFindOptions.Enum,
					UhtEngineType.Function => UhtFindOptions.Function,
					UhtEngineType.Delegate => UhtFindOptions.DelegateFunction,
					UhtEngineType.SparseDelegate => UhtFindOptions.DelegateFunction,
					UhtEngineType.Property => UhtFindOptions.Property,
					_ => throw new UhtIceException("Invalid engine extended type"),
				};
		}
	}

	/// <summary>
	/// Options to customize how symbols are found
	/// </summary>
	[Flags]
	public enum UhtFindOptions
	{
		/// <summary>
		/// No find options
		/// </summary>
		None = 0,

		/// <summary>
		/// Search for UhtEnum types
		/// </summary>
		Enum = 1 << 8,

		/// <summary>
		/// Search for UhtScriptStruct types
		/// </summary>
		ScriptStruct = 1 << 9,

		/// <summary>
		/// Search for UhtClass types
		/// </summary>
		Class = 1 << 10,

		/// <summary>
		/// Search for UhtFunction types that are delegate functions
		/// </summary>
		DelegateFunction = 1 << 11,

		/// <summary>
		/// Search for UhtFunction types that are not delegate functions
		/// </summary>
		Function = 1 << 12,

		/// <summary>
		/// Search for UhtProperty types
		/// </summary>
		Property = 1 << 13,

		/// <summary>
		/// Search for any properties or functions
		/// </summary>
		PropertyOrFunction = Property | Function | DelegateFunction,

		/// <summary>
		/// Do not search the super chain
		/// </summary>
		NoParents = 1 << 16,

		/// <summary>
		/// Do not search the outer chain
		/// </summary>
		NoOuter = 1 << 17,

		/// <summary>
		/// Do not search include files
		/// </summary>
		NoIncludes = 1 << 18,

		/// <summary>
		/// Do not do a last resort global namespace search
		/// </summary>
		NoGlobal = 1 << 19,

		/// <summary>
		/// Do not search the children of the starting point
		/// </summary>
		NoSelf = 1 << 20,

		/// <summary>
		/// Search self and the supers only.  No outer, includes, or globals searched.
		/// </summary>
		SelfAndParentsOnly = NoOuter | NoIncludes | NoGlobal,

		/// <summary>
		/// Search only the children of the starting type
		/// </summary>
		SelfOnly = NoParents | SelfAndParentsOnly,

		/// <summary>
		/// Mask of type flags
		/// </summary>
		TypesMask = Enum | ScriptStruct | Class | DelegateFunction | Function | Property,
	}

	/// <summary>
	/// Helper methods for testing flags.  These methods perform better than the generic HasFlag which hits
	/// the GC and stalls.
	/// </summary>
	public static class UhtFindOptionsExtensions
	{

		/// <summary>
		/// Test to see if any of the specified flags are set
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <returns>True if any of the flags are set</returns>
		public static bool HasAnyFlags(this UhtFindOptions inFlags, UhtFindOptions testFlags)
		{
			return (inFlags & testFlags) != 0;
		}

		/// <summary>
		/// Test to see if all of the specified flags are set
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <returns>True if all the flags are set</returns>
		public static bool HasAllFlags(this UhtFindOptions inFlags, UhtFindOptions testFlags)
		{
			return (inFlags & testFlags) == testFlags;
		}

		/// <summary>
		/// Test to see if a specific set of flags have a specific value.
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <param name="matchFlags">Expected value of the tested flags</param>
		/// <returns>True if the given flags have a specific value.</returns>
		public static bool HasExactFlags(this UhtFindOptions inFlags, UhtFindOptions testFlags, UhtFindOptions matchFlags)
		{
			return (inFlags & testFlags) == matchFlags;
		}
	}

	/// <summary>
	/// Options during validation checks
	/// </summary>
	[Flags]
	public enum UhtValidationOptions
	{

		/// <summary>
		/// No validation options
		/// </summary>
		None,

		/// <summary>
		/// Test to see if any referenced types have been deprecated.  This should not
		/// be set when the parent object or property has already been marked as deprecated.
		/// </summary>
		Deprecated = 1 << 0,

		/// <summary>
		/// Test to see if the name of the property conflicts with another property in the super chain
		/// </summary>
		Shadowing = 1 << 1,

		/// <summary>
		/// The property is part of a key in a TMap
		/// </summary>
		IsKey = 1 << 2,

		/// <summary>
		/// The property is part of a value in a TArray, TSet, or TMap
		/// </summary>
		IsValue = 1 << 3,

		/// <summary>
		/// The property is either a key or a value part of a TArray, TSet, or TMap
		/// </summary>
		IsKeyOrValue = IsKey | IsValue,
	}

	/// <summary>
	/// Helper methods for testing flags.  These methods perform better than the generic HasFlag which hits
	/// the GC and stalls.
	/// </summary>
	public static class UhtValidationOptionsExtensions
	{

		/// <summary>
		/// Test to see if any of the specified flags are set
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <returns>True if any of the flags are set</returns>
		public static bool HasAnyFlags(this UhtValidationOptions inFlags, UhtValidationOptions testFlags)
		{
			return (inFlags & testFlags) != 0;
		}

		/// <summary>
		/// Test to see if all of the specified flags are set
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <returns>True if all the flags are set</returns>
		public static bool HasAllFlags(this UhtValidationOptions inFlags, UhtValidationOptions testFlags)
		{
			return (inFlags & testFlags) == testFlags;
		}

		/// <summary>
		/// Test to see if a specific set of flags have a specific value.
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <param name="matchFlags">Expected value of the tested flags</param>
		/// <returns>True if the given flags have a specific value.</returns>
		public static bool HasExactFlags(this UhtValidationOptions inFlags, UhtValidationOptions testFlags, UhtValidationOptions matchFlags)
		{
			return (inFlags & testFlags) == matchFlags;
		}
	}

	/// <summary>
	/// #define scope where the type was defined.  This only includes macros such as WITH_EDITOR, WITH_EDITORONLY_DATA, and WITH_VERSE_VM.
	/// Not all types support the given options.
	/// </summary>
	[Flags]
	[SuppressMessage("Usage", "CA2217:Do not mark enums with FlagsAttribute")]
	public enum UhtDefineScope
	{

		/// <summary>
		/// The scope is invalid.  Used during code generation.
		/// </summary>
		Invalid = -1,

		/// <summary>
		/// Exists outside of a define scope
		/// </summary>
		None = 0,

		/// <summary>
		/// Exists inside of a WITH_EDITORONLY_DATA block
		/// </summary>
		EditorOnlyData = 1 << 0,

		/// <summary>
		/// Exists inside of a WITH_VERSE_VM block
		/// </summary>
		VerseVM = 1 << 1,

		/// <summary>
		/// Exists inside of a WITH_TESTS block
		/// </summary>
		Tests = 1 << 2,

		/// <summary>
		/// Exists inside of a WITH_VERSE_BPVM block
		/// </summary>
		VerseBPVM = 1 << 3,

		/// <summary>
		/// Exists inside of a WITH_EDITOR block
		/// </summary>
		Editor = 1 << 4,

		/// <summary>
		/// Number of unique scope combinations
		/// </summary>
		ScopeCount = 1 << 5,
	}

	/// <summary>
	/// Helper methods for testing flags.  These methods perform better than the generic HasFlag which hits
	/// the GC and stalls.
	/// </summary>
	public static class UhtDefineScopeExtensions
	{

		/// <summary>
		/// Test to see if any of the specified flags are set
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <returns>True if any of the flags are set</returns>
		public static bool HasAnyFlags(this UhtDefineScope inFlags, UhtDefineScope testFlags)
		{
			return (inFlags & testFlags) != 0;
		}

		/// <summary>
		/// Test to see if all of the specified flags are set
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <returns>True if all the flags are set</returns>
		public static bool HasAllFlags(this UhtDefineScope inFlags, UhtDefineScope testFlags)
		{
			return (inFlags & testFlags) == testFlags;
		}

		/// <summary>
		/// Test to see if a specific set of flags have a specific value.
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <param name="matchFlags">Expected value of the tested flags</param>
		/// <returns>True if the given flags have a specific value.</returns>
		public static bool HasExactFlags(this UhtDefineScope inFlags, UhtDefineScope testFlags, UhtDefineScope matchFlags)
		{
			return (inFlags & testFlags) == matchFlags;
		}

		/// <summary>
		/// Return the compiler directive the matches the given scope
		/// </summary>
		/// <param name="defineScope">Scope to return compiler directive</param>
		/// <returns></returns>
		public static UhtCompilerDirective GetCompilerDirective(this UhtDefineScope defineScope)
		{
			switch (defineScope)
			{
				case UhtDefineScope.EditorOnlyData:
					return UhtCompilerDirective.WithEditorOnlyData;
				case UhtDefineScope.Editor:
					return UhtCompilerDirective.WithEditor;
				case UhtDefineScope.VerseVM:
					return UhtCompilerDirective.WithVerseVM;
				case UhtDefineScope.VerseBPVM:
					return UhtCompilerDirective.WithVerseBPVM;
				case UhtDefineScope.Tests:
					return UhtCompilerDirective.WithTests;
				default:
					throw new UhtIceException("A single valid define scope must be passed to GetCompilerDirective()");
			}
		}
	}

	/// <summary>
	/// Access specifier for type
	/// </summary>
	public enum UhtAccessSpecifier
	{

		/// <summary>
		/// No access specifier seen
		/// </summary>
		None,

		/// <summary>
		/// Public type
		/// </summary>
		Public,

		/// <summary>
		/// Private type
		/// </summary>
		Private,

		/// <summary>
		/// Protected type
		/// </summary>
		Protected,
	}

	/// <summary>
	/// Requested resolve phase
	/// </summary>
	public enum UhtResolvePhase : int
	{
		/// <summary>
		/// Initial resolve phase
		/// </summary>
		None,

		/// <summary>
		/// Check for any type that is invalid.  Invalid items will be removed from the children. 
		/// Used to detect things that looked like native interfaces but no interface was found
		/// </summary>
		InvalidCheck,

		/// <summary>
		/// Resolve any super references
		/// </summary>
		Bases,

		/// <summary>
		/// Resolve property types that reference other types
		/// </summary>
		Properties,

		/// <summary>
		/// Final resolve phase for anything that needs fully resolved properties.
		/// </summary>
		Final,
	}

	/// <summary>
	/// Extension methods of UhtResolvePhase
	/// </summary>
	public static class UhtResolvePhaseExtensions
	{

		/// <summary>
		/// Returns true if the phase should execute multi-threaded.
		/// </summary>
		/// <param name="resolvePhase">Phase to be tested</param>
		/// <returns>True if the phase should execute multi-threaded</returns>
		public static bool IsMultiThreadedResolvePhase(this UhtResolvePhase resolvePhase)
		{
			// Final is also safe to run multi-threaded: no Final resolver writes state on a type
			// outside its own header, and the reentrancy-aware guard in UhtType.Resolve handles
			// the cyclic on-demand referenced-type resolves (struct/container/delegate properties)
			// that used to require the phase to be single-threaded.
			return true;
		}
	}

	/// <summary>
	/// Flags for required documentation
	/// </summary>
	public class UhtDocumentationPolicy
	{
		/// <summary>
		/// A tool tip must be defined
		/// </summary>
		public bool ClassOrStructCommentRequired { get; set; }

		/// <summary>
		/// Functions must have a tool tip
		/// </summary>
		public bool FunctionToolTipsRequired { get; set; }

		/// <summary>
		/// Property members must have a tool tip
		/// </summary>
		public bool MemberToolTipsRequired { get; set; }

		/// <summary>
		/// Function parameters must have a tool tip
		/// </summary>
		public bool ParameterToolTipsRequired { get; set; }

		/// <summary>
		/// Float properties must have a range specified
		/// </summary>
		public bool FloatRangesRequired { get; set; }

		/// <summary>
		/// Write the structure contents
		/// </summary>
		/// <param name="writer">Destination writer</param>
		public void Write(IMemoryWriter writer)
		{
			writer.WriteBoolean(ClassOrStructCommentRequired);
			writer.WriteBoolean(FunctionToolTipsRequired);
			writer.WriteBoolean(MemberToolTipsRequired);
			writer.WriteBoolean(ParameterToolTipsRequired);
			writer.WriteBoolean(FloatRangesRequired);
		}
	};

	/// <summary>
	/// Controls how extra header references are collected from properties.
	/// 
	/// NOTE: The modes seem to be very incomplete...
	/// </summary>
	[Flags]
	public enum UhtPropertyHeaderMode
	{

		/// <summary>
		/// No special handling
		/// </summary>
		None = 0,

		/// <summary>
		/// Add any references to structures in struct properties
		/// </summary>
		StructPropertyRererences = 1 << 0,

		/// <summary>
		/// Add any references to classes in class properties as a function argument or return
		/// </summary>
		ClassPropertyClassReferences = 1 << 1,

		/// <summary>
		/// Add any references to classes in object properties which require GC as a function argument
		/// </summary>
		ObjectPropertyClassGCArgReferences = 1 << 2,
	}

	/// <summary>
	/// Helper methods for testing flags.  These methods perform better than the generic HasFlag which hits
	/// the GC and stalls.
	/// </summary>
	public static class UhtPropertyHeaderModeExtensions
	{

		/// <summary>
		/// Test to see if any of the specified flags are set
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <returns>True if any of the flags are set</returns>
		public static bool HasAnyFlags(this UhtPropertyHeaderMode inFlags, UhtPropertyHeaderMode testFlags)
		{
			return (inFlags & testFlags) != 0;
		}

		/// <summary>
		/// Test to see if all of the specified flags are set
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <returns>True if all the flags are set</returns>
		public static bool HasAllFlags(this UhtPropertyHeaderMode inFlags, UhtPropertyHeaderMode testFlags)
		{
			return (inFlags & testFlags) == testFlags;
		}

		/// <summary>
		/// Test to see if a specific set of flags have a specific value.
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <param name="matchFlags">Expected value of the tested flags</param>
		/// <returns>True if the given flags have a specific value.</returns>
		public static bool HasExactFlags(this UhtPropertyHeaderMode inFlags, UhtPropertyHeaderMode testFlags, UhtPropertyHeaderMode matchFlags)
		{
			return (inFlags & testFlags) == matchFlags;
		}
	}

	/// <summary>
	/// Base type for all UHT types.
	/// These mostly map to UnrealEngine types.
	/// </summary>
	[DebuggerDisplay("SourceName = {SourceName}")]
	public abstract class UhtType : IUhtMessageSite, IUhtMessageLineNumber
	{
		/// <summary>
		/// Empty list of type used when children are requested but no children have been added.
		/// </summary>
		private static readonly List<UhtType> s_emptyTypeList = [];

		/// <summary>
		/// All UHT runs are associated with a given session.  The session holds all the global information for a run.
		/// </summary>
		[JsonIgnore]
		public UhtSession Session => Module.Session;

		/// <summary>
		/// UHT module of the package (1 to 1 relationship)
		/// </summary>
		[JsonIgnore]
		public UhtModule Module { get; }

		/// <summary>
		/// Test to see if this type is associated with a header file. 
		/// </summary>
		public bool HasHeaderFile => _headerFile != null;

		/// <summary>
		/// The header file containing the type
		/// </summary>
		[JsonIgnore]
		public UhtHeaderFile HeaderFile => _headerFile ?? throw new UhtIceException("Attempt to fetch the header file for a type that isn't associated with a header");

		/// <summary>
		/// Every type in a session is assigned a unique, non-zero id.
		/// </summary>
		[JsonIgnore]
		public int TypeIndex { get; }

		/// <summary>
		/// The outer object containing this type.  For example, the header file would be the outer for a class defined in the global scope.
		/// </summary>
		[JsonIgnore]
		public UhtType? Outer { get; set; } = null;

		/// <summary>
		/// The owning package of the type
		/// </summary>
		[JsonIgnore]
		public virtual UhtPackage Package
		{
			get
			{
				UhtType type = this;
				while (type.Outer != null)
				{
					type = type.Outer;
				}
				return (UhtPackage)type;
			}
		}

		/// <summary>
		/// The name of the type as it appears in the source file
		/// </summary>
		public string SourceName { get; set; }

		/// <summary>
		/// The name of the type as used by the engines type system.  If not set, will default to the source name
		/// </summary>
		public string EngineName { get => _engineName ?? SourceName; set => _engineName = value; }

		/// <summary>
		/// Simple enumeration that can be used to detect the different types of objects
		/// </summary>
		[JsonIgnore]
		public abstract UhtEngineType EngineType { get; }

		/// <summary>
		/// The name of the engine's class for this type i.e. Class, Function
		/// </summary>
		public abstract string EngineClassName { get; }

		/// <summary>
		/// The name of the engine's class for this type for linking with registration functions. 
		/// i.e. EngineClassName may be VerseStruct, but EngineLinkClassName may be ScriptStruct
		/// </summary>
		public virtual string EngineLinkClassName => EngineClassName;

		/// <summary>
		/// Return the runtime type of this object in the engine after parsing, when the Session
		/// has references to such types available.
		/// </summary>
		[JsonIgnore]
		public abstract UhtClass? EngineClass { get; }

		/// <summary>
		/// Return true if the type has been deprecated
		/// </summary>
		[JsonIgnore]
		public virtual bool Deprecated => false;

		/// <summary>
		/// The line number of where the definition began
		/// </summary>
		public int LineNumber { get; set; }

		/// <summary>
		/// #define scope where the type was defined. None means defined regardless of preprocessor definitions.
		/// </summary>
		[JsonConverter(typeof(JsonStringEnumConverter))]
		public UhtDefineScope DefineScope { get; set; } = UhtDefineScope.None;

		/// <summary>
		/// Return a combination of the engine type name followed by the path name of the type
		/// </summary>
		[JsonIgnore]
		public virtual string FullName
		{
			get
			{
				StringBuilder builder = new();
				AppendFullName(builder);
				return builder.ToString();
			}
		}

		/// <summary>
		/// Return the path name of the type which includes all parent outer objects excluding the header file
		/// </summary>
		[JsonIgnore]
		public string PathName
		{
			get
			{
				StringBuilder builder = new();
				AppendPathName(builder, null);
				return builder.ToString();
			}
		}

		/// <summary>
		/// Return the name of the documentation policy to be used
		/// </summary>
		[JsonIgnore]
		public string DocumentationPolicyName => MetaData.GetValueOrDefaultHierarchical(UhtNames.DocumentationPolicy);

		/// <summary>
		/// Return the specifier validation table to be used to validate the meta data on this type
		/// </summary>
		[JsonIgnore]
		protected virtual UhtSpecifierValidatorTable? SpecifierValidatorTable => null;

		/// <summary>
		/// Meta data associated with the type
		/// </summary>
		[JsonConverter(typeof(UhtMetaDataConverter))]
		public UhtMetaData MetaData { get; set; }

		/// <summary>
		/// Children types of this type
		/// </summary>
		[JsonConverter(typeof(UhtNullableTypeListJsonConverter<UhtType>))]
		public IReadOnlyList<UhtType> Children => _children ?? s_emptyTypeList;

		/// <summary>
		/// Helper to string method
		/// </summary>
		/// <returns></returns>
		public override string ToString() { return SourceName; }

		private string? _engineName = null;
		private List<UhtType>? _children = null;
		private readonly UhtHeaderFile? _headerFile = null;
		private int _resolveState = (int)UhtResolvePhase.None * 2;

		/// <summary>
		/// Managed thread id of the thread currently resolving this type, or 0.  Lets a reentrant
		/// Resolve call on the resolving thread (a cycle in referenced types) return instead of
		/// spin-waiting on itself.  Set after winning the resolve CAS, cleared before the resolve
		/// completion is published.
		/// </summary>
		private int _resolvingThreadId;

		#region IUHTMessageSite implementation
		/// <inheritdoc/>
		[JsonIgnore]
		public virtual IUhtMessageSession MessageSession => HeaderFile.MessageSession;

		/// <inheritdoc/>
		[JsonIgnore]
		public virtual IUhtMessageSource? MessageSource => HeaderFile.MessageSource;

		/// <inheritdoc/>
		[JsonIgnore]
		public IUhtMessageLineNumber? MessageLineNumber => this;
		#endregion

		#region IUHTMessageListNumber implementation
		int IUhtMessageLineNumber.MessageLineNumber => LineNumber;
		#endregion

		/// <summary>
		/// Construct the base type information.  This constructor is used exclusively by UhtPackage which is at 
		/// the root of all type hierarchies.
		/// </summary>
		/// <param name="module>"></param>
		protected UhtType(UhtModule module)
		{
			Module = module;
			Outer = null;
			SourceName = String.Empty;
			LineNumber = 1;
			TypeIndex = Session.GetNextTypeIndex();
			MetaData = new UhtMetaData(this, Session.Config);
		}

		/// <summary>
		/// Construct instance of the type given a parent type.
		/// </summary>
		/// <param name="headerFile">Header file being parsed</param>
		/// <param name="outer">The outer type of the type being constructed.  For example, a class defined in a given header will have the header as the outer.</param>
		/// <param name="lineNumber">The line number in the source file where the type was defined.</param>
		/// <param name="metaData">Optional meta data to be associated with the type.</param>
		protected UhtType(UhtHeaderFile headerFile, UhtType outer, int lineNumber, UhtMetaData? metaData = null)
		{
			_headerFile = headerFile;
			Module = _headerFile.Module;
			Outer = outer;
			SourceName = String.Empty;
			LineNumber = lineNumber;
			TypeIndex = Session.GetNextTypeIndex();
			MetaData = metaData ?? new UhtMetaData(this, Session.Config);
			MetaData.MessageSite = this; // Make sure the site is correct
			MetaData.Config = Session.Config;
		}

		/// <summary>
		/// Create a clone of the type with a new outer
		/// </summary>
		/// <param name="source">Type being cloned</param>
		/// <param name="outer">New outer</param>
		protected UhtType(UhtType source, UhtType outer)
		{
			_headerFile = source.HeaderFile;
			Module = _headerFile.Module;
			Outer = outer;
			TypeIndex = Session.GetNextTypeIndex();
			MetaData = new UhtMetaData(this, Session.Config);
			MetaData.LineNumber = source.MetaData.LineNumber;

			LineNumber = source.LineNumber;
			MetaData.Add(source.MetaData);
			SourceName = source.SourceName;
			_engineName = source._engineName;
			DefineScope = source.DefineScope;
		}

		/// <summary>
		/// Construct a type from the cache
		/// 
		/// NOTE: This method is usually generated by a source code generator
		/// </summary>
		/// <param name="reader">Reader</param>
		/// <param name="outer">Outer type</param>
		protected UhtType(UhtInputCacheReader reader, UhtType outer)
		{
			reader.AddType(this);
			_headerFile = reader.Header;
			Module = _headerFile.Module;
			Outer = outer;
			TypeIndex = Session.GetNextTypeIndex();
			MetaData = new UhtMetaData(this, Session.Config);

			LineNumber = reader.ReadInt32();
			MetaData.Read(reader);
			SourceName = reader.ReadString();
			_engineName = reader.ReadOptionalString();
			DefineScope = (UhtDefineScope)reader.ReadUInt64();
		}

		/// <summary>
		/// Create a clone of the given type
		/// </summary>
		/// <param name="outer">New outer for the type</param>
		/// <returns>Instance of the type</returns>
		/// <exception cref="UhtIceException"></exception>
		public abstract UhtType Clone(UhtType outer);

		/// <summary>
		/// Write the type to the archive writer.
		/// 
		/// NOTE: This method is usually generated by a source code generator
		/// </summary>
		/// <param name="writer">Destination cache writer</param>
		public virtual void Write(UhtInputCacheWriter writer)
		{
			writer.WriteInt32(LineNumber);
			MetaData.Write(writer);
			writer.WriteString(SourceName);
			writer.WriteOptionalString(_engineName);
			writer.WriteUInt64((ulong)DefineScope);
		}

		/// <summary>
		/// Add a type as a child
		/// </summary>
		/// <param name="child">The child to be added.</param>
		public virtual void AddChild(UhtType child)
		{
			AddChildDirectly(child);
		}

		/// <summary>
		/// Non-virtual method that always adds the child directly to the child list
		/// </summary>
		/// <param name="child">Child to be added</param>
		public void AddChildDirectly(UhtType child)
		{
			_children ??= [];
			_children.Add(child);
		}

		/// <summary>
		/// Remove the child at the given index
		/// </summary>
		/// <param name="index"></param>
		public virtual void RemoveChildAt(int index)
		{
			_children?.RemoveAt(index);
		}

		/// <summary>
		/// Clear all children from the type
		/// </summary>
		public virtual void ClearChildren()
		{
			_children = null;
		}

		#region Type resolution

		/// <summary>
		/// Resolve the type.  To customize behavior, override ResolveSuper, ResolveSelf, or ResolveChildren.
		/// </summary>
		/// <param name="phase">Resolution phase</param>
		/// <returns>False if the type fails any invalid checks during InvalidPhase check.</returns>
		public bool Resolve(UhtResolvePhase phase)
		{
			int initState = (int)phase << 1;
			int currentState = Interlocked.Add(ref _resolveState, 0);

			// If we are already passed the init phase for this state, then we are good
			if (currentState > initState)
			{
				return true;
			}

			// Attempt to make myself the resolve thread for this type.  If we aren't the ones
			// to get the init state, then we have to wait until the thread that did completes
			currentState = Interlocked.CompareExchange(ref _resolveState, initState, currentState);
			if (currentState > initState)
			{
				return true;
			}
			else if (currentState == initState)
			{
				// If this thread is the one performing the resolve, this is a reentrant call caused
				// by a cycle in on-demand referenced-type resolves (e.g. mutually referencing
				// structs).  Waiting would deadlock on ourselves; the outer call finishes the work.
				if (_resolvingThreadId == Environment.CurrentManagedThreadId)
				{
					return true;
				}
				do
				{
					Thread.Yield();
					currentState = Interlocked.Add(ref _resolveState, 0);
				} while (currentState == initState);
				return true;
			}
			else
			{
				_resolvingThreadId = Environment.CurrentManagedThreadId;
				bool result = true;
				try
				{
					ResolveSuper(phase);
					result = ResolveSelf(phase);
					ResolveChildren(phase);
				}
				finally
				{
					// Clear before publishing completion so a waiter can never observe a stale id
					// equal to its own thread while the state still reads as in-progress
					_resolvingThreadId = 0;
					Interlocked.Increment(ref _resolveState);
				}
				return result;
			}
		}

		/// <summary>
		/// Resolve any super types
		/// </summary>
		/// <param name="phase">Resolution phase</param>
		protected virtual void ResolveSuper(UhtResolvePhase phase)
		{
		}

		/// <summary>
		/// Resolve self
		/// </summary>
		/// <param name="phase">Resolution phase</param>
		/// <returns>False if the type fails any invalid checks during InvalidPhase check.</returns>
		protected virtual bool ResolveSelf(UhtResolvePhase phase)
		{
			return true;
		}

		/// <summary>
		/// Resolve children
		/// </summary>
		/// <param name="phase">Resolution phase</param>
		protected virtual void ResolveChildren(UhtResolvePhase phase)
		{
			if (_children != null)
			{
				ResolveChildren(_children, phase);
			}
		}

		/// <summary>
		/// Helper method to resolve a list of types
		/// </summary>
		/// <param name="children">Children to resolve</param>
		/// <param name="phase">Phase of the resolve</param>
		public static void ResolveChildren(List<UhtType> children, UhtResolvePhase phase)
		{
			foreach (UhtType child in children)
			{
				child.Resolve(phase);
			}
		}

		/// <summary>
		/// Resolve all the super and base structures and classes
		/// </summary>
		public virtual void BindSuperAndBases()
		{
			if (_children != null)
			{
				foreach (UhtType child in _children)
				{
					child.BindSuperAndBases();
				}
			}
		}

		/// <summary>
		/// Anonymous types will be created relative to the header file.  As part of symbol table generation,
		/// all the duplicates in a given package (but in different headers) will be eliminated.  This method
		/// is called to update references to a duplicate type to the single remaining type.
		/// </summary>
		/// <param name="anonymousType">Unique anonymous type instance</param>
		public virtual void UpdateAnonymousType(UhtType anonymousType)
		{
			this.LogError($"Attempt to update a anonymous type for ${EngineClassName} which doesn't use anonymous types");
		}

		/// <summary>
		/// Resolve any children that couldn't be resolved during the parsing phase.
		/// </summary>
		/// <param name="properties">Collection of optional properties to update</param>
		/// <param name="options">Parsing options</param>
		protected void ResolveProperties(List<UhtProperty>? properties, UhtPropertyParseOptions options)
		{
			UhtPropertyOptions propertyOptions = UhtPropertyOptions.None;
			if (options.HasAnyFlags(UhtPropertyParseOptions.NoAutoConst))
			{
				propertyOptions |= UhtPropertyOptions.NoAutoConst;
			}

			using UhtRentedInstance<UhtPropertySettings> rentedSettings = UhtPropertySettings.Rent();
			UhtPropertySettings propertySettings = rentedSettings.Instance;

			properties?.Clear();
			for (int index = 0; index < Children.Count; ++index)
			{
				if (Children[index] is UhtProperty property)
				{
					if (Children[index] is UhtPreResolveProperty preResolveProperty)
					{
						propertySettings.Reset(preResolveProperty, propertyOptions);
						UhtProperty? resolved = UhtPropertyParser.ResolveProperty(UhtPropertyResolvePhase.Resolving, propertySettings);
						if (resolved != null)
						{
							if (resolved != preResolveProperty)
							{
								ReplaceTypeInSymbolTable(preResolveProperty, resolved);
								property = resolved;
							}
							_children![index] = resolved;
						}
					}
					properties?.Add(property);
				}
			}
		}
		#endregion

		#region FindType support
		/// <summary>
		/// For UhtStructs, populate the local symbol table with properties and functions so we don't pollute the symbol table
		/// </summary>
		/// <param name="globalSymbolTable">The global symbol table used to get symbol indices</param>
		/// <param name="parts">Which symbol table families to populate; the two population consumers each pass their own part</param>
		public virtual void PopulateLocalSymbolTable(UhtGlobalSymbolTable globalSymbolTable, UhtSymbolTableParts parts = UhtSymbolTableParts.All)
		{
			foreach (UhtType type in Children)
			{
				type.PopulateLocalSymbolTable(globalSymbolTable, parts);
			}
		}

		/// <summary>
		/// Search the local symbol table, properties and functions, and try to match the given name
		/// </summary>
		/// <param name="typeTableType">Which of the two type tables to search</param>
		/// <param name="options">Find options</param>
		/// <param name="symbolIndex">Index of the symbol (relative to Engine/Source name)</param>
		/// <returns>Collection of found symbols</returns>
		public virtual UhtValueFastList<UhtType> FindLocalType(UhtTypeTableType typeTableType, UhtFindOptions options, int symbolIndex)
		{
			return new();
		}

		/// <summary>
		/// Given an existing and a new instance, replace the given type in the symbol table.
		/// This is used by the property resolution system to replace properties created during
		/// the parsing phase that couldn't be resoled until after all headers are parsed.
		/// </summary>
		/// <param name="oldType"></param>
		/// <param name="newType"></param>
		public virtual void ReplaceTypeInSymbolTable(UhtType oldType, UhtType newType)
		{
			Session.ReplaceTypeInSymbolTable(oldType, newType);
		}

		/// <summary>
		/// Find the given type in the type hierarchy
		/// </summary>
		/// <param name="options">Options controlling what is searched</param>
		/// <param name="name">Name of the type.</param>
		/// <param name="messageSite">If supplied, then a error message will be generated if the type can not be found</param>
		/// <param name="lineNumber">Source code line number requesting the lookup.</param>
		/// <returns>The located type of null if not found</returns>
		public UhtType? FindEngineType(UhtFindOptions options, string name, IUhtMessageSite? messageSite = null, int lineNumber = -1)
		{
			return Session.FindEngineType(this, options, name, messageSite, lineNumber);
		}

		/// <summary>
		/// Find the given type in the type hierarchy
		/// </summary>
		/// <param name="options">Options controlling what is searched</param>
		/// <param name="identifiers">Enumeration of identifiers.</param>
		/// <param name="messageSite">If supplied, then a error message will be generated if the type can not be found</param>
		/// <param name="lineNumber">Source code line number requesting the lookup.</param>
		/// <returns>The located type of null if not found</returns>
		public UhtType? FindSourceType(UhtFindOptions options, UhtTokenList identifiers, IUhtMessageSite? messageSite = null, int lineNumber = -1)
		{
			UhtNamespace? namespaceObj = this is UhtField fieldObj ? fieldObj.Namespace : null;
			return Session.FindSourceType(namespaceObj, this, options, identifiers, messageSite, lineNumber);
		}
		#endregion

		#region Validation support
		/// <summary>
		/// Validate the type settings
		/// </summary>
		/// <param name="options">Validation options</param>
		/// <returns>Updated validation options.  This will be used to validate the children.</returns>
		protected virtual UhtValidationOptions Validate(UhtValidationOptions options)
		{
			ValidateMetaData();
			ValidateDocumentationPolicy();
			return options;
		}

		private void ValidateMetaData()
		{
			UhtSpecifierValidatorTable? table = SpecifierValidatorTable;
			if (table != null)
			{
				foreach (KeyValuePair<UhtMetaDataKey, string> kvp in MetaData.Dictionary)
				{
					if (table.TryGetValue(kvp.Key.Name, out UhtSpecifierValidator? specifier))
					{
						specifier.Delegate(this, MetaData, kvp.Key, kvp.Value);
					}
				}
			}
		}

		private void ValidateDocumentationPolicy()
		{
			if (Session.Config == null)
			{
				return;
			}

			// deprecated structs don't require the documentation policy.
			string deprecatedValue = MetaData.GetValueOrDefaultHierarchical(UhtNames.Deprecated);
			if (!String.IsNullOrEmpty(deprecatedValue))
			{
				return;
			}

			string policyName = DocumentationPolicyName;
			if (String.IsNullOrEmpty(policyName))
			{
				policyName = Session.Config.DefaultDocumentationPolicy;
			}

			if (String.IsNullOrEmpty(policyName))
			{
				return;
			}
			else if (Session.Config.DocumentationPolicies.TryGetValue(policyName, out UhtDocumentationPolicy? policy))
			{
				ValidateDocumentationPolicy(policy);
			}
			else
			{
				this.LogError(MetaData.LineNumber, $"Documentation policy '{policyName}' is not known");
			}
		}

		/// <summary>
		/// Validate the documentation policy
		/// </summary>
		/// <param name="policy">The expected documentation policy</param>
		protected virtual void ValidateDocumentationPolicy(UhtDocumentationPolicy policy)
		{
		}

		/// <summary>
		/// Validate the given type.  Validates itself and the children
		/// </summary>
		/// <param name="type">Type to validate</param>
		/// <param name="options">Validation options</param>
		public static void ValidateType(UhtType type, UhtValidationOptions options)
		{
			// Invoke the new method
			options = type.Validate(options);

			// Invoke validate on the children
			foreach (UhtType child in type.Children)
			{
				ValidateType(child, options);
			}
		}
		#endregion

		#region Name and user facing text support
		/// <summary>
		/// Return the path name of the type which includes the outers
		/// </summary>
		/// <param name="builder">Destination builder</param>
		/// <param name="stopOuter">Type to stop at when generating the path</param>
		public virtual void AppendPathName(StringBuilder builder, UhtType? stopOuter = null)
		{
			AppendPathNameInternal(builder, stopOuter);
			if (builder.Length == 0)
			{
				builder.Append("None");
			}
		}

		private void AppendPathNameInternal(StringBuilder builder, UhtType? stopOuter = null)
		{
			if (this != stopOuter)
			{
				UhtType? outer = Outer;
				if (outer != null && outer != stopOuter)
				{
					outer.AppendPathName(builder, stopOuter);

					// SubObjectDelimiter is used to indicate that this object's outer is not a UPackage
					if (outer is not UhtPackage && outer.Outer is UhtPackage)
					{
						builder.Append(UhtFCString.SubObjectDelimiter);
					}

					// SubObjectDelimiter is also used to bridge between the object:properties in the path
					else if (outer is not UhtProperty && this is UhtProperty)
					{
						builder.Append(UhtFCString.SubObjectDelimiter);
					}
					else
					{
						builder.Append('.');
					}
				}
				builder.Append(EngineName);
			}
		}

		/// <summary>
		/// Get the full type name which is the engine class name followed by the path name
		/// </summary>
		/// <param name="builder">Destination builder</param>
		public virtual void AppendFullName(StringBuilder builder)
		{
			builder.Append(EngineClassName);
			builder.Append(' ');
			AppendPathName(builder);
		}

		/// <summary>
		/// Finds the localized display name or native display name as a fallback.
		/// </summary>
		/// <returns>The display name for this object.</returns>
		public string GetDisplayNameText()
		{
			if (MetaData.TryGetValue(UhtNames.DisplayName, out string? nativeDisplayName))
			{
				return nativeDisplayName;
			}

			// In the engine, this is a call to NameToDisplayString.  UHT doesn't store these values
			// so it is just important that they be reasonably unique.  This allows us to not have to 
			// support changes to NameToDisplayString in the engine
			return SourceName;
		}

		/// <summary>
		/// Finds the localized tooltip or native tooltip as a fallback.
		/// </summary>
		/// <param name="shortToolTip">Look for a shorter version of the tooltip (falls back to the long tooltip if none was specified)</param>
		/// <returns>The tooltip for this object.</returns>
		public virtual string GetToolTipText(bool shortToolTip = false)
		{
			string nativeToolTip = String.Empty;
			if (shortToolTip)
			{
				nativeToolTip = MetaData.GetValueOrDefault(UhtNames.ShortToolTip);
			}

			if (nativeToolTip.Length == 0)
			{
				nativeToolTip = MetaData.GetValueOrDefault(UhtNames.ToolTip);
			}

			if (nativeToolTip.Length == 0)
			{
				// In the engine, this is a call to NameToDisplayString.  UHT doesn't store these values
				// so it is just important that they be reasonably unique.  This allows us to not have to 
				// support changes to NameToDisplayString in the engine
				return SourceName;
			}
			else
			{
				return nativeToolTip.TrimEnd().Replace("@see", "See:", StringComparison.Ordinal);
			}
		}
		#endregion

		/// <summary>
		/// Collect all the references for the type
		/// </summary>
		/// <param name="collector">Object collecting the references</param>
		public virtual void CollectReferences(IUhtReferenceCollector collector)
		{
		}

		/// <summary>
		/// Collect all the required headers needed during code generation
		/// </summary>
		/// <param name="headers">Destination headers object</param>
		/// <param name="mode">Controls how referenced property types are added</param>
		public virtual void CollectHeaders(UhtHeaders headers, UhtPropertyHeaderMode mode)
		{
			foreach (UhtType child in Children)
			{
				child.CollectHeaders(headers, mode);
			}
		}
	}
}
