// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Reflection;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Perforce.Tests;

/// <summary>
/// Tests for passing server variables (-z options) with commands, and for choosing which commands are tracked. They need no server.
/// </summary>
[TestClass]
public class PerforceServerVariablesTests
{
	static PerforceConnection CreateConnection() => new("localhost:1666", "someone", NullLogger.Instance);

	static List<string> GetCommandArguments(PerforceConnection connection, bool includeTrack = false)
	{
		MethodInfo? method = typeof(PerforceConnection).GetMethod("GetCommandGlobalArguments", BindingFlags.NonPublic | BindingFlags.Instance);
		Assert.IsNotNull(method, "GetCommandGlobalArguments was renamed or its signature changed; update this test");
		return (List<string>)method.Invoke(connection, [includeTrack])!;
	}

	[TestMethod]
	public void VariablesAreSentAsMinusZOptionsUntilTheScopeEnds()
	{
		using PerforceConnection connection = CreateConnection();
		CollectionAssert.DoesNotContain(GetCommandArguments(connection), "-zfirst=one");

		using (connection.SetServerVariables([new("first", "one"), new("second", "two words")]))
		{
			List<string> inScope = GetCommandArguments(connection);
			CollectionAssert.Contains(inScope, "-zfirst=one");
			CollectionAssert.Contains(inScope, "-zsecond=two words");
		}

		CollectionAssert.DoesNotContain(GetCommandArguments(connection), "-zfirst=one");
	}

	[TestMethod]
	public void NestedScopesRestoreTheOuterVariables()
	{
		using PerforceConnection connection = CreateConnection();

		using (connection.SetServerVariables([new("a", "1")]))
		{
			using (connection.SetServerVariables([new("b", "2")]))
			{
				List<string> inner = GetCommandArguments(connection);
				CollectionAssert.Contains(inner, "-zb=2");
				CollectionAssert.DoesNotContain(inner, "-za=1");
			}

			CollectionAssert.Contains(GetCommandArguments(connection), "-za=1");
		}
	}

	[TestMethod]
	public void ScopesDisposedOutOfOrderLeaveTheRightVariables()
	{
		using PerforceConnection connection = CreateConnection();

		IDisposable first = connection.SetServerVariables([new("a", "1")]);
		IDisposable second = connection.SetServerVariables([new("b", "2")]);

		// The earlier scope ends first: the later one must still apply, and nothing must come back from the earlier one
		first.Dispose();
		List<string> afterFirst = GetCommandArguments(connection);
		CollectionAssert.Contains(afterFirst, "-zb=2");
		CollectionAssert.DoesNotContain(afterFirst, "-za=1");

		second.Dispose();
		List<string> afterSecond = GetCommandArguments(connection);
		CollectionAssert.DoesNotContain(afterSecond, "-za=1");
		CollectionAssert.DoesNotContain(afterSecond, "-zb=2");
	}

	[TestMethod]
	public void DisposingAScopeTwiceHasNoFurtherEffect()
	{
		using PerforceConnection connection = CreateConnection();

		using IDisposable outer = connection.SetServerVariables([new("a", "1")]);
		IDisposable inner = connection.SetServerVariables([new("b", "2")]);
		inner.Dispose();
		inner.Dispose();

		CollectionAssert.Contains(GetCommandArguments(connection), "-za=1");
	}

	[TestMethod]
	public void TheVariablesAreNotAddedToOtherGlobalArguments()
	{
		using PerforceConnection connection = CreateConnection();
		MethodInfo? method = typeof(PerforceConnection).GetMethod("GetGlobalArguments", BindingFlags.NonPublic | BindingFlags.Instance);
		Assert.IsNotNull(method, "GetGlobalArguments was renamed or its signature changed; update this test");

		using (connection.SetServerVariables([new("a", "1")]))
		{
			// 'p4 set' and the like use the plain global arguments, which must not pick the variables up
			CollectionAssert.DoesNotContain((List<string>)method.Invoke(connection, [false])!, "-za=1");
		}
	}

	[TestMethod]
	[DataRow("")]
	[DataRow("has space")]
	[DataRow("has=equals")]
	[DataRow("prog")]
	[DataRow("VERSION")]
	[DataRow("tag")]
	[DataRow("TRACK")]
	[DataRow("unicode")]
	[DataRow("api")]
	[DataRow("enableStreams")]
	[DataRow("client")]
	[DataRow("USER")]
	[DataRow("host")]
	[DataRow("charset")]
	public void InvalidNamesAreRejected(string name)
	{
		using PerforceConnection connection = CreateConnection();
		Assert.ThrowsExactly<ArgumentException>(() => connection.SetServerVariables([new(name, "value")]));
	}

	[TestMethod]
	[DataRow("line one\nline two")]
	[DataRow("nul\0byte")]
	[DataRow("café")]                               // not ASCII: the p4 command line would read it in the system code page
	[DataRow("x\" -c otherclient -u otheruser \"")] // a quote would end the argument and add options
	[DataRow("a b\\")]                              // a trailing backslash would escape the closing quote
	public void ValuesThatCannotBePassedSafelyAreRejected(string value)
	{
		using PerforceConnection connection = CreateConnection();
		Assert.ThrowsExactly<ArgumentException>(() => connection.SetServerVariables([new("name", value)]));
	}

	[TestMethod]
	public void AValueWithSpacesStaysOneArgument()
	{
		using PerforceConnection connection = CreateConnection();
		using (connection.SetServerVariables([new("name", "-//depot/Main/Some Folder/...")]))
		{
			List<string> arguments = GetCommandArguments(connection);
			string commandLine = EpicGames.Core.CommandLineArguments.Join(arguments);

			// Splitting the joined command line again must give back the same single argument
			CollectionAssert.Contains(EpicGames.Core.CommandLineArguments.Split(commandLine), "-zname=-//depot/Main/Some Folder/...", commandLine);
		}
	}

	[TestMethod]
	public void NullVariablesAreAnArgumentError()
	{
		using PerforceConnection connection = CreateConnection();
		Assert.ThrowsExactly<ArgumentNullException>(() => connection.SetServerVariables(null!));
	}

	[TestMethod]
	[DataRow("files", "")]
	[DataRow("fstat", "")]
	[DataRow("sync", "-n")]
	[DataRow("changes", "-m1")]
	[DataRow("describe", "-s")]
	[DataRow("print", "-oC:/temp/file")]
	public void CommandsWithRecordResultsCanBeTracked(string command, string argument)
	{
		Assert.IsTrue(PerforceTrackCollector.SupportsTracking(command, argument.Length == 0 ? [] : [argument]));
	}

	[TestMethod]
	[DataRow("print", "")]
	[DataRow("describe", "")]
	[DataRow("diff", "")]
	[DataRow("help", "")]
	[DataRow("unknowncommand", "")]
	public void CommandsWithPlainTextResultsAreNotTracked(string command, string argument)
	{
		Assert.IsFalse(PerforceTrackCollector.SupportsTracking(command, argument.Length == 0 ? [] : [argument]));
	}

	[TestMethod]
	public void DescribeSummaryFlagIsRecognizedHoweverItIsWritten()
	{
		string[][] withSummary =
		[
			["-s"],
			["-s", "12345"],
			["-S", "-s"],
			["-Ss"],
			["-sS"],
			["-a", "-sS"],
			["-O", "-s"],
			["-du", "-s"],
			["-m", "5", "-s", "123"],   // -m takes a value, which must not end the flags early
			["-s", "-m", "5"],
		];
		foreach (string[] arguments in withSummary)
		{
			Assert.IsTrue(PerforceTrackCollector.SupportsTracking("describe", arguments), "describe " + String.Join(' ', arguments));
		}

		string[][] withoutSummary =
		[
			[],
			["12345"],
			["-S"],
			["-a"],
			["-ds"],    // -d takes its diff options attached, so the s here is not the summary flag
			["-dus"],
			["-du", "12345"],
			["12345", "-s"],   // the client stops reading flags at the first argument, so this -s is a second change number
		];
		foreach (string[] arguments in withoutSummary)
		{
			Assert.IsFalse(PerforceTrackCollector.SupportsTracking("describe", arguments), "describe " + String.Join(' ', arguments));
		}
	}

	[TestMethod]
	public void PrintToFileFlagIsRecognizedHoweverItIsWritten()
	{
		string[][] toFile =
		[
			["-o", "file"],
			["-ofile"],
			["-qo", "file"],
			["-q", "-o", "file"],
			["-a", "-o", "file"],
			["-m", "5", "-o", "file"],
			["-m5", "-o", "file"],
		];
		foreach (string[] arguments in toFile)
		{
			Assert.IsTrue(PerforceTrackCollector.SupportsTracking("print", arguments), "print " + String.Join(' ', arguments));
		}

		string[][] toStandardOutput =
		[
			[],
			["-q"],
			["-a"],
			["-m", "5"],
			["-m5"],
			["-m5o"],         // the value of -m is "5o"
			["-m", "-o"],     // "-o" here is the value of -m, not a flag
		];
		foreach (string[] arguments in toStandardOutput)
		{
			Assert.IsFalse(PerforceTrackCollector.SupportsTracking("print", arguments), "print " + String.Join(' ', arguments));
		}
	}

	[TestMethod]
	public void DiffSummaryFlagsAreTrackedHoweverTheyAreWritten()
	{
		string[][] summary =
		[
			["-sa"],
			["-sd"],
			["-se"],
			["-sl"],
			["-sr"],
			["-q", "-sa"],
			["-qsa"],
			["-m", "5", "-sd"],
		];
		foreach (string[] arguments in summary)
		{
			Assert.IsTrue(PerforceTrackCollector.SupportsTracking("diff", arguments), "diff " + String.Join(' ', arguments));
		}

		string[][] text =
		[
			[],
			["-du"],
			["-dus"],   // -d takes its options attached, so the s belongs to it
			["-f"],
			["-t"],
			["-m", "-sa"],   // the value of -m
		];
		foreach (string[] arguments in text)
		{
			Assert.IsFalse(PerforceTrackCollector.SupportsTracking("diff", arguments), "diff " + String.Join(' ', arguments));
		}
	}

	[TestMethod]
	public void RepeatedNamesAreRejectedIgnoringCase()
	{
		using PerforceConnection connection = CreateConnection();
		ArgumentException ex = Assert.ThrowsExactly<ArgumentException>(() => connection.SetServerVariables([new("name", "1"), new("NAME", "2")]));
		Assert.AreEqual("variables", ex.ParamName, "the public parameter is named, not the private helper's");
	}

	[TestMethod]
	public void VariablesAreStillSentWhenTrackingIsOn()
	{
		using PerforceConnection connection = CreateConnection();
		using (connection.SetServerVariables([new("first", "one")]))
		{
			List<string> arguments = GetCommandArguments(connection, includeTrack: true);
			CollectionAssert.Contains(arguments, "-zfirst=one");
			CollectionAssert.Contains(arguments, "-Ztrack");
		}
	}

	[TestMethod]
	public void SpecAndStateChangingCommandsAreNotTracked()
	{
		foreach (string command in new[] { "client", "user", "group", "stream" })
		{
			Assert.IsFalse(PerforceTrackCollector.SupportsTracking(command, ["-o"]), command + " -o");
		}

		Assert.IsFalse(PerforceTrackCollector.SupportsTracking("print", ["//depot/file", "-o", "out"]), "flags after the first argument are not flags");
		Assert.IsFalse(PerforceTrackCollector.SupportsTracking("counter", ["name", "5"]), "counter can set a value");
		Assert.IsFalse(PerforceTrackCollector.SupportsTracking("property", ["-a", "-n", "name", "-v", "value"]), "property can set a value");
	}
}
