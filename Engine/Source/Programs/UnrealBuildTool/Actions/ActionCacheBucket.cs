// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool;

/// <summary>
/// Identifies an action cache bucket and retains the unhashed key used to create it.
/// </summary>
/// <param name="Id"> Numeric bucket identifier used by cache clients. </param>
/// <param name="Key"> Unhashed string used to calculate <see cref="Id"/>. </param>
public readonly record struct ActionCacheBucket(uint Id, string? Key)
{
	/// <summary>
	/// Converts a cache bucket to its numeric identifier.
	/// </summary>
	public static explicit operator uint(ActionCacheBucket bucket) => bucket.Id;

	/// <summary>
	/// Creates a cache bucket with no known unhashed key.
	/// </summary>
	public static explicit operator ActionCacheBucket(uint id) => new(id, null);
}
