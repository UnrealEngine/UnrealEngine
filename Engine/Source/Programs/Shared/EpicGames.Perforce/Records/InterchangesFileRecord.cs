// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace EpicGames.Perforce;

/// <summary>
/// A file that requires integration, as listed in an InterchangesRecord
/// </summary>
public class InterchangesFileRecord
{
	/// <summary>
	/// Path to the source file in depot syntax
	/// </summary>
	[PerforceTag("depotFile")]
	public string DepotFile { get; set; } = String.Empty;

	/// <summary>
	/// The revision of the source file
	/// </summary>
	[PerforceTag("rev")]
	public int Revision { get; set; }

	/// <summary>
	/// The action performed on the source file in this change
	/// </summary>
	[PerforceTag("action")]
	public FileAction Action { get; set; }

	/// <summary>
	/// The file type of the source revision
	/// </summary>
	[PerforceTag("type")]
	public string Type { get; set; } = String.Empty;

	/// <summary>
	/// Private constructor for serialization
	/// </summary>
	private InterchangesFileRecord()
	{
	}

	/// <summary>
	/// Format this record for display in the debugger
	/// </summary>
	/// <returns>Path to the file</returns>
	public override string ToString()
	{
		return DepotFile;
	}
}
