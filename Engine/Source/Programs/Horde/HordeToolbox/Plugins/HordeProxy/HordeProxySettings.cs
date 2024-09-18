// Copyright Epic Games, Inc. All Rights Reserved.

#pragma warning disable CS1591

namespace HordeToolbox.Plugins.HordeProxy
{
	[Serializable]
	public class HordeProxySettings
	{
		public bool Enabled { get; set; }
		public int Port { get; set; } = 13344;
	}
}
