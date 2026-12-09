// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	class VisionOSToolChain : IOSToolChain
	{
		protected override string XnuPlatformDefine => "XNU_PLATFORM_XROS";

		public VisionOSToolChain(ReadOnlyTargetRules inTarget, VisionOSProjectSettings inProjectSettings, ILogger inLogger)
			: base(inTarget, inProjectSettings, () => new VisionOSToolChainSettings(inProjectSettings, inLogger), ClangToolChainOptions.None, inLogger)
		{
		}
	}
}
