// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Verse access levels
/// </summary>
public enum UhtVerseAccessLevel
{

	/// <summary>
	/// No access specifier was given
	/// </summary>
	Default,

	/// <summary>
	/// &lt;public&gt;
	/// </summary>
	Public,

	/// <summary>
	/// &lt;protected&gt;
	/// </summary>
	Protected,

	/// <summary>
	/// &lt;private&gt;
	/// </summary>
	Private,

	/// <summary>
	/// &lt;internal&gt;
	/// </summary>
	Internal,

	/// <summary>
	/// &lt;scoped{...}&gt;
	/// </summary>
	Scoped,

	/// <summary>
	/// &lt;epic_internal&gt;
	/// </summary>
	EpicInternal,
}
