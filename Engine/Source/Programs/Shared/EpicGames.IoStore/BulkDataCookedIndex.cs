// Copyright Epic Games, Inc. All Rights Reserved.

namespace EpicGames.IoStore
{
	public readonly record struct BulkDataCookedIndex(byte Value)
	{
		public static readonly BulkDataCookedIndex None = new(0);
		
		public bool IsSet => this != None;
	}
} 