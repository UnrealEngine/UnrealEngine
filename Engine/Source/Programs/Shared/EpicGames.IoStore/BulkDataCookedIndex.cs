// Copyright Epic Games, Inc. All Rights Reserved.

namespace EpicGames.IoStore
{
	/// <summary>
	/// Identifies the cooked output group that a bulk data payload belongs to, mirroring the C++
	/// <c>FBulkDataCookedIndex</c>
	/// </summary>
	/// <param name="Value">The cooked output group index.</param>
	public readonly record struct BulkDataCookedIndex(byte Value)
	{
		/// <summary>
		/// Returns a BulkDataCookedIndex which is not set, or default.
		/// </summary>
		public static readonly BulkDataCookedIndex None = new(0);

		/// <summary>
		/// Returns if the cooked index actually set or is it default?
		/// </summary>
		public bool IsSet => this != None;

		/// <summary>
		/// Returns the additional file extension to use for the given cooked index
		/// </summary>
		public string Extension => IsSet ? Value.ToString("D3") : "";
	}
} 
