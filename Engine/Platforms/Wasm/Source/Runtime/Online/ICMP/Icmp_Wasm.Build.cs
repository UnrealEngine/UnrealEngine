// Copyright Epic Games, Inc. All Rights Reserved.
// ICMP on Wasm: no pings (PLATFORM_SUPPORTS_ICMP 0), only the byte-order helpers
// UDPPing.cpp links against (Private/IcmpWasm.cpp).

using UnrealBuildTool;

public class Icmp_Wasm : Icmp
{
	public Icmp_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
	}
}
