// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Core.Tests;

/// <summary>
/// Tests for attribute-driven parsing via <see cref="CommandLineArguments.ApplyTo(Object, ILogger)"/>.
/// </summary>
[TestClass]
public class CommandLineArgumentsTests
{
	private class CapturingLogger : ILogger
	{
		public List<(LogLevel Level, string Message)> Events { get; } = [];

		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;

		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
		{
			Events.Add((logLevel, formatter(state, exception)));
		}

		public int WarningCount => Events.Count(x => x.Level == LogLevel.Warning);
	}

	private enum TestEnum
	{
		Alpha,
		Beta,
		Gamma,
	}

#pragma warning disable IDE1006, SA1305 // Naming Styles - data should be representative of what's actually in use.
#pragma warning disable IDE0044 // Add readonly modifier - data should be representative of what's actually in use.
	private class FieldTarget
	{
		[CommandLine("-ForceApk", Value = "true")]
		public bool ForceApk = false;

		[CommandLine(Prefix = "-FromMsBuild", Value = "true")]
		public bool FromMsBuild = false;

		[CommandLine("-ForceDontBundle=")]
		public bool? ForceDontBundle = null;

		[CommandLine("-EnableASan")]
		public bool EnableASan = false;

		[CommandLine]
		public int NumServers = 2;

		[CommandLine]
		public string? CustomConfig = null;

		[CommandLine(ListSeparator = ',')]
		public List<string> NonLocalServers = [];

		[CommandLine("-Item=")]
		public List<string> Items = [];

		[CommandLine("-Mode=")]
		public TestEnum Mode = TestEnum.Alpha;

		[CommandLine("-Output=")]
		public FileReference? Output = null;

		[CommandLine("-Secret=")]
		private string? Secret = null;

		public string? GetSecret() => Secret;
	}

	private class PairTarget
	{
		[CommandLine("-LiveCoding")]
		[CommandLine("-NoLiveCoding", Value = "false")]
		public bool bLiveCoding = false;
	}

	private class HotReloadTarget
	{
		[CommandLine("-NoHotReload", Value = nameof(TestEnum.Alpha))]
		[CommandLine("-LiveCoding", Value = nameof(TestEnum.Gamma))]
		public TestEnum Mode = TestEnum.Beta;
	}

	private class PropertyTarget
	{
		[CommandLine("-PropValue=")]
		public string? PropValue { get; set; }

		[CommandLine("-FieldValue=")]
		public string? FieldValue = null;
	}

	private class RequiredTarget
	{
		[CommandLine("-Input=", Required = true)]
		public string? Input = null;
	}

	static (T Target, CapturingLogger Logger) Apply<T>(string[] arguments) where T : new()
	{
		T target = new();
		CapturingLogger logger = new();
		new CommandLineArguments(arguments).ApplyTo(target, logger);
		return (target, logger);
	}
#pragma warning restore IDE0044
#pragma warning restore IDE1006, SA1305

	[TestMethod]
	public void ApplyTo_TypicalArguments()
	{
		// Includes the executable path in slot 0, matching Environment.GetCommandLineArgs()
		string[] arguments =
		[
			"/path/to/Program.dll",
			"-ForceApk",
			"-FromMsBuild",
			"-ForceDontBundle=true",
			"-EnableASan",
			"-NumServers=4",
			"-CustomConfig=MyConfig",
			"-NonLocalServers=a:1,b:2",
			"-Item=first",
			"-Item=second",
			"-Mode=beta",
			"-Output=/tmp/out.txt",
			"-Secret=hush",
			"-UnknownFlag",
			"-UnknownValue=123",
		];

		(FieldTarget result, CapturingLogger logger) = Apply<FieldTarget>(arguments);

		Assert.IsTrue(result.ForceApk);
		Assert.IsTrue(result.FromMsBuild);
		Assert.IsTrue(result.ForceDontBundle.HasValue && result.ForceDontBundle.Value);
		Assert.IsTrue(result.EnableASan);
		Assert.AreEqual(4, result.NumServers);
		Assert.AreEqual("MyConfig", result.CustomConfig);
		CollectionAssert.AreEqual(new[] { "a:1", "b:2" }, result.NonLocalServers);
		CollectionAssert.AreEqual(new[] { "first", "second" }, result.Items);
		Assert.AreEqual(TestEnum.Beta, result.Mode);
		Assert.AreEqual(new FileReference("/tmp/out.txt"), result.Output);
		Assert.AreEqual("hush", result.GetSecret());

		// Unknown arguments are ignored without warnings (unless CheckAllArgumentsUsed is called)
		Assert.AreEqual(0, logger.WarningCount);
	}

	[TestMethod]
	public void ApplyTo_CaseInsensitiveAndDefaults()
	{
		(FieldTarget result, _) = Apply<FieldTarget>(["-enableasan", "-numservers=7"]);

		Assert.IsTrue(result.EnableASan);
		Assert.AreEqual(7, result.NumServers);

		// Untouched members keep their defaults
		Assert.AreEqual(TestEnum.Alpha, result.Mode);
		Assert.IsFalse(result.ForceDontBundle.HasValue);
	}

	[TestMethod]
	public void ApplyTo_DuplicateIdenticalArguments()
	{
		(FieldTarget result, CapturingLogger logger) = Apply<FieldTarget>(["-EnableASan", "-EnableASan", "-NumServers=4", "-NumServers=4"]);

		Assert.IsTrue(result.EnableASan);
		Assert.AreEqual(4, result.NumServers);
		Assert.AreEqual(0, logger.WarningCount);
	}

	[TestMethod]
	public void ApplyTo_ConflictingValues_FirstWinsWithWarning()
	{
		(FieldTarget result, CapturingLogger logger) = Apply<FieldTarget>(["-NumServers=4", "-NumServers=9"]);

		Assert.AreEqual(4, result.NumServers);
		Assert.AreEqual(1, logger.WarningCount);
	}

	[TestMethod]
	public void ApplyTo_FlagPair_FirstDeclaredAttributeWins()
	{
		// Conflicts between multiple attributes on one member are resolved in attribute declaration
		// order, regardless of the order the arguments appear on the command line.
		(PairTarget forward, CapturingLogger forwardLogger) = Apply<PairTarget>(["-LiveCoding", "-NoLiveCoding"]);
		Assert.IsTrue(forward.bLiveCoding);
		Assert.AreEqual(1, forwardLogger.WarningCount);

		(PairTarget reverse, CapturingLogger reverseLogger) = Apply<PairTarget>(["-NoLiveCoding", "-LiveCoding"]);
		Assert.IsTrue(reverse.bLiveCoding);
		Assert.AreEqual(1, reverseLogger.WarningCount);
	}

	[TestMethod]
	public void ApplyTo_BindsProperties()
	{
		(PropertyTarget result, _) = Apply<PropertyTarget>(["-PropValue=hello", "-FieldValue=world"]);

		Assert.AreEqual("hello", result.PropValue);
		Assert.AreEqual("world", result.FieldValue);
	}

	[TestMethod]
	public void ApplyTo_InvalidEnumValue_WarnsAndIgnores()
	{
		(FieldTarget result, CapturingLogger logger) = Apply<FieldTarget>(["-Mode=NotAValue"]);

		Assert.AreEqual(TestEnum.Alpha, result.Mode);
		Assert.AreEqual(1, logger.WarningCount);
	}

	[TestMethod]
	public void ApplyTo_MissingRequiredArgument_Throws()
	{
		Assert.ThrowsExactly<CommandLineArgumentException>(() => Apply<RequiredTarget>([]));
	}

	[TestMethod]
	public void ApplyTo_SecondApplicationOverwritesScalars()
	{
		// Callers that layer several argument sources (e.g. per-target arguments, then the raw process
		// command line) rely on later applications overwriting scalar values from earlier ones.
		FieldTarget target = new();
		CapturingLogger logger = new();

		new CommandLineArguments(["-NumServers=4", "-Item=first"]).ApplyTo(target, logger);
		new CommandLineArguments(["-NumServers=9", "-Item=second"]).ApplyTo(target, logger);

		Assert.AreEqual(9, target.NumServers);
		CollectionAssert.AreEqual(new[] { "first", "second" }, target.Items);
		Assert.AreEqual(0, logger.WarningCount);
	}

	[TestMethod]
	public void ApplyTo_BoolSwitchTakesTrueOrFalse()
	{
		// A config file may have turned the setting on before the command line is applied
		FieldTarget target = new() { EnableASan = true };
		CapturingLogger logger = new();
		new CommandLineArguments(["-EnableASan=false", "-ForceApk=true"]).ApplyTo(target, logger);
		Assert.IsFalse(target.EnableASan);
		Assert.IsTrue(target.ForceApk);
		Assert.AreEqual(0, logger.WarningCount);

		// "=false" inverts a switch with a fixed value, so a negative switch turns its setting back on
		PairTarget pair = new();
		new CommandLineArguments(["-NoLiveCoding=false"]).ApplyTo(pair, logger);
		Assert.IsTrue(pair.bLiveCoding);

		// Anything else after a bool switch stays an unknown argument, and a switch that takes a value is unaffected
		(FieldTarget other, CapturingLogger otherLogger) = Apply<FieldTarget>(["-EnableASan=maybe", "-ForceDontBundle=false"]);
		Assert.IsFalse(other.EnableASan);
		Assert.IsTrue(other.ForceDontBundle.HasValue && !other.ForceDontBundle.Value);
		Assert.AreEqual(0, otherLogger.WarningCount);
	}

	[TestMethod]
	public void ApplyTo_BoolSwitchFormsApplyInCommandLineOrder()
	{
		// The switch alone and its "=true" or "=false" form conflict like any repeated argument: the first on the command line wins
		(FieldTarget offFirst, CapturingLogger offFirstLogger) = Apply<FieldTarget>(["-EnableASan=false", "-EnableASan"]);
		Assert.IsFalse(offFirst.EnableASan);
		Assert.AreEqual(1, offFirstLogger.WarningCount);

		(FieldTarget onFirst, CapturingLogger onFirstLogger) = Apply<FieldTarget>(["-EnableASan", "-EnableASan=false"]);
		Assert.IsTrue(onFirst.EnableASan);
		Assert.AreEqual(1, onFirstLogger.WarningCount);
	}

	[TestMethod]
	public void ApplyTo_FixedValueSwitchTakesTrue()
	{
		// "=true" applies the switch's value like the switch alone; "=false" has no value to apply, so it is left for another object
		CommandLineArguments onArguments = new(["-LiveCoding=true"]);
		HotReloadTarget on = new();
		onArguments.ApplyTo(on, new CapturingLogger());
		Assert.AreEqual(TestEnum.Gamma, on.Mode);
		Assert.IsTrue(onArguments.HasBeenUsed(0));

		CommandLineArguments offArguments = new(["-LiveCoding=false"]);
		HotReloadTarget off = new();
		offArguments.ApplyTo(off, new CapturingLogger());
		Assert.AreEqual(TestEnum.Beta, off.Mode);
		Assert.IsFalse(offArguments.HasBeenUsed(0));

		PairTarget pair = new() { bLiveCoding = true };
		offArguments.ApplyTo(pair, new CapturingLogger());
		Assert.IsFalse(pair.bLiveCoding);
	}

	[TestMethod]
	public void IsSwitchOn_ReadsTheSwitchLikeABoolField()
	{
		Assert.IsTrue(new CommandLineArguments(["-distribution"]).IsSwitchOn("-distribution"));
		Assert.IsTrue(new CommandLineArguments(["-Distribution=true"]).IsSwitchOn("-distribution"));
		Assert.IsFalse(new CommandLineArguments(["-distribution=false"]).IsSwitchOn("-distribution"));
		Assert.IsFalse(new CommandLineArguments(["-distribution=false", "-distribution"]).IsSwitchOn("-distribution"));
		Assert.IsTrue(new CommandLineArguments(["-distribution", "-distribution=false"]).IsSwitchOn("-distribution"));
		Assert.IsFalse(new CommandLineArguments(["-distribution=maybe"]).IsSwitchOn("-distribution"));
		Assert.IsFalse(new CommandLineArguments(["-other"]).IsSwitchOn("-distribution"));
	}

	[TestMethod]
	public void ApplyTo_DoubleDashStopsOptionParsing()
	{
		(FieldTarget result, _) = Apply<FieldTarget>(["--", "-EnableASan"]);

		Assert.IsFalse(result.EnableASan);
	}
}
