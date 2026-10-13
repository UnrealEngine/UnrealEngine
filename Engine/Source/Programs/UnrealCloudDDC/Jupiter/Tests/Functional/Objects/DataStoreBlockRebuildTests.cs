// Copyright Epic Games, Inc. All Rights Reserved.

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
