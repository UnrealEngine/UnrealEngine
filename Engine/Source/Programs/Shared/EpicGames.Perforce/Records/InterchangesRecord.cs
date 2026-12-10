// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;

namespace EpicGames.Perforce;

/// <summary>
/// Record returned by the p4 interchanges command
/// </summary>
public class InterchangesRecord
{
	/// <summary>
	/// The changelist number
	/// </summary>
	[PerforceTag("change")]
	public int Number { get; set; }

	/// <summary>
	/// Time at which the change was submitted
	/// </summary>
	[PerforceTag("time")]
	public DateTime Time { get; set; }

	/// <summary>
	/// The user that submitted the change
	/// </summary>
	[PerforceTag("user")]
	public string User { get; set; } = String.Empty;

	/// <summary>
	/// The workspace that submitted the change
	/// </summary>
	[PerforceTag("client")]
	public string Client { get; set; } = String.Empty;

	/// <summary>
	/// The changelist description. Truncated unless InterchangesOptions.LongDescriptions is set.
	/// </summary>
	[PerforceTag("desc")]
	public string Description { get; set; } = String.Empty;

	/// <summary>
	/// The files that require integration. Only set with InterchangesOptions.ListFiles.
	/// </summary>
	[PerforceRecordList]
	public List<InterchangesFileRecord> Files { get; } = [];

	/// <summary>
	/// Private constructor for serialization
	/// </summary>
	private InterchangesRecord()
	{
	}

	/// <summary>
	/// Format this record for display in the debugger
	/// </summary>
	/// <returns>Summary of this change</returns>
	public override string ToString()
	{
		return String.Format("{0}: {1}", Number, Description);
	}
}
