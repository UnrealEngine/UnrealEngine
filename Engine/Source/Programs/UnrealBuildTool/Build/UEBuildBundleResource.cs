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
		/// <param name="BundleResource"></param>
		public UEBuildBundleResource(ModuleRules.BundleResource BundleResource)
		{
			ResourcePath = BundleResource.ResourcePath;
			BundleContentsSubdir = BundleResource.BundleContentsSubdir;
			ShouldLog = BundleResource.bShouldLog;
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
