// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Verse effect specifiers
/// </summary>
[Flags]
[EpicFlags]
public enum UhtVerseEffects
{

	/// <summary>
	/// No effects specified
	/// </summary>
	None = 0,

	/// <summary>
	/// &lt;suspends&gt;
	/// </summary>
	Suspends = 1 << 0,

	/// <summary>
	/// &lt;decides&gt;
	/// </summary>
	Decides = 1 << 1,

	/// <summary>
	/// &lt;transacts&gt;
	/// </summary>
	Transacts = 1 << 2,

	/// <summary>
	/// &lt;varies&gt;
	/// </summary>
	Varies = 1 << 3,

	/// <summary>
	/// &lt;computes&gt;
	/// </summary>
	Computes = 1 << 4,

	/// <summary>
	/// &lt;converges&gt;
	/// </summary>
	Converges = 1 << 5,

	/// <summary>
	/// &lt;reads&gt;
	/// </summary>
	Reads = 1 << 6,

	/// <summary>
	/// &lt;writes&gt;
	/// </summary>
	Writes = 1 << 7,

	/// <summary>
	/// &lt;allocates&gt;
	/// </summary>
	Allocates = 1 << 8,

	/// <summary>
	/// &lt;predicts&gt;
	/// </summary>
	Predicts = 1 << 9,
}
