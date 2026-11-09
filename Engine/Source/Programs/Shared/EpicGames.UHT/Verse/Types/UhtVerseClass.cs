// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Text;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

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
	public override void BindSuperAndBases()
	{
		base.BindSuperAndBases();

		if (Module.ApplyVerseTypes || Module.ValidateVerseTypes)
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
	public override string? GetUEBindingSourceName()
	{
		string? ueSourceName = base.GetUEBindingSourceName();
		if (ueSourceName != null)
		{
			// Interface names in UHT need to have the U prefix since the ueSourceName is the name of the proxy interface and
			// not the actual UE name.
			if (ClassKind == UhtVerseClassKind.Interface)
			{
				ReadOnlySpan<char> span = ueSourceName.AsSpan();
				int namespaceSeparator = span.LastIndexOf("::");
				namespaceSeparator = namespaceSeparator < 0 ? 0 : namespaceSeparator + 2;
				ueSourceName = $"{span[..namespaceSeparator]}U{span[namespaceSeparator..]}";
			}
		}
		return ueSourceName;
	}

	/// <inheritdoc/>
	protected override void ResolveTypeSpecificBindings(IUhtSourceSymbolTable sourceSymbolTable, IUhtVerseSymbolTable verseSymbolTable, UhtPackage? package)
	{
		base.ResolveTypeSpecificBindings(sourceSymbolTable, verseSymbolTable, package);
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
			builder.Append(" ctoraccess=").Append(ConstructorAccessLevel);
		}
		foreach (UhtVerseSpecifier specifier in MacroSpecifiers)
		{
			if (!specifier.IsKnown)
			{
				builder.Append(" macro").Append(specifier);
			}
		}
	}
	#endregion
}
