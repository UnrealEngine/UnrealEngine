// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;

namespace EpicGames.IoStore
{
	[DebuggerDisplay("{Value,h}")]
	public record PackageId(ulong Value = 0)
	{
		public bool IsValid => Value != 0;
	}
}
