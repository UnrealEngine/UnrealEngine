// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.FunctionalTests.References
{
	/// <summary>Runs the filesystem retention and concurrent publication suite through production Block selection.</summary>
	[TestClass]
	[DoNotParallelize]
	public class DataStoreBlockRebuildTests : DataStoreRebuildTests
	{
		protected override bool BlockEnabled => true;
	}
}
