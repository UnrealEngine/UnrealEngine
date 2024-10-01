// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using EpicGames.UHT.Utils;
using Microsoft.Extensions.Logging;
using UnrealBuildTool.Modes;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildToolTests
{
	[TestClass]
	public class UnrealHeaderToolTests
	{
		[TestMethod]
		[Ignore]
		public void Run()
		{
			string[] arguments = System.Array.Empty<string>();
			CommandLineArguments commandLineArguments = new CommandLineArguments(arguments);
			UhtGlobalOptions options = new UhtGlobalOptions(commandLineArguments);

			// Initialize the attributes
			UhtTables tables = new UhtTables();

			// Initialize the configuration
			IUhtConfig config = new UhtConfigImpl(commandLineArguments);

			// Run the tests
			using ILoggerFactory factory = LoggerFactory.Create(x => x.AddEpicDefault());
			Assert.IsTrue(UhtTestHarness.RunTests(tables, config, options, factory.CreateLogger<UhtTestHarness>()));
		}
	}
}
