// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	class IOSToolChainSettings : AppleToolChainSettings
	{
		public IOSToolChainSettings(IOSProjectSettings projectSettings, ILogger logger)
			: this("iPhoneOS", "iPhoneSimulator", "ios", projectSettings, logger)
		{
		}

		protected IOSToolChainSettings(string devicePlatformName, string simulatorPlatformName, string targetOSName, IOSProjectSettings projectSettings, ILogger logger)
			: base(devicePlatformName, simulatorPlatformName, targetOSName, projectSettings.RuntimeVersion, true, logger)
		{
		}
	}
}
