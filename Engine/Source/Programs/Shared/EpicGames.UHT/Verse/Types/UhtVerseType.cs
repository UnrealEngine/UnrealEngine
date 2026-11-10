// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Text;
using System.Text.Json.Serialization;
using System.Threading;
using EpicGames.UHT.Exporters.CodeGen;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Types.Properties;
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
	/// Return the fully qualified source name of the UE type bound to this type
	/// </summary>
	public UhtFullyQualifiedSourceName UEFieldFullyQualifiedSourceName => UEFieldType != null ? UEFieldType.FullyQualifiedSourceName : new();

	/// <summary>
	/// Return the fully qualified verse proxy name of the UE type bound to this type
	/// </summary>
	public string UEFieldFullyQualifiedVerseProxyName => UEFieldType switch
	{
		null => "__Unbound__",
		UhtClass classObj when classObj.ClassType == UhtClassType.Interface => $"{classObj.Namespace.FullSourceName}{classObj.VerseProxyName}",
		_ => UEFieldType.FullyQualifiedSourceName.ToString(),
	};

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
	/// Enumerate this type and all of its children recursively
	/// </summary>
	/// <returns>Enumeration of the types</returns>
	public IEnumerable<UhtVerseType> EnumerateAll()
	{
		yield return this;
		if (_children != null)
		{
			foreach (UhtVerseType child in _children)
			{
				foreach (UhtVerseType type in child.EnumerateAll())
				{
					yield return type;
				}
			}
		}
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
	public override void BindSuperAndBases()
	{
		if (_children != null)
		{
			foreach (UhtVerseType child in _children)
			{
				child.BindSuperAndBases();
			}
		}
	}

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
	}
	#endregion

	#region UE type binding support
	/// <summary>
	/// The UE C++ name of the definition.  If VNI is disabled for the containing module, this is the
	/// @cpp_name.  If VNI is enabled, this is the @import_as if and only if it begins with "/*.".
	/// Null if there is no applicable name.
	/// </summary>
	public virtual string? GetUEBindingSourceName()
	{
		if (!Module.Module.VerseEnableVNI)
		{
			return this.CppName;
		}
		else
		{
			string? importAs = this.ImportAs;
			return importAs != null && importAs.StartsWith("/*.", StringComparison.Ordinal) ? importAs[3..] : null;
		}
	}

	/// <summary>
	/// Search for the given UE type source name and bind/validate it to this verse type
	/// </summary>
	/// <param name="sourceSymbolTable">UE source name symbol table</param>
	/// <param name="package">Optional package.  If null, then an error will be generated.</param>
	/// <param name="ueSourceName">Name of the UE source type</param>
	public void BindToUEType(IUhtSourceSymbolTable sourceSymbolTable, UhtPackage? package, string ueSourceName)
	{
		const UhtFindOptions FindOptions = UhtFindOptions.SelfOnly | UhtFindOptions.Class | UhtFindOptions.ScriptStruct | UhtFindOptions.Enum;

		// Try to get the referenced type
		UhtType? ueType = null;
		if (package != null)
		{
			UhtTokenList tokens = UhtTokenList.FromQualifiedName(this, ueSourceName);
			ueType = sourceSymbolTable.FindType(null, package, FindOptions, tokens, null);
		}

		// If we couldn't find a UE type for the verse types
		if (ueType == null)
		{
			this.LogError($"Verse definition \"{Name}\" references the UE type \"{ueSourceName}\" that doesn't exist the module \"{Module.ShortName}\"");
			return;
		}

		UhtField? fieldObj = ueType as UhtField;
		if (fieldObj == null || !fieldObj.IsVerseField)
		{
			this.LogError($"Verse definition \"{Name}\" references the UE type \"{ueSourceName}\" that isn't a UCLASS, USTRUCT, or UENUM or isn't marked as a verse type");
			return;
		}

		// Set the field type for this verse type
		UEFieldType = fieldObj;

		// If we are to apply verse types to the UE types
		if (Module.ApplyVerseTypes)
		{
			UhtVerseTypeKind typeKind = TypeKind;

			fieldObj.VerseType = this;
			fieldObj.VerseName = Name;
			fieldObj.VerseModuleWithSlashes = this.Path;
			if (typeKind == UhtVerseTypeKind.RootModule)
			{
				((UhtClass)fieldObj).ClassExportFlags |= UhtClassExportFlags.VerseIsRootModule;
			}
			fieldObj.EngineName = GetVerseTypeEngineName(fieldObj);

			if (typeKind == UhtVerseTypeKind.Class || typeKind == UhtVerseTypeKind.Interface || typeKind == UhtVerseTypeKind.Struct ||
				typeKind == UhtVerseTypeKind.Module || typeKind == UhtVerseTypeKind.PackageModule || typeKind == UhtVerseTypeKind.RootModule)
			{
				fieldObj.MetaData.Add(UhtNames.DisplayName, Name);
			}

			foreach (UhtType child in fieldObj.Children)
			{
				if (child is UhtProperty property)
				{
					property.OnOwnersVerseEngineNameChanged();
				}
			}
		}

		// If we are to validate verse types against the UE types
		else if (Module.ValidateVerseTypes)
		{
			string modulePath = this.Path;
			if (!String.IsNullOrEmpty(fieldObj.VerseName) && !fieldObj.VerseName.Equals(Name, StringComparison.Ordinal))
			{
				this.LogError($"Verse definition \"{Name}\" references the UE type \"{ueSourceName}\" but it has the wrong verse name of \"{fieldObj.VerseName}\" instead of \"{Name}\"");
			}
			if (!String.IsNullOrEmpty(fieldObj.VerseModuleWithSlashes) && !fieldObj.VerseModuleWithSlashes.Equals(modulePath, StringComparison.Ordinal))
			{
				this.LogError($"Verse definition \"{Name}\" references the UE type \"{ueSourceName}\" but it has the wrong verse module of \"{fieldObj.VerseModuleWithSlashes}\" instead of \"{modulePath}\"");
			}
			if (fieldObj.VerseType != null)
			{
				//verseType.LogInfo($"Duplicate type match for \"{verseType.Name}\"");
			}
			fieldObj.VerseType = this;
			fieldObj.VerseModuleWithSlashes = modulePath;

			// Check the VerseIrRootModule flag
			bool hasIsRootModule = fieldObj is UhtClass classObj && classObj.ClassExportFlags.HasAnyFlags(UhtClassExportFlags.VerseIsRootModule);
			bool needsIsRootModule = TypeKind == UhtVerseTypeKind.RootModule;
			if (hasIsRootModule != needsIsRootModule)
			{
				fieldObj.LogError($"Root module flag differs between Verse definition \"{Name}\" and UE type \"{fieldObj.SourceName}\".  Get \"{hasIsRootModule}\" but expected \"{needsIsRootModule}\"");
			}

			// Generate the engine name.  Verse forces a 'E' prefix on enum names...
			string engineName = GetVerseTypeEngineName(fieldObj);
			if (!engineName.Equals(fieldObj.EngineName, StringComparison.Ordinal))
			{
				fieldObj.LogError($"Engine name differs between Verse definition \"{Name}\" and UE type \"{fieldObj.SourceName}\".  Got \"{fieldObj.EngineName}\" but expected \"{engineName}\"");
			}
		}
	}

	private string GetVerseTypeEngineName(UhtField fieldObj)
	{
		if (TypeKind == UhtVerseTypeKind.RootModule)
		{
			return "_Root";
		}

		string engineName = TypeKind == UhtVerseTypeKind.Enum ? $"E{Name}" : Name;
		if (!String.IsNullOrEmpty(fieldObj.VerseModuleWithUnderscores))
		{
			engineName = $"{fieldObj.VerseModuleWithUnderscores}_{engineName}";
		}
		return engineName;
	}

	/// <summary>
	/// Resolve the binding for just this type
	/// </summary>
	/// <param name="sourceSymbolTable">UE source name symbol table</param>
	/// <param name="verseSymbolTable">UE verse symbol table</param>
	/// <param name="package">Optional package.  If null, then an error will be generated.</param>
	protected virtual void ResolveTypeSpecificBindings(IUhtSourceSymbolTable sourceSymbolTable, IUhtVerseSymbolTable verseSymbolTable, UhtPackage? package)
	{
		string? ueSourceName = GetUEBindingSourceName();
		if (ueSourceName != null)
		{
			BindToUEType(sourceSymbolTable, package, ueSourceName);
		}

		// This will only add types that can be found (i.e. a UhtVerseFindOptions if not None)
		NameIndex = verseSymbolTable.AddName(Name);
		verseSymbolTable.AddType(this, NameIndex);
	}

	/// <summary>
	/// Resolve the binding for this type and all children
	/// </summary>
	/// <param name="sourceSymbolTable">UE source name symbol table</param>
	/// <param name="verseSymbolTable">UE verse symbol table</param>
	/// <param name="package">Optional package.  If null, then an error will be generated.</param>
	public void ResolveBindings(IUhtSourceSymbolTable sourceSymbolTable, IUhtVerseSymbolTable verseSymbolTable, UhtPackage? package)
	{
		ResolveTypeSpecificBindings(sourceSymbolTable, verseSymbolTable, package);

		foreach (UhtVerseType child in Children)
		{
			child.ResolveBindings(sourceSymbolTable, verseSymbolTable, package);
		}
	}
	#endregion

	#region UE type validation

	/// <summary>
	/// Return the text of how the given verse type should appear in UHT header files.
	/// </summary>
	/// <returns>UHT header file representation</returns>
	/// <exception cref="NotImplementedException"></exception>
	public virtual string GetUHTDeclaration()
	{
		throw new NotImplementedException();
	}

	/// <summary>
	/// Validate that all data elements that should have a associated property actually have that property
	/// </summary>
	/// <param name="structObj">Structure being verified</param>
	/// <param name="resolvables">Collection of properties needing to be resolved.</param>
	/// <exception cref="UhtException"></exception>
	public virtual void ValidateMemberProperties(UhtStruct structObj, UhtResolvableTypes<UhtProperty, UhtVerseData> resolvables)
	{
		foreach (UhtVerseType verseChild in Children)
		{
			if (verseChild is UhtVerseData verseData)
			{
				// Data that isn't exported to C++, including data with accessors, doesn't have a C++ declaration
				if (!verseData.IsExported)
				{
					continue;
				}

				// Data without a type (Name := Value) is either a type alias, which VNI doesn't export, or a constant with an
				// inferred type, which can't be determined without analyzing the value
				if (verseData.Type == null && verseData.Value != null)
				{
					continue;
				}

				// If the data doesn't have a property, then signal the error.
				// This should have already been handled, but just in case, generate an error.
				if (verseData.Property == null)
				{
					if (verseData.Type == null)
					{
						verseData.LogError($"Verse data definition \"{verseData.Name}\" does not have a type");
					}
					else
					{
						verseData.LogError($"Verse data definition \"{verseData.Name}\" failed to create a property");
					}
					continue;
				}

				// We don't generate an error if the property can't be found.  The error will be generated by the caller
				// in UhtStruct
				UhtProperty? property = FindBoundVerseProperty(resolvables, verseData);
				resolvables.AddResolution(property, verseData);
				if (property != null && !verseData.Property.IsExpectedProperty(property))
				{
					structObj.LogError($"The Verse {TypeKind.Name} '{Name}' defines the member '{verseData.Name}' but appears to be incorrect.  Expected the following code: {verseData.GetUHTDeclaration()}");
					continue;
				}
			}
		}
	}

	private static UhtProperty? FindBoundVerseProperty(UhtResolvableTypes<UhtProperty, UhtVerseData> resolvables, UhtVerseData data)
	{
		UhtValueFastList<UhtProperty> properties = resolvables.FindCppType(data.Name);

		if (properties.Count == 0 && data.Property is UhtVerseBoolProperty)
		{
			properties = resolvables.FindCppType($"b{data.Name}");
		}

		if (properties.Count == 0 && !data.IsNative)
		{
			properties = resolvables.FindCppType($"{UhtNames.VerseNotNativePrefix}{data.Name}");
		}
		return properties.Count == 1 ? properties[0] : null;
	}

	/// <summary>
	/// Validate that all the verse functions match a function UE type
	/// </summary>
	/// <param name="classObj">Class being verified</param>
	/// <param name="resolvables">Collection of C++ functions that can be resolved</param>
	/// <exception cref="UhtException"></exception>
	public virtual void ValidateFunctions(UhtClass classObj, UhtResolvableTypes<UhtFunction, UhtVerseFunction> resolvables)
	{
		foreach (UhtVerseType verseChild in Children)
		{
			if (verseChild is UhtVerseFunction verseFunction)
			{
				if (!verseFunction.IsExported)
				{
					continue;
				}

				UhtResolvedType<UhtFunction> resolved = FindBoundVerseFunction(resolvables, verseFunction);
				resolvables.AddResolution(resolved.Matches.Count == 1 ? resolved.Matches[0] : null, verseFunction);

				if (resolved.Matches.Count == 1)
				{
					// we have a match
				}
				else if (resolved.Matches.Count == 0)
				{
					using Lock.Scope scope = Session.MessageLock.EnterScope();
					if (resolved.Mismatches.Count > 0)
					{
						foreach ((UhtFunction function, string reason) in resolved.Mismatches)
						{
							function.LogError($"Failed to match with C++ function because {reason}");
						}
					}
					verseFunction.LogError($"Unable to find a match for verse function '{verseFunction.Name}'.  Expected the following code: " +
						GetExpectedMemberFunctionDeclaration(verseFunction));
				}
				else
				{
					using Lock.Scope scope = Session.MessageLock.EnterScope();
					foreach (UhtFunction function in resolved.Matches)
					{
						function.LogError($"Matched with function '{verseFunction.Name}'");
					}
					verseFunction.LogError($"Multiple possibilities looking for a match for '{verseFunction.Name}'.  Expected the following code: " +
						GetExpectedMemberFunctionDeclaration(verseFunction));
				}
			}
		}
	}

	private static UhtResolvedType<UhtFunction> FindBoundVerseFunction(UhtResolvableTypes<UhtFunction, UhtVerseFunction> resolvables, UhtVerseFunction verseFunction)
	{
		UhtResolvedType<UhtFunction> resolved = new();

		// Get the list of functions in the C++ implementation.  If there are no possible matches, then just return
		UhtValueFastList<UhtFunction> matchingFunctions = resolvables.FindCppType(verseFunction.OpName);
		if (matchingFunctions.Count == 0)
		{
			return resolved;
		}

		// Loop through the candidates looking for a match
		foreach (UhtFunction function in matchingFunctions)
		{
			if (verseFunction.IsMatchingFunction(function, out string? mismatchReason))
			{
				resolved.AddMatch(function);
			}
			else
			{
				resolved.AddMismatch(function, mismatchReason);
			}
		}
		return resolved;
	}

	/// <summary>
	/// Return the C++ declaration VNI generates for a native function (see the UHT_Sample headers generated by VNI and
	/// FNativeInterfaceWriter::WriteFunctionReturn and WriteFunctionDeclNameAndArgs)
	/// </summary>
	/// <param name="verseFunction">Verse function</param>
	/// <returns>Expected declaration</returns>
	private static string GetExpectedMemberFunctionDeclaration(UhtVerseFunction verseFunction)
	{
		using BorrowStringBuilder borrow = new(StringBuilderCache.Small);
		StringBuilder builder = borrow.StringBuilder;

		// Always use the base overridden function for the signature
		UhtVerseFunction baseFunction = verseFunction.BaseOverriddenDefinition as UhtVerseFunction ?? verseFunction;
		UhtVerseEffects effects = baseFunction.Effects;
		bool isSuspends = effects.HasAnyFlags(UhtVerseEffects.Suspends);
		bool isOverride = verseFunction.OverriddenDefinition != null || verseFunction.TypeFlags.HasAnyFlags(UhtVerseTypeFlags.Override);
		bool isNoRollback = effects.ToEffectSet(UhtVerseEffectSet.FunctionDefault)?.HasAnyFlags(UhtVerseEffectSet.NoRollback) ?? false;
		bool isInterface = verseFunction.Outer is UhtVerseClass { ClassKind: UhtVerseClassKind.Interface };
		bool isMember = verseFunction.Outer is UhtVerseClass;
		bool isNativeCallable = verseFunction.TypeFlags.HasAnyFlags(UhtVerseTypeFlags.NativeCallable);

		// The result of failable functions is an option.  The value of a void result is EVerseTrue (?void is TOptional<EVerseTrue>).
		bool isDecides = effects.HasAnyFlags(UhtVerseEffects.Decides);
		string resultType = verseFunction.ReturnProperty != null ? $"{verseFunction.ReturnProperty.CppType}" : "void";
		if (isDecides)
		{
			resultType = verseFunction.ReturnProperty != null ? $"TOptional<{resultType}>" : "TOptional<EVerseTrue>";
		}
		bool isIncompleteResult = !isSuspends && verseFunction.ReturnProperty != null && verseFunction.ReturnProperty.IsIncompleteType;

		builder.Append(Environment.NewLine);
		builder.Append($"\tUFUNCTION(Verse = ({(isNativeCallable ? "native_callable" : "verse_callable")}");
		if (isDecides)
		{
			builder.Append(", decides");
		}
		if (isOverride)
		{
			builder.Append(", override");
		}
		if (isNoRollback)
		{
			builder.Append(", no_rollback");
		}
		builder.Append($")){Environment.NewLine}\t");

		if (isInterface)
		{
			builder.Append("virtual ");
		}
		else if (!isMember || verseFunction.IsExtensionMethod)
		{
			builder.Append("static ");
		}
		builder.Append(isSuspends ? "FVerseResult" : isIncompleteResult ? "EVerseNativeCallResult" : resultType);
		builder.Append($" {baseFunction.CppFunctionName}(");

		UhtFirstAppend firstAppend = new(builder);
		if (isSuspends)
		{
			builder.Append($"TVerseCall<{resultType}> Call");
			firstAppend.AppendNotFirst(", ");
		}
		// Like VNI, tuple patterns are flattened into their elements
		IReadOnlyList<UhtVerseParameter> cppParameters = verseFunction.CppParameters;
		IReadOnlyList<UhtVerseParameter> declaredParameters = baseFunction.CppParameters;
		for (int index = 0; index < cppParameters.Count; index++)
		{
			UhtVerseProperty parameterProperty = cppParameters[index].Property!;
			UhtVerseParameter? declaredParameter = index < declaredParameters.Count ? declaredParameters[index] : null;
			string parameterName = declaredParameter?.Name ?? $"Param{index}";
			firstAppend.AppendNotFirst(", ");

			// Like VNI (WriteFunctionDeclNameAndArgs), named parameters and parameters with a default value are marked
			if (declaredParameter != null && (declaredParameter.IsNamed || declaredParameter.DefaultValue != null))
			{
				string specifiers = (declaredParameter.DefaultValue != null, declaredParameter.IsNamed) switch
				{
					(true, true) => "hasdefault, named",
					(true, false) => "hasdefault",
					_ => "named",
				};
				builder.Append($"UPARAM(Verse = ({specifiers})) ");
			}
			builder.Append($"{parameterProperty.CppType}");
			if (parameterProperty.IsPassedByConstReference)
			{
				builder.Append(" const&");
			}
			builder.Append(' ').Append(parameterName);
		}
		if (isIncompleteResult)
		{
			firstAppend.AppendNotFirst(", ");
			builder.Append(resultType).Append("& Result");
		}
		builder.Append(')');

		if (isInterface)
		{
			builder.Append(" = 0");
		}
		builder.Append(';');

		if (!isInterface && !isSuspends && isMember && !verseFunction.IsExtensionMethod)
		{
			builder.Append(" // const?");
		}
		builder.Append($"{Environment.NewLine}");
		return builder.ToString();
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
			builder.Append(" qualifier=").Append(Qualifier);
		}
		if (AccessLevel != UhtVerseAccessLevel.Default)
		{
			builder.Append(" access=").Append(AccessLevel);
			if (ScopedAccessArgument != null)
			{
				builder.Append('{').Append(ScopedAccessArgument).Append('}');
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
				builder.Append(' ').Append(specifier);
			}
		}
		foreach (UhtVerseAttribute attribute in Attributes)
		{
			if (!attribute.Name.Equals("doc", StringComparison.Ordinal))
			{
				builder.Append(' ').Append(attribute);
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
		builder.Append(' ', indent * 2).Append(EngineTypeName).Append(' ').Append(Name);
		builder.Append(" (line ").Append(LineNumber).Append(')');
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
		/// Return the path to the definition without the definition name itself
		/// </summary>
		public string Path => definition.Outer != null ? definition.Outer.GetPath(UhtVersePathSettings.WithPackageModulesAndSlashes) : "";

		/// <summary>
		/// Return the full path including the name of the definition
		/// </summary>
		public string FullPath => definition.GetPath(UhtVersePathSettings.WithPackageModulesAndSlashes);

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
