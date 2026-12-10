// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace EpicGames.Perforce;

/// <summary>
/// Record returned by the p4 labels command
/// </summary>
public class LabelsRecord
{
	/// <summary>
	/// The label name.
	/// </summary>
	[PerforceTag("label")]
	public string Name { get; set; } = String.Empty;

	/// <summary>
	/// The user or group that owns the label.
	/// </summary>
	[PerforceTag("Owner", Optional = true)]
	public string? Owner { get; set; }

	/// <summary>
	/// The date the label specification was last modified.
	/// </summary>
	[PerforceTag("Update")]
	public DateTime Update { get; set; }

	/// <summary>
	/// The date of the last labelsync or use of @label referencing this label.
	/// </summary>
	[PerforceTag("Access")]
	public DateTime Access { get; set; }

	/// <summary>
	/// Flags that change the label behavior.
	/// </summary>
	[PerforceTag("Options")]
	public LabelOptions Options { get; set; }

	/// <summary>
	/// Revision specification for an automatic label.
	/// </summary>
	[PerforceTag("Revision", Optional = true)]
	public string? Revision { get; set; }

	/// <summary>
	/// A textual description of the label.
	/// </summary>
	[PerforceTag("Description", Optional = true)]
	public string? Description { get; set; }

	/// <summary>
	/// If set, the server the label is restricted to.
	/// </summary>
	[PerforceTag("ServerID", Optional = true)]
	public string? ServerId { get; set; }

	/// <summary>
	/// Private constructor for serialization
	/// </summary>
	private LabelsRecord()
	{
	}

	/// <summary>
	/// Format this record for display in the debugger
	/// </summary>
	/// <returns>Name of the label</returns>
	public override string? ToString()
	{
		return Name;
	}
}
