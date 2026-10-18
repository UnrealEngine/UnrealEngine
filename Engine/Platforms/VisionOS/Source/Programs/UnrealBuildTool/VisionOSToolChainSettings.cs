// Copyright Epic Games, Inc. All Rights Reserved.

using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	class VisionOSToolChainSettings : IOSToolChainSettings
	{
		public VisionOSToolChainSettings(IOSProjectSettings projectSettings, ILogger logger)
			: base("XROS", "XRSimulator", "xros", projectSettings, logger)
		{
		}
	}
}
