// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;

namespace EpicGames.IoStore
{
	/// <summary>
	/// Unique identifier for a cooked package, mirroring the C++ <c>FPackageId</c>. The value is the hash of
	/// the package's path name and is used to address the package's data within the I/O store.
	/// </summary>
	/// <param name="Value">The 64-bit package identifier. A value of zero represents an invalid package ID.</param>
	[DebuggerDisplay("{Value,h}")]
	public record PackageId(ulong Value = 0)
	{
		/// <summary>
		/// Gets a value indicating whether this is a valid (non-zero) package ID.
		/// </summary>
		public bool IsValid => Value != 0;
	}
}
