// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace EpicGames.Perforce;

/// <summary>
/// Options for the p4 labelsync command
/// </summary>
[Flags]
public enum LabelSyncOptions
{
	/// <summary>
	/// No options
	/// </summary>
	None = 0,

	/// <summary>
	/// Add the specified files to the label without removing any others.
	/// </summary>
	Add = 1,

	/// <summary>
	/// Delete the specified files from the label, regardless of revision.
	/// </summary>
	Delete = 2,

	/// <summary>
	/// Update a global label from an Edge Server.
	/// </summary>
	Global = 4,

	/// <summary>
	/// Preview the operation without altering the label.
	/// </summary>
	PreviewOnly = 8,

	/// <summary>
	/// Suppress normal output messages. A record is still returned for every file.
	/// </summary>
	Quiet = 16,
}
