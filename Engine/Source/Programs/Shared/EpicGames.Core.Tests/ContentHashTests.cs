// Copyright Epic Games, Inc. All Rights Reserved.

using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Core.Tests
{
	[TestClass]
	public class ContentHashTests
	{
		[TestMethod]
		public void EmptyHashRoundTrips()
		{
			ContentHash hash = ContentHash.Parse(ContentHash.Empty.ToString());

			Assert.AreEqual(ContentHash.Empty, hash);
		}
	}
}
