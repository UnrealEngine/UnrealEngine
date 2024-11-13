// Copyright Epic Games, Inc. All Rights Reserved.

using System.Linq;
using System.Collections.Generic;

namespace UnrealBuildTool.Rules
{
    public class Chaos_Windows : Chaos
    {
        public Chaos_Windows(ReadOnlyTargetRules Target) : base(Target)
        {
			PublicDefinitions.Add("USE_ISPC_KERNEL_CONSOLE_VARIABLES_IN_SHIPPING=0");
		}
    }
}
