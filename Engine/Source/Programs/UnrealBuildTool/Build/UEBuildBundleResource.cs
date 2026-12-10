// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool
{
	/// <summary>
	/// 
	/// </summary>
	public class UEBuildBundleResource
	{
		/// <summary>
		/// 
		/// </summary>
		/// <param name="bundleResource"></param>
		public UEBuildBundleResource(ModuleRules.BundleResource bundleResource)
		{
			ResourcePath = bundleResource.ResourcePath;
			BundleContentsSubdir = bundleResource.BundleContentsSubdir;
			ShouldLog = bundleResource.bShouldLog;
		}

		/// <summary>
		/// 
		/// </summary>
		public string? ResourcePath { get; set; } = null;

		/// <summary>
		/// 
		/// </summary>
		public string? BundleContentsSubdir { get; set; } = null;

		/// <summary>
		/// 
		/// </summary>
		public bool ShouldLog { get; set; } = true;
	}
}
