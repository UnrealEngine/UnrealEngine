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
/// <param name="outer">Containing type</param>
/// <param name="name">Name of the class</param>
/// <param name="lineNumber">Line number</param>
/// <param name="classKind">Kind of class</param>
public sealed class UhtVerseClass(UhtVerseType outer, string name, int lineNumber, UhtVerseClassKind classKind) : UhtVerseType(outer, name, lineNumber)
{
	private IReadOnlyList<UhtVerseClass>? _resolvedBases = null;

	/// <summary>
	/// Kind of class
	/// </summary>
	public UhtVerseClassKind ClassKind { get; } = classKind;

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

	/// <inheritdoc/>
	protected override void BindBasesSelf(IUhtReadOnlyVerseSymbolTable verseSymbolTable)
	{
		base.BindBasesSelf(verseSymbolTable);

		if (Module.ApplyVerseTypes || Module.ValidateVerseTypes)
		{
			// The bases are named in the class header, so they are resolved in the scope containing the class
			List<UhtVerseClass> bases = [];
			UhtVerseType scope = Outer ?? this;
			foreach (UhtVerseExpression baseExpression in Bases)
			{
				UhtVerseClass? verseClass = (UhtVerseClass?)Session.VerseSymbolTable.FindType(scope, UhtVerseFindOptions.Class | UhtVerseFindOptions.Struct | UhtVerseFindOptions.Interface, baseExpression.Text.ToString(), this);
				if (verseClass != null && verseClass != this && !bases.Contains(verseClass))
				{
					bases.Add(verseClass);
				}
			}
			_resolvedBases = bases;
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
