// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Text.Json.Serialization;
using EpicGames.UHT.Types;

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
	/// Read the contents of the verse file
	/// </summary>
	public override void Read()
	{
		base.Read();
		Session.FilesRead.Increment();
	}

	/// <inheritdoc/>
	public override string ToString() { return FilePath; }
}
