// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using Gauntlet.SelfTest;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Gauntlet.Tests.Framework
{
	[TestClass]
	public sealed class SelfTestSelectionTests
	{
		private class Alpha
		{
		}

		private class Beta
		{
		}

		[OptInTest]
		private class Gamma
		{
		}

		[TestMethod]
		public void DefaultTestNames_SkipsOptInTypes()
		{
			string[] Names = SelfTestSelection.DefaultTestNames(new[] { typeof(Beta), typeof(Gamma), typeof(Alpha) }).ToArray();

			CollectionAssert.AreEqual(new[] { typeof(Alpha).FullName, typeof(Beta).FullName }, Names);
		}

		[TestMethod]
		public void DefaultTestNames_SortsByFullName()
		{
			string[] Names = SelfTestSelection.DefaultTestNames(new[] { typeof(Beta), typeof(Alpha) }).ToArray();

			CollectionAssert.AreEqual(new[] { typeof(Alpha).FullName, typeof(Beta).FullName }, Names);
		}
	}
}
