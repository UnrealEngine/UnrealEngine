// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace EpicGames.Perforce;

/// <summary>
/// Options for the p4 tag command
/// </summary>
[Flags]
public enum TagOptions
{
	/// <summary>
	/// No options
	/// </summary>
	None = 0,

	/// <summary>
	/// Remove the specified files from the label, regardless of revision.
	/// </summary>
	Delete = 1,

	/// <summary>
	/// Update a global label from an Edge Server.
	/// </summary>
	Global = 2,

	/// <summary>
	/// Preview the operation without altering the label.
	/// </summary>
	PreviewOnly = 4,

	/// <summary>
	/// Create a new label with the autoreload option. Has no effect on an existing label.
	/// </summary>
	AutoReload = 8,
}
