// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Text;
using System.Text.Json.Serialization;
using EpicGames.UHT.Exporters.CodeGen;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Utils;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Helper class that defines a collection of flags used to control how verse paths are generated
/// </summary>
/// <param name="Delimiter"></param>
/// <param name="IncludePackageModules">If true, include the package modules</param>
/// <param name="IncludeRootModule">If true, also include the root modules</param>
public record struct UhtVersePathSettings(char Delimiter, bool IncludePackageModules, bool IncludeRootModule)
{

	/// <summary>
	/// Generate a path including package modules and slashes
	/// </summary>
	public static readonly UhtVersePathSettings WithPackageModulesAndSlashes = new(Delimiter: '/', IncludePackageModules: true, IncludeRootModule: false);

	/// <summary>
	/// Generate a path including package modules and underscores
	/// </summary>
	public static readonly UhtVersePathSettings WithPackageModulesAndUnderscores = new(Delimiter: '_', IncludePackageModules: true, IncludeRootModule: false);

	/// <summary>
	/// Generate a path including package modules and slashes
	/// </summary>
	public static readonly UhtVersePathSettings WithAllModulesAndSlashes = new(Delimiter: '/', IncludePackageModules: true, IncludeRootModule: true);

}

/// <summary>
/// Flags set by specifiers on definitions and type macros
/// </summary>
[Flags]
[EpicFlags]
public enum UhtVerseTypeFlags : int
{

	/// <summary>
	/// No flags
	/// </summary>
	None = 0,

	/// <summary>
	/// &lt;native&gt; - native body/implementation in C++
	/// </summary>
	Native = 1 << 0,

	/// <summary>
	/// &lt;native_callable&gt; - script function which can be called from C++
	/// </summary>
	NativeCallable = 1 << 1,

	/// <summary>
	/// &lt;override&gt; - overrides an inherited definition
	/// </summary>
	Override = 1 << 2,

	/// <summary>
	/// &lt;final&gt; - class: cannot be used as superclass; routine: cannot be overridden
	/// </summary>
	Final = 1 << 3,

	/// <summary>
	/// &lt;final_super&gt; - class is always a direct descendant of its original class or interface
	/// </summary>
	FinalSuper = 1 << 4,

	/// <summary>
	/// &lt;final_super_base&gt; - direct subtypes will always be direct subtypes
	/// </summary>
	FinalSuperBase = 1 << 5,

	/// <summary>
	/// &lt;abstract&gt; - class cannot be instantiated
	/// </summary>
	Abstract = 1 << 6,

	/// <summary>
	/// &lt;concrete&gt; - all fields must have initializers
	/// </summary>
	Concrete = 1 << 7,

	/// <summary>
	/// &lt;unique&gt; - instances are only equal to themselves
	/// </summary>
	Unique = 1 << 8,

	/// <summary>
	/// &lt;castable&gt; - class or interface is castable
	/// </summary>
	Castable = 1 << 9,

	/// <summary>
	/// &lt;persistable&gt; - may be stored in persistent module scoped variables
	/// </summary>
	Persistable = 1 << 10,

	/// <summary>
	/// &lt;open&gt; - open enumeration
	/// </summary>
	Open = 1 << 11,

	/// <summary>
	/// &lt;closed&gt; - closed enumeration
	/// </summary>
	Closed = 1 << 12,

	/// <summary>
	/// &lt;localizes&gt; - resolves to a message at runtime
	/// </summary>
	Localizes = 1 << 13,

	/// <summary>
	/// &lt;constructor&gt; - function is a constructor for its result class
	/// </summary>
	Constructor = 1 << 14,

	/// <summary>
	/// &lt;intrinsic&gt; - implementation is generated inline by the backend
	/// </summary>
	Intrinsic = 1 << 15,

	/// <summary>
	/// &lt;predicts&gt; - data definition accessible from &lt;predicts&gt; contexts
	/// </summary>
	Predicts = 1 << 16,

	/// <summary>
	/// &lt;persistent&gt; - weak map key value is persistent
	/// </summary>
	Persistent = 1 << 17,

	/// <summary>
	/// &lt;module_scoped_var_weak_map_key&gt;
	/// </summary>
	ModuleScopedVarWeakMapKey = 1 << 18,

	/// <summary>
	/// &lt;uht_comparable&gt; - native UHT structure that supports equality
	/// </summary>
	UhtComparable = 1 << 19,

	/// <summary>
	/// &lt;getter{...}&gt;
	/// </summary>
	Getter = 1 << 20,

	/// <summary>
	/// &lt;setter{...}&gt;
	/// </summary>
	Setter = 1 << 21,
}

/// <summary>
/// Enumeration that represents the different types
/// </summary>
public enum UhtVerseTypeKind
{

	/// <summary>Using</summary>
	Using,

	/// <summary>Enum value</summary>
	Enumerator,

	/// <summary>Enum</summary>
	Enum,

	/// <summary>The root module common to all scripts in the module</summary>
	RootModule,

	/// <summary>The package module common to all scripts within a given .vmodule/directory module for a script</summary>
	PackageModule,

	/// <summary>Module</summary>
	Module,

	/// <summary>Type</summary>
	TypeAlias,

	/// <summary>Var</summary>
	Var,

	/// <summary>Data</summary>
	Data,

	/// <summary>Function</summary>
	Function,

	/// <summary>Struct</summary>
	Struct,

	/// <summary>Interface</summary>
	Interface,

	/// <summary>Union</summary>
	Union,

	/// <summary>Class</summary>
	Class,
}

static class UhtVerseTypeKindExtensions
{
	extension(UhtVerseTypeKind typeKind)
	{

		/// <summary>
		/// Return a human readable string based on the type kind
		/// </summary>
		public string Name => typeKind switch
		{
			UhtVerseTypeKind.Using => "using",
			UhtVerseTypeKind.Enumerator => "enumerator",
			UhtVerseTypeKind.RootModule => "root_module",
			UhtVerseTypeKind.PackageModule => "package_module",
			UhtVerseTypeKind.Module => "module",
			UhtVerseTypeKind.TypeAlias => "type",
			UhtVerseTypeKind.Var => "var",
			UhtVerseTypeKind.Data => "data",
			UhtVerseTypeKind.Function => "function",
			UhtVerseTypeKind.Enum => "enum",
			UhtVerseTypeKind.Struct => "struct",
			UhtVerseTypeKind.Interface => "interface",
			UhtVerseTypeKind.Union => "union",
			UhtVerseTypeKind.Class => "class",
			_ => throw new NotImplementedException("Unexpected type kind"),
		};

		/// <summary>
		/// Return true if the type kind is a scope
		/// </summary>
		public bool IsScope => typeKind switch
		{
			UhtVerseTypeKind.Using => false,
			UhtVerseTypeKind.Enumerator => false,
			UhtVerseTypeKind.RootModule => true,
			UhtVerseTypeKind.PackageModule => true,
			UhtVerseTypeKind.Module => true,
			UhtVerseTypeKind.TypeAlias => false,
			UhtVerseTypeKind.Var => false,
			UhtVerseTypeKind.Data => false,
			UhtVerseTypeKind.Function => false,
			UhtVerseTypeKind.Enum => false,
			UhtVerseTypeKind.Struct => true,
			UhtVerseTypeKind.Interface => true,
			UhtVerseTypeKind.Union => false,
			UhtVerseTypeKind.Class => true,
			_ => throw new NotImplementedException("Unexpected type kind"),
		};

		/// <summary>
		/// Convert the type kind to find options
		/// </summary>
		public UhtVerseFindOptions ToFindOptions => typeKind switch
		{
			UhtVerseTypeKind.Using => UhtVerseFindOptions.None,
			UhtVerseTypeKind.Enumerator => UhtVerseFindOptions.None,
			UhtVerseTypeKind.RootModule => UhtVerseFindOptions.None,
			UhtVerseTypeKind.PackageModule => UhtVerseFindOptions.None,
			UhtVerseTypeKind.Module => UhtVerseFindOptions.None,
			UhtVerseTypeKind.TypeAlias => UhtVerseFindOptions.TypeAlias,
			UhtVerseTypeKind.Var => UhtVerseFindOptions.None,
			UhtVerseTypeKind.Data => UhtVerseFindOptions.None,
			UhtVerseTypeKind.Function => UhtVerseFindOptions.None,
			UhtVerseTypeKind.Enum => UhtVerseFindOptions.Enum,
			UhtVerseTypeKind.Struct => UhtVerseFindOptions.Struct,
			UhtVerseTypeKind.Interface => UhtVerseFindOptions.Interface,
			UhtVerseTypeKind.Union => UhtVerseFindOptions.None,
			UhtVerseTypeKind.Class => UhtVerseFindOptions.Class,
			_ => throw new NotImplementedException("Unexpected type kind"),
		};

		public bool IsModule => typeKind switch
		{
			UhtVerseTypeKind.RootModule => true,
			UhtVerseTypeKind.PackageModule => true,
			UhtVerseTypeKind.Module => true,
			_ => false,
		};
	}
}

/// <summary>
/// Options to customize how symbols are found
/// </summary>
[Flags]
[EpicFlags]
public enum UhtVerseFindOptions
{
	/// <summary>
	/// No find options
	/// </summary>
	None = 0,

	/// <summary>
	/// Search for UhtVerseEnums
	/// </summary>
	Enum = 1 << 0,

	/// <summary>
	/// Search for UhtVerseClasses that are structs
	/// </summary>
	Struct = 1 << 1,

	/// <summary>
	/// Search for UhtVerseClasses that are classes
	/// </summary>
	Class = 1 << 2,

	/// <summary>
	/// Search for UhtVerseClasses that are interfaces
	/// </summary>
	Interface = 1 << 3,

	/// <summary>
	/// Search for UhtVerseTypeAlias 
	/// </summary>
	TypeAlias = 1 << 4,

	/// <summary>
	/// Alias coming from a UhtVerseData type
	/// </summary>
	DataTypeAlias = 1 << 5,

	/// <summary>
	/// A &lt;closed&gt; UhtVerseFunction, which can be used as a type (i.e. X:TestNativeFunctionAsType)
	/// </summary>
	FunctionType = 1 << 6,
}

static class UhtVerseFindOptionsMasks
{
	extension(UhtVerseFindOptions options)
	{

		/// <summary>
		/// Mask of all the types in the find options flags
		/// </summary>
		public static UhtVerseFindOptions TypesMask => UhtVerseFindOptions.Enum | UhtVerseFindOptions.Struct | UhtVerseFindOptions.Class | UhtVerseFindOptions.Interface | UhtVerseFindOptions.TypeAlias | UhtVerseFindOptions.DataTypeAlias | UhtVerseFindOptions.FunctionType;
	}
}

/// <summary>
/// Results of a call to FindAlias
/// </summary>
/// <param name="Container">Container of the expression</param>
/// <param name="Expression">Expression containing the type text</param>
/// <param name="DeclaringType">Type that declares the alias, i.e. the function or class with the type parameter.  Names in
/// the expression are resolved from this type.</param>
public record struct UhtVerseFindAliasResult(object? Container, UhtVerseExpression? Expression, UhtVerseType? DeclaringType = null)
{

	/// <summary>
	/// Return true if the find returned a match
	/// </summary>
	public readonly bool IsSet => Container != null;
}

/// <summary>
/// Represents the type of binding found on the verse type
/// </summary>
public enum UhtVerseBindingType
{
	/// <summary>
	/// No binding was found
	/// </summary>
	None,

	/// <summary>
	/// @import_as("/Script/...")
	/// </summary>
	Script,

	/// <summary>
	/// @import_as("/*...") or @cpp_name
	/// </summary>
	Verse,
}

/// <summary>
/// Represents the binding for a given type
/// </summary>
public record struct UhtVerseBinding
{
	/// <summary>
	/// The type of the binding
	/// </summary>
	public readonly UhtVerseBindingType Type { get; }

	/// <summary>
	/// The source name of the binding.
	/// </summary>
	public readonly string SourceName { get; }

	/// <summary>
	/// When the binding type is Script, then this contains the package of the source name
	/// </summary>
	public readonly string PackageName { get; }

	/// <summary>
	/// Return true if we have a binding
	/// </summary>
	public readonly bool IsSet => Type != UhtVerseBindingType.None;

	/// <summary>
	/// Return no binding
	/// </summary>
	/// <returns></returns>
	public static UhtVerseBinding MakeNone() => new(UhtVerseBindingType.None, "", "__Unbound__");

	/// <summary>
	/// Return a verse binding
	/// </summary>
	/// <param name="sourceName">Source name of the verse binding including namespaces</param>
	/// <returns></returns>
	/// <exception cref="UhtIceException"></exception>
	public static UhtVerseBinding MakeVerse(string sourceName)
	{
		if (String.IsNullOrEmpty(sourceName))
		{
			throw new UhtIceException("Attempt to construct a Verse binding but the source name is empty");
		}
		return new(UhtVerseBindingType.Verse, "", sourceName);
	}

	/// <summary>
	/// Return a verse binding
	/// </summary>
	/// <param name="packageName">Name of the package containing the type</param>
	/// <param name="sourceName">Source name of the verse binding including namespaces</param>
	/// <returns></returns>
	/// <exception cref="UhtIceException"></exception>
	public static UhtVerseBinding MakeScript(string packageName, string sourceName)
	{
		if (String.IsNullOrEmpty(packageName))
		{
			throw new UhtIceException("Attempt to construct a Script binding but the package name is empty");
		}
		if (String.IsNullOrEmpty(sourceName))
		{
			throw new UhtIceException("Attempt to construct a Script binding but the source name is empty");
		}
		return new(UhtVerseBindingType.Script, packageName, sourceName);
	}

	/// <summary>
	/// Construct a verse binding
	/// </summary>
	/// <param name="type">Type of binding</param>
	/// <param name="packageName">Package name for script bindings</param>
	/// <param name="sourceName">Source name</param>
	private UhtVerseBinding(UhtVerseBindingType type, string packageName, string sourceName)
	{
		Type = type;
		PackageName = packageName;
		SourceName = sourceName;
	}
}

/// <summary>
/// Base class for all types parsed from Verse source
/// </summary>
/// <remarks>
/// Construct a new type
/// </remarks>
public abstract class UhtVerseType : UhtResolvable, IUhtMessageSite
{
	private List<UhtVerseType>? _children = null;

	/// <summary>
	/// The source verse file containing the type
	/// </summary>
	public UhtVerseSourceFile SourceFile { get; }

	/// <summary>
	/// The session currently being run
	/// </summary>
	public UhtSession Session => SourceFile.Session;

	/// <summary>
	/// The UE module containing the type
	/// </summary>
	public UhtModule Module => SourceFile.Module;

	/// <summary>
	/// Containing type.  Null for files.
	/// </summary>
	public UhtVerseType? Outer { get; }

	/// <summary>
	/// Number of elements in the outer chain NOT including this type.
	/// This value is used during symbol lookup.
	/// </summary>
	public int OuterDepth { get; }

	/// <summary>
	/// Name of the type
	/// </summary>
	public string Name { get; }

	/// <summary>
	/// Index of the name in the symbol table.  Not valid until after symbols have been added to the symbol table
	/// </summary>
	public int NameIndex { get; set; } = -1;

	/// <summary>
	/// Optional qualifier from the (qualifier:)Name syntax
	/// </summary>
	public string? Qualifier { get; set; }

	#region Override support
	/// <summary>
	/// The inherited definition this definition overrides, or null if it doesn't override anything.  This mirrors
	/// LinkFunctionOverride and LinkDataDefinitionOverride in the uLang compiler.  Only functions and data members of
	/// classes can override.  The value is computed on first use and requires the Verse symbol table to be populated.
	/// </summary>
	[JsonIgnore]
	public UhtVerseType? OverriddenDefinition { get; internal set; } = null;

	/// <summary>
	/// The original definition at the root of the override chain.  This is the definition itself if it doesn't
	/// override anything.  The class containing the base overridden definition is the implicit qualifier of the
	/// definition.
	/// </summary>
	[JsonIgnore]
	public UhtVerseType BaseOverriddenDefinition
	{
		get
		{
			UhtVerseType definition = this;
			for (UhtVerseType? overridden = definition.OverriddenDefinition; overridden != null && overridden != this; overridden = overridden.OverriddenDefinition)
			{
				definition = overridden;
			}
			return definition;
		}
	}

	/// <summary>
	/// True if the definition overrides an inherited definition
	/// </summary>
	[JsonIgnore]
	public bool IsOverride => OverriddenDefinition != null;
	#endregion

	/// <summary>
	/// Line number where the type was defined
	/// </summary>
	public int LineNumber { get; }

	/// <summary>
	/// Enumeration that can be used to test for specific types beyond using C# type conversion
	/// </summary>
	public abstract UhtVerseTypeKind TypeKind { get; }

	/// <summary>
	/// Text used to describe the type in messages and dumps
	/// </summary>
	public string EngineTypeName => TypeKind.Name;

	/// <summary>
	/// Children of the type
	/// </summary>
	public IReadOnlyList<UhtVerseType> Children => _children ?? (IReadOnlyList<UhtVerseType>)[];

	/// <summary>
	/// Prefix attributes (i.e. @editable)
	/// </summary>
	public List<UhtVerseAttribute> Attributes { get; } = [];

	/// <summary>
	/// Specifiers attached to the name of the definition (i.e. Name&lt;public&gt;)
	/// </summary>
	public List<UhtVerseSpecifier> Specifiers { get; } = [];

	/// <summary>
	/// Comments that preceded the definition
	/// </summary>
	public List<string> Comments { get; } = [];

	/// <summary>
	/// Access level of the definition
	/// </summary>
	public UhtVerseAccessLevel AccessLevel { get; set; } = UhtVerseAccessLevel.Default;

	/// <summary>
	/// Argument to the &lt;scoped{...}&gt; access level
	/// </summary>
	public string? ScopedAccessArgument { get; set; } = null;

	/// <summary>
	/// Flags set by specifiers
	/// </summary>
	public UhtVerseTypeFlags TypeFlags { get; set; } = UhtVerseTypeFlags.None;

	/// <summary>
	/// Conditional compilation macros (i.e. bp_vm_only) containing the definition, outermost first.
	/// Null if the definition isn't contained in a conditional macro.
	/// </summary>
	public IReadOnlyList<string>? ConditionalMacros { get; set; } = null;

	/// <summary>
	/// The text of the @doc attribute if present
	/// </summary>
	public string? Documentation => FindAttribute("doc")?.StringArgument;

	/// <summary>
	/// UE type associated with the verse type.  Only valid after types are bound
	/// </summary>
	public UhtField? UEFieldType { get; set; } = null;

	/// <summary>
	/// Return the source name for the UE type bound to this type.
	/// </summary>
	public string UEFieldSourceName => UEFieldType != null ? UEFieldType.SourceName : "__Unbound__";

	/// <summary>
	/// Return the namespace of the UE type bound to this type.
	/// </summary>
	public string UEFieldNamespace => UEFieldType != null ? UEFieldType.Namespace.FullSourceName : "";

	/// <summary>
	/// Return the fully qualified source name of the UE type bound to this type.  Until the type is bound (for example, when the
	/// expected code of a missing type is reported), this is the C++ name the binding expects.
	/// </summary>
	public string UEFieldFullyQualifiedSourceName => UEFieldType != null ? UEFieldType.FullyQualifiedSourceName.ToString() : GetUEBindingOrDefault().SourceName;

	/// <summary>
	/// Return the fully qualified verse proxy name of the UE type bound to this type.  Until the type is bound, this is the
	/// C++ name the binding expects, without the U prefix for interfaces (verse::Uname has the proxy verse::name).
	/// </summary>
	public string UEFieldFullyQualifiedVerseProxyName
	{
		get
		{
			if (UEFieldType == null)
			{
				string sourceName = GetUEBindingOrDefault().SourceName;
				return TypeKind == UhtVerseTypeKind.Interface ? sourceName.RemovePrefixedQualifiedCppName() : sourceName;
			}
			else if (UEFieldType is UhtClass classObj && classObj.ClassType == UhtClassType.Interface)
			{
				return $"{classObj.Namespace.FullSourceName}{classObj.VerseProxyName}";
			}
			else
			{
				return UEFieldType.FullyQualifiedSourceName.ToString();
			}
		}
	}

	/// <summary>
	/// Type reference used to add a type to the symbol table
	/// </summary>
	public virtual UhtVerseTypeRef ToTypeRef() => new(this, TypeKind.ToFindOptions);

	/// <summary>
	/// Construct a verse type that will be the root type for everything
	/// </summary>
	/// <param name="sourceFile">Source file containing the type</param>
	/// <param name="name">First part of the UE modules verse path</param>
	protected UhtVerseType(UhtVerseSourceFile sourceFile, string name)
	{
		SourceFile = sourceFile;
		Outer = null;
		OuterDepth = 0;
		Name = name;
		LineNumber = 1;
	}

	/// <summary>
	/// Construct a verse type that is the child of another type
	/// </summary>
	/// <param name="outer">Containing type</param>
	/// <param name="name">Name of the type</param>
	/// <param name="lineNumber">Line number where the type is defined</param>
	protected UhtVerseType(UhtVerseType outer, string name, int lineNumber)
	{
		SourceFile = outer.SourceFile;
		Outer = outer;
		OuterDepth = outer.OuterDepth + 1;
		Name = name;
		LineNumber = lineNumber;
	}

	#region IUhtMessageSite Implementation
	/// <inheritdoc/>
	public void AddMessage(UhtMessage message) => SourceFile.AddMessage(message);

	/// <inheritdoc/>
	[JsonIgnore]
	public string? MessageFilePath => SourceFile.FilePath;

	/// <inheritdoc/>
	[JsonIgnore]
	public int MessageLineNumber => LineNumber;
	#endregion

	#region Children support
	/// <summary>
	/// Add a child type
	/// </summary>
	/// <param name="child">Child to add</param>
	public void AddChild(UhtVerseType child)
	{
		_children ??= [];
		_children.Add(child);
	}

	/// <summary>
	/// Find a child by name
	/// </summary>
	/// <param name="name">Name of the child</param>
	/// <returns>The child or null if not found</returns>
	public UhtVerseType? FindChild(string name)
	{
		if (_children != null)
		{
			foreach (UhtVerseType child in _children)
			{
				if (child.Name.Equals(name, StringComparison.Ordinal))
				{
					return child;
				}
			}
		}
		return null;
	}

	/// <summary>
	/// Find any type of parameter or local data alias definitions
	/// </summary>
	/// <param name="name">Name of the type parameter</param>
	/// <param name="nameIndex">Index of the name in the symbol table</param>
	/// <returns>If found, the expression will not be null.  Optionally, loopCheck will be populated to make sure we don't have a recursive alias lookup</returns>
	public UhtVerseFindAliasResult FindAlias(string name, int nameIndex)
	{
		for (UhtVerseType? outer = this; outer != null; outer = outer.Outer)
		{
			UhtVerseFindAliasResult result = outer.FindAliasInternal(name, nameIndex);
			if (result.IsSet)
			{
				return result with { DeclaringType = outer };
			}
		}
		return new();
	}

	/// <summary>
	/// Find any type of parameter or local data alias definitions
	/// </summary>
	/// <param name="name">Name of the type parameter</param>
	/// <param name="nameIndex">Index of the name in the symbol table</param>
	/// <returns>If found, the expression will not be null.  Optionally, loopCheck will be populated to make sure we don't have a recursive alias lookup</returns>
	protected virtual UhtVerseFindAliasResult FindAliasInternal(string name, int nameIndex) => new();

	/// <summary>
	/// Return a collection of all members (i.e. children) in the verse type.  In the case of modules, the members will return
	/// all the members for each module part contained within the module
	/// </summary>
	[JsonIgnore]
	public virtual IEnumerable<UhtVerseType> Members => Children;
	#endregion

	#region Attribute support
	/// <summary>
	/// Find an attribute by name
	/// </summary>
	/// <param name="name">Name of the attribute</param>
	/// <returns>The attribute or null if not found</returns>
	public UhtVerseAttribute? FindAttribute(string name)
	{
		foreach (UhtVerseAttribute attribute in Attributes)
		{
			if (attribute.Name.Equals(name, StringComparison.Ordinal))
			{
				return attribute;
			}
		}
		return null;
	}

	/// <summary>
	/// Test to see if the type has the given attribute
	/// </summary>
	/// <param name="name">Name of the attribute</param>
	/// <returns>True if the attribute exists</returns>
	public bool HasAttribute(string name)
	{
		return FindAttribute(name) != null;
	}
	#endregion

	#region Specifier support
	/// <summary>
	/// Find a specifier by name
	/// </summary>
	/// <param name="name">Name of the specifier</param>
	/// <returns>The specifier or null if not found</returns>
	public UhtVerseSpecifier? FindSpecifier(string name)
	{
		foreach (UhtVerseSpecifier specifier in Specifiers)
		{
			if (specifier.Name.Equals(name, StringComparison.Ordinal))
			{
				return specifier;
			}
		}
		return null;
	}
	#endregion

	#region Resolution support

	/// <inheritdoc/>
	protected override void ResolveChildren(UhtResolvePhase phase)
	{
		if (_children != null)
		{
			foreach (UhtVerseType child in _children)
			{
				child.Resolve(phase);
			}
		}

		if (phase == UhtResolvePhase.Properties)
		{
			BindToUEType();
		}
	}
	#endregion

	#region UE type binding support
	/// <summary>
	/// Get the binding information from either the @cpp_name or @import_as attribute.
	/// </summary>
	public virtual UhtVerseBinding GetUEBinding()
	{
		const string VersePrefix = "/*.";
		const string ScriptPrefix = "/Script/";

		// If this module parses verse source, then try to get the name from the @cpp_name attribute
		if (Module.EnableVerseParser)
		{
			string? cppName = this.CppName;
			if (!String.IsNullOrEmpty(cppName))
			{
				return UhtVerseBinding.MakeVerse(cppName);
			}
		}

		// If @cpp_name isn't found, then we try @import_as.  However, @import_as is currently found in two forms.
		// 1) "/Script/..." references a UE type and will always return a valid binding regardless of verse scripts being parsed
		// 2) "/*..." references a Verse type and will be ignored if verse scripts being parsed.
		string? importAs = this.ImportAs;
		if (String.IsNullOrEmpty(importAs))
		{
			return UhtVerseBinding.MakeNone();
		}
		if (importAs.StartsWith(VersePrefix, StringComparison.Ordinal))
		{
			if (Module.EnableVerseParser)
			{
				this.LogError($"Verse type has '@import_as(\"{importAs}\")' needs to be replaced by a '@cpp_name' attribute.");
				return UhtVerseBinding.MakeNone();
			}
			if (importAs.Length == VersePrefix.Length)
			{
				this.LogError($"Verse type has '@import_as(\"{importAs}\")' attribute that doesn't a type.");
				return UhtVerseBinding.MakeNone();
			}
			return UhtVerseBinding.MakeVerse(importAs[(VersePrefix.Length)..]);
		}

		// A UE type is named by its path, /Script/<package>.<type>.  Only the types of the script packages of modules are known.
		if (importAs.StartsWith(ScriptPrefix, StringComparison.Ordinal))
		{
			string path = importAs[(ScriptPrefix.Length)..];
			int separator = path.LastIndexOf('.');
			if (separator <= 0 || separator == path.Length - 1)
			{
				this.LogError($"Verse type has '@import_as(\"{importAs}\")' attribute that doesn't name a package and a type.  Use '@import_as(\"{ScriptPrefix}<package>.<type>\")'.");
				return UhtVerseBinding.MakeNone();
			}
			return UhtVerseBinding.MakeScript(path[..separator], path[(separator + 1)..]);
		}
		return UhtVerseBinding.MakeNone();
	}

	/// <summary>
	/// Return a default binding for this type.
	/// </summary>
	/// <returns>Either no binding or the default verse binding</returns>
	public virtual UhtVerseBinding GetDefaultUEBinding()
	{
		return UhtVerseBinding.MakeNone();
	}

	/// <summary>
	/// Return existing binding name or a default binding
	/// </summary>
	/// <returns>The type's binding</returns>
	public UhtVerseBinding GetUEBindingOrDefault()
	{
		UhtVerseBinding binding = GetUEBinding();
		if (!binding.IsSet)
		{
			binding = GetDefaultUEBinding();
		}
		return binding;
	}

	/// <summary>
	/// Search for a UE definition that matches the verse definition
	/// </summary>
	public virtual void BindToUEType()
	{
		const UhtFindOptions FindOptions = UhtFindOptions.SelfOnly | UhtFindOptions.Class | UhtFindOptions.ScriptStruct | UhtFindOptions.Enum;
		UhtVerseTypeKind typeKind = TypeKind;

		// If we aren't native, then ignore the request
		if (!this.IsNative)
		{
			return;
		}

		// Get the binding.  We only care about verse bindings
		UhtVerseBinding binding = GetUEBindingOrDefault();
		if (!binding.IsSet)
		{
			return;
		}
		string ueSourceName = binding.SourceName;

		// Get the package containing the type.  A UE type is in the script package named by the binding, while a Verse type is
		// in the VNI package of this module.  The module doesn't have a VNI package until it declares a Verse type, in which case
		// the type isn't found and the expected code is reported below.
		UhtPackage? package = binding.Type == UhtVerseBindingType.Script ? Session.FindScriptPackage(binding.PackageName) : Module.VersePackage;

		// Try to get the referenced type
		UhtField? ueField = null;
		if (package != null)
		{
			UhtTokenList tokens = UhtTokenList.FromQualifiedName(this, ueSourceName);
			ueField = Session.SourceSymbolTable.FindType(null, package, FindOptions, tokens, null) as UhtField;
		}

		// A UE type is named by its object path (/Script/<package>.<type>) where, like the runtime (uLangUtils::TImportAs), the
		// name of a class or structure is its engine name with the C++ prefix ('U', 'A', 'F', ...).  The source name lookup only
		// finds types in the global namespace, so look up a C++ type in a namespace by its engine name in the package.
		if (ueField == null && package != null && binding.Type == UhtVerseBindingType.Script)
		{
			string engineName = TypeKind == UhtVerseTypeKind.Enum || ueSourceName.Length <= 1 ? ueSourceName : ueSourceName[1..];
			if (Session.EngineSymbolTable.FindType(null, FindOptions, $"/Script/{binding.PackageName}.{engineName}") is UhtField engineField && engineField.Package == package)
			{
				ueField = engineField;
			}
		}

		// Based on the binding type, we need to perform some validation and modification of the UE type
		switch (binding.Type)
		{
			case UhtVerseBindingType.None:
				break;

			case UhtVerseBindingType.Script:
				{
					if (package == null)
					{
						this.LogError($"Verse definition \"{Name}\" is imported from the UE type \"{binding.SourceName}\" (@import_as(\"{this.ImportAs}\")) but the package \"/Script/{binding.PackageName}\" isn't the package of a module processed by UHT");
						return;
					}

					if (ueField == null)
					{
						this.LogError($"Verse definition \"{Name}\" is imported from the UE type \"{ueSourceName}\" (@import_as(\"{this.ImportAs}\")) that doesn't exist");
						return;
					}

					if (ueField.IsVerseField)
					{
						this.LogError($"Verse definition \"{Name}\" references the UE type \"{ueSourceName}\" that isn't a UCLASS, USTRUCT, or UENUM or is a verse type.");
						return;
					}
					UEFieldType = ueField;
					ueField.VerseType = this;
				}
				break;

			case UhtVerseBindingType.Verse:
				{
					// If we couldn't find a UE type for the verse types (including when the module has no VNI package yet)
					if (ueField == null)
					{
						// If the missing definition is a module, then ignore the issue
						if (!TypeKind.IsModule)
						{
							this.LogError($"Verse definition \"{Name}\" references the UE type \"{binding.SourceName}\" that doesn't exist the module \"{Module.ShortName}\".  Expected the following code: {GetCppDeclaration()}");
						}
						return;
					}

					if (!ueField.IsVerseField)
					{
						this.LogError($"Verse definition \"{Name}\" references the UE type \"{ueSourceName}\" that isn't a UCLASS, USTRUCT, or UENUM or isn't marked as a verse type.  Expected the following code: {GetCppDeclaration()}");
						return;
					}

					// Set the field type for this verse type
					UEFieldType = ueField;
					ueField.VerseType = this;
					ueField.VerseName = Name;
					ueField.VerseModuleWithSlashes = this.PathWithSlashes;
					if (typeKind == UhtVerseTypeKind.RootModule)
					{
						((UhtClass)ueField).ClassExportFlags |= UhtClassExportFlags.VerseIsRootModule;
					}
					ueField.EngineName = GetVerseTypeEngineName(ueField);

					if (typeKind == UhtVerseTypeKind.Class || typeKind == UhtVerseTypeKind.Interface || typeKind == UhtVerseTypeKind.Struct || typeKind.IsModule)
					{
						ueField.MetaData.Add(UhtNames.DisplayName, Name);
					}

					// Like the runtime class generator (FSolClassGenerator), classes and interfaces carry the Valkyrie development and
					// deprecation status of the Verse definition.  The runtime validates them against the definition.  The runtime
					// checks a parametric class against its instantiation, which doesn't have the attributes, so it gets neither.
					if ((typeKind == UhtVerseTypeKind.Class || typeKind == UhtVerseTypeKind.Interface) && this is not UhtVerseClass { TypeParameters: not null })
					{
						if (HasAttribute(UhtVerseAttributeNames.Experimental))
						{
							ueField.MetaData.Add(Session.Config!.ValkyrieDevelopmentStatusKey, Session.Config!.ValkyrieDevelopmentStatusValueExperimental);
						}
						if (HasAttribute(UhtVerseAttributeNames.Deprecated))
						{
							ueField.MetaData.Add(Session.Config!.ValkyrieDeprecationStatusKey, Session.Config!.ValkyrieDeprecationStatusValueDeprecated);
						}
					}

					// The notification of the properties that the engine name has changed will be done in ResolveVerseProperties instead of here.
				}
				break;
		}
	}

	/// <summary>
	/// Return the engine name of the UE type bound to this Verse type.  The root module is "_Root", enumerations have an E
	/// prefix, and the name is prefixed with the module path of the UE type.
	/// </summary>
	/// <param name="fieldObj">UE type bound to this Verse type</param>
	/// <returns>Engine name</returns>
	protected string GetVerseTypeEngineName(UhtField fieldObj)
	{
		if (TypeKind == UhtVerseTypeKind.RootModule)
		{
			return "_Root";
		}

		string engineName = (fieldObj is UhtEnum enumObj && enumObj.EnumExportFlags.HasAnyFlags(UhtEnumExportFlags.VerseKeepPrefix)) ? $"E{Name}" : Name;
		if (!String.IsNullOrEmpty(fieldObj.VerseModuleWithUnderscores))
		{
			engineName = $"{fieldObj.VerseModuleWithUnderscores}_{engineName}";
		}
		return engineName;
	}

	/// <summary>
	/// Populate the symbol table with the given types.
	/// </summary>
	/// <param name="verseSymbolTable">Verse symbol table</param>
	public virtual void PopulateSymbolTable(IUhtVerseSymbolTable verseSymbolTable)
	{
		// This will only add types that can be found (i.e. a UhtVerseFindOptions if not None)
		NameIndex = verseSymbolTable.AddName(Name);
		verseSymbolTable.AddType(this, NameIndex);

		// Allow children to populate
		foreach (UhtVerseType child in Children)
		{
			child.PopulateSymbolTable(verseSymbolTable);
		}
	}
	#endregion

	#region UE type validation
	/// <summary>
	/// Return the text of how the given verse type should appear in UHT header files.
	/// </summary>
	/// <returns>UHT header file representation</returns>
	/// <exception cref="NotImplementedException"></exception>
	public virtual string GetCppDeclaration()
	{
		throw new NotImplementedException();
	}
	#endregion

	#region Diagnostics support
	/// <summary>
	/// Collect the details displayed in a dump of the type
	/// </summary>
	/// <param name="builder">Destination builder</param>
	protected virtual void AppendDetails(StringBuilder builder)
	{
		if (Qualifier != null)
		{
			builder.Append($" qualifier={Qualifier}");
		}
		if (AccessLevel != UhtVerseAccessLevel.Default)
		{
			builder.Append($" access={AccessLevel}");
			if (ScopedAccessArgument != null)
			{
				builder.Append($"{{{ScopedAccessArgument}}}");
			}
		}
		if (TypeFlags != UhtVerseTypeFlags.None)
		{
			builder.Append(" flags=").Append(TypeFlags.ToString().Replace(" ", "", StringComparison.Ordinal));
		}
		if (ConditionalMacros != null)
		{
			builder.Append(" conditions=").AppendJoin(',', ConditionalMacros);
		}
		foreach (UhtVerseSpecifier specifier in Specifiers)
		{
			if (!specifier.IsKnown)
			{
				builder.Append($" {specifier}");
			}
		}
		foreach (UhtVerseAttribute attribute in Attributes)
		{
			if (!attribute.Name.Equals("doc", StringComparison.Ordinal))
			{
				builder.Append($" {attribute}");
			}
		}
	}

	/// <summary>
	/// Generate a textual dump of the type and its children
	/// </summary>
	/// <param name="builder">Destination builder</param>
	/// <param name="indent">Current indentation</param>
	public void Dump(StringBuilder builder, int indent = 0)
	{
		builder.Append(' ', indent * 2).Append($"{EngineTypeName} {Name}");
		builder.Append($" (line {LineNumber})");
		AppendDetails(builder);
		builder.AppendLine();
		if (_children != null)
		{
			foreach (UhtVerseType child in _children)
			{
				child.Dump(builder, indent + 1);
			}
		}
	}

	/// <inheritdoc/>
	public override string ToString()
	{
		return $"{EngineTypeName} {Name}";
	}
	#endregion
}

static class UhtVerseTypeExtensions
{
	extension(UhtVerseType definition)
	{
		/// <summary>
		/// The value of the @cpp_name attribute, or null if the definition does not have one
		/// </summary>
		public string? CppName => definition.FindAttribute(UhtVerseAttributeNames.CppName)?.StringArgument;

		/// <summary>
		/// The value of the @import_as attribute, or null if the definition does not have one
		/// </summary>
		public string? ImportAs => definition.FindAttribute(UhtVerseAttributeNames.ImportAs)?.StringArgument;

		/// <summary>
		/// Return true if the type is a scope
		/// </summary>
		public bool IsScope => definition.TypeKind.IsScope;

		/// <summary>
		/// Return the path (with slashes) to the definition without the definition name itself
		/// </summary>
		public string PathWithSlashes => definition.Outer != null ? definition.Outer.GetPath(UhtVersePathSettings.WithPackageModulesAndSlashes) : "";

		/// <summary>
		/// Return the path (with underscores) to the definition without the definition name itself
		/// </summary>
		public string PathWithUnderscores => definition.Outer != null ? definition.Outer.GetPath(UhtVersePathSettings.WithPackageModulesAndUnderscores) : "";

		/// <summary>
		/// Return the full path (with slashes) including the name of the definition
		/// </summary>
		public string FullPathWithSlashes => definition.GetPath(UhtVersePathSettings.WithPackageModulesAndSlashes);

		/// <summary>
		/// Return the full path (with underscores) including the name of the definition
		/// </summary>
		public string FullPathWithUnderscores => definition.GetPath(UhtVersePathSettings.WithPackageModulesAndUnderscores);

		/// <summary>
		/// Get the path based on the settings
		/// </summary>
		/// <param name="settings">Settings used to control how the type is formatted</param>
		/// <returns>Generated path</returns>
		public string GetPath(UhtVersePathSettings settings)
		{
			using BorrowStringBuilder borrowStringBuilder = new(StringBuilderCache.Small);
			StringBuilder builder = borrowStringBuilder.StringBuilder;
			builder.AppendPath(definition, settings);
			return builder.ToString();
		}

		/// <summary>
		/// Return true if the type is marked as native
		/// </summary>
		public bool IsNative => definition.TypeFlags.HasAnyFlags(UhtVerseTypeFlags.Native);

		/// <summary>
		/// Return true if the type is marked as native_callable
		/// </summary>
		public bool IsNativeCallable => definition.TypeFlags.HasAnyFlags(UhtVerseTypeFlags.NativeCallable);
	}

	extension(StringBuilder builder)
	{
		public bool AppendPath(UhtVerseType? type, UhtVersePathSettings settings)
		{
			if (type == null)
			{
				return false;
			}

			bool needsDelimiter = builder.AppendPath(type.Outer, settings);

			if (!String.IsNullOrEmpty(type.Name) && ShouldIncludeTypeInPath(type, settings))
			{
				if (needsDelimiter)
				{
					builder.Append(settings.Delimiter);
				}
				builder.Append(type.Name);
				needsDelimiter = true;
			}

			return needsDelimiter;
		}

		/// <summary>
		/// Append a class, struct, interface or enumeration (CNominalType::AsCodeRecursive)
		/// </summary>
		/// <param name="type">Referenced type</param>
		/// <param name="qualified">If true, the type is qualified with its path (GetQualifiedNameString)</param>
		/// <returns>Builder</returns>
		public StringBuilder AppendVerseNominalType(UhtVerseType type, bool qualified)
		{
			if (qualified && type.Outer != null)
			{
				builder.Append("(/").Append(type.Outer.GetPath(UhtVersePathSettings.WithAllModulesAndSlashes)).Append(":)");
			}
			return builder.Append(type.Name);
		}
	}

	private static bool ShouldIncludeTypeInPath(UhtVerseType type, UhtVersePathSettings settings)
	{
		return type.TypeKind switch
		{
			UhtVerseTypeKind.RootModule => settings.IncludeRootModule,
			UhtVerseTypeKind.PackageModule => settings.IncludePackageModules,
			_ => true,
		};
	}
}
