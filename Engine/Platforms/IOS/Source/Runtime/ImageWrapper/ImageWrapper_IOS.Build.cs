// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class ImageWrapper_IOS : ImageWrapper
	{
		protected override bool bEnableMinimalEXR { get => true; }

		public ImageWrapper_IOS(ReadOnlyTargetRules Target) : base(Target)
		{
		}
	}
}
