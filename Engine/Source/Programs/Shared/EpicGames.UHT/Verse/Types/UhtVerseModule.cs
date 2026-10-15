// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Text;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Defines the type of modulePart
/// </summary>
public enum UhtVerseModuleKind
{
	/// <summary>The root modulePart common to all scripts in the modulePart</summary>
	RootModule,

	/// <summary>The package modulePart common to all scripts within a given .vmodule/directory modulePart for a script</summary>
	PackageModule,

	/// <summary>Module</summary>
	Module,
}

/// <summary>
/// Common definition for both Verse modules and Verse modulePart parts
/// </summary>
public abstract class UhtVerseModuleBase : UhtVerseType
{
	/// <summary>
	/// Type of modulePart
	/// </summary>
	public UhtVerseModuleKind ModuleKind { get; }

	/// <inheritdoc/>
	public override UhtVerseTypeKind TypeKind => ModuleKind switch
	{
		UhtVerseModuleKind.RootModule => UhtVerseTypeKind.RootModule,
		UhtVerseModuleKind.PackageModule => UhtVerseTypeKind.PackageModule,
		UhtVerseModuleKind.Module => UhtVerseTypeKind.Module,
		_ => throw new NotImplementedException("Unexpected Verse modulePart kind")
	};

	/// <summary>
	/// Construct a root modulePart for a source file
	/// </summary>
	/// <param name="sourceFile">Source file being parsed</param>
	protected UhtVerseModuleBase(UhtVerseSourceFile sourceFile) : base(sourceFile)
	{
		ModuleKind = UhtVerseModuleKind.RootModule;
	}

	/// <summary>
	/// Construct a new child instance of a modulePart
	/// </summary>
	/// <param name="outer">Containing type</param>
	/// <param name="name">Name of the modulePart</param>
	protected UhtVerseModuleBase(UhtVerseType outer, string name) : base(outer, name, 1)
	{
		ModuleKind = UhtVerseModuleKind.PackageModule;
	}

	/// <summary>
	/// Construct a new child instance of a modulePart
	/// </summary>
	/// <param name="moduleKind">Type of modulePart being constructed</param>
	/// <param name="outer">Containing type</param>
	/// <param name="name">Name of the modulePart</param>
	/// <param name="lineNumber">Line number</param>
	protected UhtVerseModuleBase(UhtVerseModuleKind moduleKind, UhtVerseType outer, string name, int lineNumber) : base(outer, name, lineNumber)
	{
		ModuleKind = moduleKind;
	}
}

/// <summary>
/// Collection of all the different parts that make up a modulePart.  For a given UE modulePart,
/// the UhtVerseModuleParts are parse time and not unique.  The UhtVerseModules are unique.
/// </summary>
public sealed class UhtVerseModule : UhtVerseModuleBase
{

	/// <summary>
	/// Collection of all the parts contained within this modulePart
	/// </summary>
	public List<UhtVerseModulePart> Parts { get; } = [];

	/// <summary>
	/// Construct a root modulePart for a source file
	/// </summary>
	/// <param name="sourceFile">Source file being parsed</param>
	public UhtVerseModule(UhtVerseSourceFile sourceFile) : base(sourceFile)
	{
	}

	/// <summary>
	/// Construct a modulePart from an existing modulePart part
	/// </summary>
	/// <param name="outer"></param>
	/// <param name="part"></param>
	private UhtVerseModule(UhtVerseType outer, UhtVerseModulePart part) : base(part.ModuleKind, outer, part.Name, 1)
	{
	}

	/// <summary>
	/// Locate a child modulePart for this given modulePart part
	/// </summary>
	/// <param name="part"></param>
	private UhtVerseModule GetChildModule(UhtVerseModulePart part)
	{
		foreach (UhtVerseType type in Children)
		{
			if (type is UhtVerseModule module && module.Name.Equals(part.Name, StringComparison.Ordinal))
			{
				if (module.ModuleKind != part.ModuleKind)
				{
					this.LogInfo("Two modules with the name name don't have the same modulePart kind");
				}
				return module;
			}
		}
		UhtVerseModule newModule = new(this, part);
		AddChild(newModule);
		return newModule;
	}

	/// <summary>
	/// Collect all the modulePart parts into the given modulePart
	/// </summary>
	/// <param name="type">Type to gather which could be a modulePart</param>
	public void GatherParts(UhtVerseType type)
	{
		foreach (UhtVerseType child in type.Children)
		{
			if (child is UhtVerseModulePart part)
			{
				UhtVerseModule childModule = GetChildModule(part);
				childModule.Parts.Add(part);
				childModule.GatherParts(child);
			}
			else
			{
				GatherParts(child);
			}
		}
	}
}

/// <summary>
/// Verse modulePart definition (name := modulePart: ...)
/// </summary>
/// <remarks>
/// Construct a new modulePart
/// </remarks>
public sealed class UhtVerseModulePart : UhtVerseModuleBase
{

	/// <summary>
	/// Specifiers on the modulePart macro (modulePart&lt;...&gt;)
	/// </summary>
	public List<UhtVerseSpecifier> MacroSpecifiers { get; } = [];

	/// <summary>
	/// Construct a root modulePart for a source file
	/// </summary>
	/// <param name="sourceFile">Source file being parsed</param>
	public UhtVerseModulePart(UhtVerseSourceFile sourceFile) : base(sourceFile)
	{
	}

	/// <summary>
	/// Construct a new child instance of a modulePart
	/// </summary>
	/// <param name="outer">Containing type</param>
	/// <param name="name">Name of the modulePart</param>
	public UhtVerseModulePart(UhtVerseType outer, string name) : base(UhtVerseModuleKind.PackageModule, outer, name, 1)
	{
	}

	/// <summary>
	/// Construct a new child instance of a modulePart
	/// </summary>
	/// <param name="outer">Containing type</param>
	/// <param name="name">Name of the modulePart</param>
	/// <param name="lineNumber">Line number</param>
	public UhtVerseModulePart(UhtVerseType outer, string name, int lineNumber) : base(UhtVerseModuleKind.Module, outer, name, lineNumber)
	{
	}
}

static class UhtVerseModuleExtensions
{
	extension(UhtVerseModuleBase moduleBase)
	{
		/// <summary>
		/// Return the C++ generated by VNI for a modulePart.  This is only used in UHT
		/// for compatibility in locating VMODULE definitions.
		/// </summary>
		/// <returns>C++ name of the modulePart</returns>
		public string GetVerseModuleCppName()
		{
			using BorrowStringBuilder borrowStringBuilder = new(StringBuilderCache.Small);
			StringBuilder builder = borrowStringBuilder.StringBuilder;
			builder.Append($"verse::{moduleBase.Module.Module.Name}{moduleBase.Module.Module.VersePath.Replace('/', '_').Replace('.', '_')}_");
			int length = builder.Length;
			builder.AppendPath(moduleBase, UhtVersePathSettings.WithPackageModulesAndUnderscores);
			if (builder.Length > length)
			{
				builder.Append('_');
			}
			builder.Append("module_impl");
			return builder.ToString();
		}
	}

	extension(UhtVerseModulePart modulePart)
	{
		/// <summary>
		/// Test to see if the modulePart contains any children that require a UE modulePart definition
		/// </summary>
		/// <returns>True if a UE modulePart definition is required</returns>
		public bool RequiresModuleDefinition()
		{

			// We don't care about missing modules when VNI compiler is enabled
			if (modulePart.Module.Module.VerseEnableVNI)
			{
				return false;
			}

			// If we have any native data or functions, then the modulePart needs to be present
			foreach (UhtVerseType type in modulePart.Children)
			{
				if (type.TypeFlags.HasAnyFlags(UhtVerseTypeFlags.Native) && (type.TypeKind == UhtVerseTypeKind.Data || type.TypeKind == UhtVerseTypeKind.Var || type.TypeKind == UhtVerseTypeKind.Function))
				{
					return true;
				}
			}
			return false;
		}
	}

	extension(UhtVerseModule module)
	{
		/// <summary>
		/// Test to see if the modulePart contains any children that require a UE modulePart definition
		/// </summary>
		/// <returns>True if a UE modulePart definition is required</returns>
		public bool RequiresModuleDefinition()
		{
			foreach (UhtVerseModulePart modulePart in module.Parts)
			{
				if (modulePart.RequiresModuleDefinition())
				{
					return true;
				}
			}
			return false;
		}
	}
}
