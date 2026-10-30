// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Diagnostics;

namespace EpicGames.Perforce;

/// <summary>
/// Record returned by the p4 labelsync and p4 tag commands
/// </summary>
[DebuggerDisplay("{DepotFile}")]
public class LabelSyncRecord
{
	/// <summary>
	/// Path to the file in the depot
	/// </summary>
	[PerforceTag("depotFile")]
	public string DepotFile { get; set; } = String.Empty;

	/// <summary>
	/// The revision of the file the label refers to
	/// </summary>
	[PerforceTag("rev")]
	public int Revision { get; set; }

	/// <summary>
	/// Change made to the label
	/// </summary>
	[PerforceTag("action")]
	public LabelSyncAction Action { get; set; }
}
