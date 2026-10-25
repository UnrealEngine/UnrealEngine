// Copyright Epic Games, Inc. All Rights Reserved.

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
		public string? ResourcePath = null;

		/// <summary>
		/// 
		/// </summary>
		public string? BundleContentsSubdir = null;

		/// <summary>
		/// 
		/// </summary>
		public bool ShouldLog = true;
	}
}
