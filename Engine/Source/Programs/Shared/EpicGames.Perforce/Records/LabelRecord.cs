// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;

namespace EpicGames.Perforce;

/// <summary>
/// Represents a Perforce label specification
/// </summary>
public class LabelRecord
{
	/// <summary>
	/// The label name.
	/// </summary>
	[PerforceTag("Label")]
	public string Name { get; set; } = String.Empty;

	/// <summary>
	/// The user or group that owns the label.
	/// </summary>
	[PerforceTag("Owner", Optional = true)]
	public string? Owner { get; set; }

	/// <summary>
	/// The date the label specification was last modified.
	/// </summary>
	[PerforceTag("Update", Optional = true)]
	public DateTime Update { get; set; }

	/// <summary>
	/// The date of the last labelsync or use of @label referencing this label.
	/// </summary>
	[PerforceTag("Access", Optional = true)]
	public DateTime Access { get; set; }

	/// <summary>
	/// A textual description of the label.
	/// </summary>
	[PerforceTag("Description", Optional = true)]
	public string? Description { get; set; }

	/// <summary>
	/// Flags that change the label behavior.
	/// </summary>
	[PerforceTag("Options")]
	public LabelOptions Options { get; set; }

	/// <summary>
	/// Revision specification for an automatic label, such as "@5" or "#head".
	/// </summary>
	[PerforceTag("Revision", Optional = true)]
	public string? Revision
	{
		get => _revision;
		// p4 label -o wraps a revision containing '#' in quotes
		set => _revision = (value != null && value.Length >= 2 && value[0] == '"' && value[^1] == '"') ? value[1..^1] : value;
	}

	string? _revision;

	/// <summary>
	/// If set, restricts usage of the label to the named server.
	/// </summary>
	[PerforceTag("ServerID", Optional = true)]
	public string? ServerId { get; set; }

	/// <summary>
	/// Depot paths that select the files the label can contain. A static label with an empty view cannot contain any files.
	/// </summary>
	[PerforceTag("View", Optional = true)]
	public List<string> View { get; } = [];

	/// <summary>
	/// Private constructor for serialization
	/// </summary>
	private LabelRecord()
	{
	}

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="name">Name of the label</param>
	/// <param name="owner">Owner of the label</param>
	public LabelRecord(string name, string owner)
	{
		Name = name;
		Owner = owner;
	}
}
