// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace EpicGames.Perforce;

/// <summary>
/// Options for the p4 label -d command
/// </summary>
[Flags]
public enum DeleteLabelOptions
{
	/// <summary>
	/// No options
	/// </summary>
	None = 0,

	/// <summary>
	/// Administrators can use the -f option to delete locked labels owned by other users.
	/// </summary>
	Force = 1,

	/// <summary>
	/// Delete a global label from an Edge Server.
	/// </summary>
	Global = 2,
}
