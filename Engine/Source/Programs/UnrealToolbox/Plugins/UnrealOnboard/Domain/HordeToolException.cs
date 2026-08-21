// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Horde Tool service provisioning failure. The runner translates a resolve-phase throw into a failed journey with
/// the message in its output (D-LC-5, D-A-18).
/// </summary>
class HordeToolException : Exception
{
	public HordeToolException(string message) : base(message) { }
	public HordeToolException(string message, Exception innerException) : base(message, innerException) { }
}
