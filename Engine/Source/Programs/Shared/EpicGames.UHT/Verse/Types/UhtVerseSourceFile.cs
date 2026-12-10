// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text.Json.Serialization;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Parsers;
using EpicGames.UHT.Verse.Tables;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Represents a native verse source file (*.native.verse) owned by a module
/// </summary>
/// <remarks>
/// Construct a new verse file
/// </remarks>
/// <param name="module">Owning module</param>
/// <param name="path">Path to the verse file</param>
public sealed class UhtVerseSourceFile(UhtModule module, string path) : UhtSourceFile(module.Session, path)
{
	/// <summary>
	/// Module associated with the verse file
	/// </summary>
	[JsonIgnore]
	public UhtModule Module { get; } = module;

	/// <summary>
	/// The file path of the verse file relative to the module location
	/// </summary>
	public string ModuleRelativeFilePath { get; set; } = String.Empty;

	/// <summary>
	/// Root module common to the UE module
	/// </summary>
	[JsonIgnore]
	public UhtVerseModulePart? RootModulePart { get; set; } = null;

	/// <summary>
	/// Package module where the script is located
	/// </summary>
	public UhtVerseModulePart? PackageModulePart { get; set; } = null;

	/// <summary>
	/// Read the contents of the verse file
	/// </summary>
	public override void Read()
	{
		base.Read();
		Session.FilesRead.Increment();
	}

	/// <summary>
	/// Parse the contents of the verse file.  The file must have been read.  Errors are added to the session.
	/// </summary>
	/// <param name="tables">Keyword and specifier tables.  If null, the default tables are used.</param>
	public void Parse(UhtVerseTables? tables = null)
	{
		UhtVerseFileParser.Parse(this, tables);
	}

	/// <inheritdoc/>
	public override void Resolve(UhtResolvePhase resolvePhase)
	{
		PackageModulePart?.Resolve(resolvePhase);
	}

	/// <inheritdoc/>
	public override string ToString() { return FilePath; }
}
