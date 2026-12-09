// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System;
using System.IO;

public class Icmp_Wasm : Icmp
{
	public Icmp_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDefinitions.Add("PLATFORM_SUPPORTS_ICMP=1");
		PublicDefinitions.Add("PLATFORM_USES_POSIX_ICMP=1");
		PublicDefinitions.Add("PING_ALLOWS_CUSTOM_THREAD_SIZE=0");
	}
}
