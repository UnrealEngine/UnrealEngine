// Copyright Epic Games, Inc. All Rights Reserved.

namespace EpicGames.IoStore
{
	public record BulkDataCookedIndex(byte Value = 0)
	{
		public bool IsValid => Value != 0;
	}
}