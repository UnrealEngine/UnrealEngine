// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using EpicGames.Core;
using Xunit;

namespace UnrealGameSync.Tests;

public class CommandLineValidationTests
{
	class TestOptions
	{
		[CommandLine("-Clean")]
		public bool Clean { get; set; }

		[CommandLine("-Count=")]
		public int Count { get; set; }

		[CommandLine("-Include=", ListSeparator = ';')]
		public List<string> Include { get; set; } = [];
	}

	[Theory]
	[InlineData("--help")]
	[InlineData("-help")]
	[InlineData("-HELP")]
	[InlineData("-h")]
	[InlineData("-?")]
	[InlineData("/?")]
	public void HelpOptionsAreRecognized(string argument)
	{
		Assert.True(CommandLineValidation.IsHelpRequest(["59292942", argument]));
	}

	[Theory]
	[InlineData("help")]
	[InlineData("-helpme")]
	[InlineData("-Clean")]
	public void OtherArgumentsAreNotHelpRequests(string argument)
	{
		Assert.False(CommandLineValidation.IsHelpRequest([argument]));
	}

	[Fact]
	public void HelpAfterEndOfOptionsIsPassedOn()
	{
		// ugs run -- -help: the editor gets -help
		Assert.False(CommandLineValidation.IsHelpRequest(["-Debug", "--", "-help"]));
		Assert.True(CommandLineValidation.IsHelpRequest(["-help", "--", "-log"]));
	}

	[Fact]
	public void KnownOptionsAndPositionalArgumentsAreAccepted()
	{
		List<string> unexpected = CommandLineValidation.GetUnexpectedArguments(["59292942", "-Clean", "-Count=3", "-Include=A;B", "-Include=C"], typeof(TestOptions), 1, []);

		Assert.Empty(unexpected);
	}

	[Fact]
	public void UnknownOptionsAreReported()
	{
		List<string> unexpected = CommandLineValidation.GetUnexpectedArguments(["--help", "-Clean", "-Cleen", "-Other=1"], typeof(TestOptions), 1, []);

		Assert.Equal(["--help", "-Cleen", "-Other=1"], unexpected);
	}

	[Fact]
	public void PositionalArgumentsBeyondTheLimitAreReported()
	{
		Assert.Equal(["59292942"], CommandLineValidation.GetUnexpectedArguments(["59292942"], typeof(TestOptions), 0, []));
		Assert.Equal(["extra"], CommandLineValidation.GetUnexpectedArguments(["59292942", "extra"], typeof(TestOptions), 1, []));
	}

	[Fact]
	public void ExtraOptionsTheCommandReadsItselfAreAccepted()
	{
		List<string> unexpected = CommandLineValidation.GetUnexpectedArguments(["-Update", "-TargetDir=C:\\Somewhere", "-Unknown"], null, 0, ["-Update", "-TargetDir="]);

		Assert.Equal(["-Unknown"], unexpected);
	}

	[Fact]
	public void AnInvalidOptionValueThrows()
	{
		Assert.Throws<CommandLineArgumentException>(() => CommandLineValidation.GetUnexpectedArguments(["-Count=many"], typeof(TestOptions), 0, []));
	}
}
