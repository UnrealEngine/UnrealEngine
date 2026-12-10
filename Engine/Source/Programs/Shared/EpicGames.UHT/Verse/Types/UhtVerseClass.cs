// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Text;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Utils;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Kind of class like definition
/// </summary>
public enum UhtVerseClassKind
{

	/// <summary>
	/// class
	/// </summary>
	Class,

	/// <summary>
	/// struct
	/// </summary>
	Struct,

	/// <summary>
	/// interface
	/// </summary>
	Interface,

	/// <summary>
	/// union
	/// </summary>
	Union,
}

/// <summary>
/// Verse class, struct, interface, or union definition
/// </summary>
/// <remarks>
/// Construct a new class
/// </remarks>
public sealed class UhtVerseClass : UhtVerseType
{
	private IReadOnlyList<UhtVerseClass>? _resolvedBases = null;

	/// <summary>
	/// Index of the verse class.  This is unique
	/// </summary>
	public int VerseClassIndex { get; }

	/// <summary>
	/// Kind of class
	/// </summary>
	public UhtVerseClassKind ClassKind { get; }

	/// <summary>
	/// Specifiers on the class macro (class&lt;abstract&gt;)
	/// </summary>
	public List<UhtVerseSpecifier> MacroSpecifiers { get; } = [];

	/// <summary>
	/// Super class and interfaces (class(base, interface))
	/// </summary>
	public List<UhtVerseExpression> Bases { get; } = [];

	/// <summary>
	/// The super class and interfaces named referenced in the bases.  This list isn't populated until bases are resolved.
	/// </summary>
	public IReadOnlyList<UhtVerseClass> ResolvedBases => _resolvedBases ?? [];

	/// <summary>
	/// Type parameters of parametric types (name(t:type) := class)
	/// </summary>
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Usage", "CA2227:Collection properties should be read only", Justification = "Takes the parsed parameter list, and stays null for a class that isn't parametric")]
	public List<UhtVerseParameter>? TypeParameters { get; set; } = null;

	/// <summary>
	/// Effects of the class constructor set by macro specifiers (struct&lt;computes&gt;)
	/// </summary>
	public UhtVerseEffects ConstructorEffects { get; set; } = UhtVerseEffects.None;

	/// <summary>
	/// Access level of the class constructor set by macro specifiers (class&lt;internal&gt;)
	/// </summary>
	public UhtVerseAccessLevel ConstructorAccessLevel { get; set; } = UhtVerseAccessLevel.Default;

	/// <inheritdoc/>
	public override UhtVerseTypeKind TypeKind => ClassKind switch
	{
		UhtVerseClassKind.Struct => UhtVerseTypeKind.Struct,
		UhtVerseClassKind.Interface => UhtVerseTypeKind.Interface,
		UhtVerseClassKind.Union => UhtVerseTypeKind.Union,
		UhtVerseClassKind.Class => UhtVerseTypeKind.Class,
		_ => throw new NotImplementedException("Unexpected class kind"),
	};

	/// <summary>
	/// Construct a new instance
	/// </summary>
	/// <param name="outer">Containing type</param>
	/// <param name="name">Name of the class</param>
	/// <param name="lineNumber">Line number</param>
	/// <param name="classKind">Kind of class</param>
	public UhtVerseClass(UhtVerseType outer, string name, int lineNumber, UhtVerseClassKind classKind) : base(outer, name, lineNumber)
	{
		ClassKind = classKind;
		VerseClassIndex = Session.GetNextVerseClassIndex();
	}

	/// <inheritdoc/>
	protected override UhtVerseFindAliasResult FindAliasInternal(string name, int nameIndex)
	{
		if (TypeParameters != null)
		{
			foreach (UhtVerseParameter parameter in TypeParameters)
			{
				if (parameter.NameIndex == nameIndex && parameter.Type != null)
				{
					return new(parameter, parameter.Type.Value);
				}
			}
		}
		return new();
	}

	#region Inheritance support
	/// <summary>
	/// Enumerate all the super classes and interfaces of the class, nearest first.  Each class is returned once.
	/// </summary>
	public IEnumerable<UhtVerseClass> Ancestors
	{
		get
		{
			HashSet<UhtVerseClass> visited = [this];
			Queue<UhtVerseClass> pending = new(ResolvedBases);
			while (pending.TryDequeue(out UhtVerseClass? ancestor))
			{
				if (visited.Add(ancestor))
				{
					yield return ancestor;
					foreach (UhtVerseClass baseClass in ancestor.ResolvedBases)
					{
						pending.Enqueue(baseClass);
					}
				}
			}
		}
	}

	/// <summary>
	/// Find the inherited members with the given name.  Like FindInstanceMember in the uLang compiler, a member that is
	/// overridden by another inherited member is not returned, so only the most derived definitions are returned.
	/// </summary>
	/// <param name="nameIndex">Name index of the member</param>
	/// <returns>The inherited members</returns>
	public List<T> FindInheritedMembers<T>(int nameIndex) where T : UhtVerseType
	{
		List<T> members = [];
		foreach (UhtVerseClass ancestor in Ancestors)
		{
			foreach (UhtVerseType child in ancestor.Children)
			{
				if (child is T childOfType && child.NameIndex == nameIndex)
				{
					members.Add(childOfType);
				}
			}
		}

		// Remove any member that is overridden by another member
		if (members.Count > 1)
		{
			HashSet<UhtVerseType> overridden = [];
			foreach (UhtVerseType member in members)
			{
				for (UhtVerseType? definition = member.OverriddenDefinition; definition != null && overridden.Add(definition); definition = definition.OverriddenDefinition)
				{
				}
			}
			members.RemoveAll(overridden.Contains);
		}
		return members;
	}
	#endregion

	#region Type resolution
	/// <inheritdoc/>
	protected override void ResolveSelf(UhtResolvePhase phase)
	{
		base.ResolveSelf(phase);

		switch (phase)
		{
			case UhtResolvePhase.Bind:
				BindBases();
				break;
		}
	}

	/// <summary>
	/// Bind the classes and interfaces named in the class header
	/// </summary>
	private void BindBases()
	{
		if (Module.EnableVerseParser)
		{
			// The bases are named in the class header, so they are resolved in the scope containing the class
			const UhtVerseFindOptions FindOptions = UhtVerseFindOptions.Class | UhtVerseFindOptions.Struct | UhtVerseFindOptions.Interface;
			IUhtReadOnlyVerseSymbolTable verseSymbolTable = Session.VerseSymbolTable;
			List<UhtVerseClass> bases = [];
			UhtVerseType scope = Outer ?? this;
			foreach (UhtVerseExpression baseExpression in Bases)
			{
				UhtVerseClass? verseClass = (UhtVerseClass?)verseSymbolTable.FindType(scope, FindOptions, baseExpression.Text.ToString(), this);
				if (verseClass != null && verseClass != this && !bases.Contains(verseClass))
				{
					bases.Add(verseClass);
				}
			}
			_resolvedBases = bases;
		}
	}

	/// <inheritdoc/>
	protected override void ResolveSuper(UhtResolvePhase phase)
	{
		base.ResolveSuper(phase);

		// Make sure the bases are fully resolved.
		foreach (UhtVerseType baseType in ResolvedBases)
		{
			baseType.Resolve(phase);
		}
	}
	#endregion

	#region UE type binding support
	/// <inheritdoc/>
	public override UhtVerseBinding GetUEBinding()
	{
		UhtVerseBinding binding = base.GetUEBinding();
		if (binding.Type == UhtVerseBindingType.Verse)
		{
			// Interface names in UHT need to have the U prefix since the ueSourceName is the name of the proxy interface and
			// not the actual UE name.
			if (ClassKind == UhtVerseClassKind.Interface)
			{
				binding = UhtVerseBinding.MakeVerse(binding.SourceName.PrefixQualifiedCppName('U'));
			}
		}
		return binding;
	}

	/// <summary>
	/// Return a default source name for this type
	/// </summary>
	/// <returns>A full path for the source name</returns>
	public override UhtVerseBinding GetDefaultUEBinding()
	{
		return UhtVerseBinding.MakeVerse(TypeKind == UhtVerseTypeKind.Interface ? $"verse::U{Name}" : $"verse::{Name}");
	}

	/// <inheritdoc/>
	public override void PopulateSymbolTable(IUhtVerseSymbolTable verseSymbolTable)
	{
		base.PopulateSymbolTable(verseSymbolTable);

		// Add the type parameter names to the name table for faster lookup
		if (TypeParameters != null)
		{
			foreach (UhtVerseParameter parameter in TypeParameters)
			{
				if (!String.IsNullOrEmpty(parameter.Name))
				{
					parameter.NameIndex = verseSymbolTable.AddName(parameter.Name);
				}
			}
		}
	}
	#endregion

	#region UE type validation
	/// <summary>
	/// Return the C++ declaration VNI generates for a native class, struct, or interface (see the UHT_Sample headers generated
	/// by VNI and FNativeInterfaceWriter::WriteClass and WriteInterface).  Unions aren't supported.
	/// </summary>
	/// <returns>Expected declaration</returns>
	public override string GetCppDeclaration()
	{
		return GetCppDeclarationForClass(this);
	}

	/// <summary>
	/// Return the C++ declaration VNI generates for a native class, struct, interface, or module (see the UHT_Sample headers generated
	/// by VNI and FNativeInterfaceWriter::WriteClass, WriteInterface, WriteModuleClass).  Unions aren't supported.
	/// </summary>
	/// <returns>Expected declaration</returns>
	public static string GetCppDeclarationForClass(UhtVerseType type)
	{
		UhtVerseClass? asClass = type as UhtVerseClass;
		if (asClass != null && asClass.ClassKind == UhtVerseClassKind.Union)
		{
			return ""; // We just don't support unions.  This return is perfectly ok
		}

		using BorrowStringBuilder borrow = new(StringBuilderCache.Small);
		StringBuilder builder = borrow.StringBuilder;
		string newLine = Environment.NewLine;

		string ueSourceName = type.GetUEBindingOrDefault().SourceName;
		ReadOnlySpan<char> cppNamespace = ueSourceName.ExtractNamespaceFromQualifiedCppName().TrimStart("::");
		ReadOnlySpan<char> cppName = ueSourceName.ExtractNameFromQualifiedCppName();
		builder.Append(newLine);
		if (cppNamespace.Length > 0)
		{
			builder.Append($"namespace {cppNamespace}{newLine}{{{newLine}");
		}

		string ueVerseSourceName = type.TypeKind == UhtVerseTypeKind.Interface ? ueSourceName.RemovePrefixedQualifiedCppName() : ueSourceName;
		builder.Append($"// Add @cpp_name(\"{ueVerseSourceName}\") to the verse declaration{newLine}");

		switch (type.TypeKind)
		{
			case UhtVerseTypeKind.Interface:
				// The UInterface declares the type and the IInterface declares the members
				builder.Append($"UINTERFACE({GetUhtSpecifiers(type)}){newLine}class {cppName} : public UInterface");
				AppendSuperInterfaces(type, builder);
				builder.Append($"{newLine}{{{newLine}\tGENERATED_BODY(){newLine}}};{newLine}{newLine}");
				builder.Append($"class I{cppName[1..]} : public IInterface");
				break;

			case UhtVerseTypeKind.Struct:
				builder.Append($"USTRUCT({GetUhtSpecifiers(type)}){newLine}struct {cppName}");
				AppendSuperInterfaces(type, builder);
				break;

			case UhtVerseTypeKind.Class:
				UhtVerseClass? superClass = null;
				foreach (UhtVerseClass baseClass in asClass!.ResolvedBases)
				{
					if (baseClass.ClassKind != UhtVerseClassKind.Interface)
					{
						superClass = baseClass;
						break;
					}
				}
				ReadOnlySpan<char> superName = superClass != null ? superClass.GetUEBindingOrDefault().SourceName : "UObject";
				builder.Append($"UCLASS({GetUhtSpecifiers(type)}){newLine}class {cppName} : public {superName}");
				AppendSuperInterfaces(type, builder);
				break;

			case UhtVerseTypeKind.Module:
			case UhtVerseTypeKind.PackageModule:
			case UhtVerseTypeKind.RootModule:
				builder.Append($"VMODULE({GetUhtSpecifiers(type)}){newLine}class {cppName} : public UObject");
				break;
		}

		builder.Append($"{newLine}{{{newLine}\tGENERATED_BODY(){newLine}");
		AppendMemberDeclarations(type, builder);
		builder.Append($"}};{newLine}");
		if (cppNamespace.Length > 0)
		{
			builder.Append($"}} // namespace {cppNamespace}{newLine}");
		}
		return builder.ToString();
	}

	/// <summary>
	/// Return the specifiers of the UCLASS, USTRUCT, or UINTERFACE macro (FUhtSpecifiers), i.e.
	/// abstract, MinimalAPI, Verse = (persona_constructible, name = "my_class", module = "my_module").  The specifiers
	/// generated from attributes, such as tool tips, are not included.
	/// </summary>
	private static string GetUhtSpecifiers(UhtVerseType type)
	{
		List<string> specifiers = [];
		List<string> verseSpecifiers = [];
		if (type is UhtVerseClass verseClass)
		{
			if (verseClass.ClassKind == UhtVerseClassKind.Class)
			{
				if (verseClass.TypeFlags.HasAnyFlags(UhtVerseTypeFlags.Abstract))
				{
					specifiers.Add("abstract");
				}
				specifiers.Add("MinimalAPI");
			}

			if (verseClass.ClassKind == UhtVerseClassKind.Struct && verseClass.IsPersonaConstructible)
			{
				verseSpecifiers.Add("persona_constructible");
			}
		}
		else if (type is UhtVerseModule verseModule)
		{
			foreach (UhtVerseModulePart part in verseModule.Parts)
			{
				if (part.ModuleKind == UhtVerseModuleKind.RootModule)
				{
					verseSpecifiers.Add("is_root");
					break;
				}
			}
			verseSpecifiers.Add($"name = \"{verseModule.Name}\"");
		}

		if (verseSpecifiers.Count == 0)
		{
			specifiers.Add("Verse");
		}
		else
		{
			specifiers.Add($"Verse = ({String.Join(", ", verseSpecifiers)})");
		}
		return String.Join(", ", specifiers);
	}

	/// <summary>
	/// True if a struct can be constructed from a persona (CClass::IsPersonaConstructible).  The struct must not be abstract
	/// or parametric, and the constructor and all data members must be public.
	/// </summary>
	private bool IsPersonaConstructible
	{
		get
		{
			if (TypeFlags.HasAnyFlags(UhtVerseTypeFlags.Abstract) || TypeParameters != null ||
				(ConstructorAccessLevel != UhtVerseAccessLevel.Default && ConstructorAccessLevel != UhtVerseAccessLevel.Public))
			{
				return false;
			}
			foreach (UhtVerseType child in Children)
			{
				if (child is UhtVerseData && GetEffectiveMemberAccessLevel(child) != UhtVerseAccessLevel.Public)
				{
					return false;
				}
			}
			return true;
		}
	}

	/// <summary>
	/// Return the access level of a member, including the default when the member doesn't specify one.  Like the compiler
	/// (CClass::GetDefaultDefinitionAccessLevel), the members of a struct default to public in packages targeting Verse
	/// version 1 (StructFieldsMustBePublic) or later.  UHT doesn't know the Verse version of the package, so the default
	/// version (Verse::Version::Default, which is version 1) is assumed.  Other members default to internal.
	/// </summary>
	/// <param name="member">Member of this type</param>
	/// <returns>Effective access level</returns>
	private UhtVerseAccessLevel GetEffectiveMemberAccessLevel(UhtVerseType member)
	{
		if (member.AccessLevel != UhtVerseAccessLevel.Default)
		{
			return member.AccessLevel;
		}
		return ClassKind == UhtVerseClassKind.Struct ? UhtVerseAccessLevel.Public : UhtVerseAccessLevel.Default;
	}

	/// <summary>
	/// Append the interfaces the type directly inherits (FNativeInterfaceWriter::WriteInterfaces), i.e.
	/// VINTERFACES(verse::Iawaitable, verse::Ilistenable)
	/// </summary>
	private static void AppendSuperInterfaces(UhtVerseType type, StringBuilder builder)
	{
		if (type is UhtVerseClass verseClass)
		{
			bool hasInterfaces = false;
			foreach (UhtVerseClass baseClass in verseClass.ResolvedBases)
			{
				if (baseClass.ClassKind == UhtVerseClassKind.Interface)
				{
					ReadOnlySpan<char> baseInterface = baseClass.GetUEBindingOrDefault().SourceName.ReplacePrefixedQualifiedCppName('I');
					builder.Append($"{(hasInterfaces ? ", " : " VINTERFACES(")}{baseInterface}");
					hasInterfaces = true;
				}
			}
			if (hasInterfaces)
			{
				builder.Append(')');
			}
		}
	}

	/// <summary>
	/// Append the declarations of the members exported to C++ (FNativeInterfaceWriter::WriteUhtBlocks).  Native data and the
	/// functions are public, and the data that only exists in Verse is private.
	/// </summary>
	private static void AppendMemberDeclarations(UhtVerseType type, StringBuilder builder)
	{
		List<string> publicDeclarations = [];
		List<string> functionDeclarations = [];
		List<string> privateDeclarations = [];
		foreach (UhtVerseType child in type.Members)
		{
			switch (child)
			{
				case UhtVerseData data when data.IsExported:
					(data.IsNative ? publicDeclarations : privateDeclarations).Add(data.GetCppDeclaration());
					break;

				case UhtVerseFunction function when function.IsExported:
					functionDeclarations.Add(function.GetCppDeclaration());
					break;
			}
		}

		if (publicDeclarations.Count > 0 || functionDeclarations.Count > 0)
		{
			builder.Append($"{Environment.NewLine}public:");
			publicDeclarations.ForEach(x => builder.Append(x));
			functionDeclarations.ForEach(x => builder.Append(x));
		}
		if (privateDeclarations.Count > 0)
		{
			builder.Append($"{Environment.NewLine}private:");
			privateDeclarations.ForEach(x => builder.Append(x));
		}
	}
	#endregion

	#region Diagnostics support
	/// <inheritdoc/>
	protected override void AppendDetails(StringBuilder builder)
	{
		base.AppendDetails(builder);
		if (TypeParameters != null)
		{
			builder.Append(" params=(").AppendJoin(", ", TypeParameters).Append(')');
		}
		if (Bases.Count > 0)
		{
			builder.Append(" bases=(").AppendJoin(", ", Bases).Append(')');
		}
		if (ConstructorEffects != UhtVerseEffects.None)
		{
			builder.Append(" ctoreffects=").Append(ConstructorEffects.ToString().Replace(" ", "", System.StringComparison.Ordinal));
		}
		if (ConstructorAccessLevel != UhtVerseAccessLevel.Default)
		{
			builder.Append($" ctoraccess={ConstructorAccessLevel}");
		}
		foreach (UhtVerseSpecifier specifier in MacroSpecifiers)
		{
			if (!specifier.IsKnown)
			{
				builder.Append($" macro{specifier}");
			}
		}
	}
	#endregion
}
