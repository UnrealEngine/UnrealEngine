// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Perforce.Tests;

[TestClass]
public class PerforceTicketsTests
{
	sealed class FakeEnvironment : IPerforceEnvironment
	{
		readonly Dictionary<string, string> _variables;

		public FakeEnvironment(Dictionary<string, string> variables)
		{
			_variables = variables;
		}

		public string? GetValue(string name)
		{
			return _variables.TryGetValue(name, out string? value) ? value : null;
		}

		public IReadOnlyDictionary<string, string> GetAllVariables()
		{
			return _variables;
		}
	}

	DirectoryReference _tempDirectory = null!;
	DirectoryReference? _relativeDirectory;

	[TestInitialize]
	public void CreateTempDirectory()
	{
		_tempDirectory = DirectoryReference.Combine(new DirectoryReference(Path.GetTempPath()), $"PerforceTicketsTests_{Guid.NewGuid():N}");
		DirectoryReference.CreateDirectory(_tempDirectory);
	}

	[TestCleanup]
	public void DeleteTempDirectories()
	{
		FileUtils.ForceDeleteDirectory(_tempDirectory);
		if (_relativeDirectory != null)
		{
			FileUtils.ForceDeleteDirectory(_relativeDirectory);
		}
	}

	[TestMethod]
	public void ParseReadsServerUserAndTicket()
	{
		IReadOnlyList<PerforceTicket> tickets = PerforceTickets.Parse(["perforce.example.com:1666=some.user:0123456789ABCDEF0123456789ABCDEF"]);

		Assert.AreEqual(1, tickets.Count);
		Assert.AreEqual(new PerforceTicket("perforce.example.com:1666", "some.user", "0123456789ABCDEF0123456789ABCDEF"), tickets[0]);
	}

	[TestMethod]
	public void ToStringOmitsTicketValue()
	{
		string text = new PerforceTicket("localhost:1666", "some.user", "SECRETVALUE").ToString();

		Assert.IsTrue(text.Contains("some.user", StringComparison.Ordinal));
		Assert.IsFalse(text.Contains("SECRETVALUE", StringComparison.Ordinal));
	}

	[TestMethod]
	public void ParseSkipsBlankLines()
	{
		IReadOnlyList<PerforceTicket> tickets = PerforceTickets.Parse(["", "  ", "localhost:p4d1=user:ticket"]);

		Assert.AreEqual(1, tickets.Count);
		Assert.AreEqual("localhost:p4d1", tickets[0].ServerAndPort);
	}

	[TestMethod]
	[DataRow("no separator")]
	[DataRow("server=user")]
	[DataRow("server=:ticket")]
	[DataRow("=user:ticket")]
	[DataRow("server=user:")]
	public void ParseThrowsOnInvalidLine(string line)
	{
		Assert.ThrowsExactly<FormatException>(() => PerforceTickets.Parse([line]));
	}

	[TestMethod]
	public void ParseErrorOmitsTheLine()
	{
		FormatException exception = Assert.ThrowsExactly<FormatException>(() => PerforceTickets.Parse(["SECRETVALUE"]));

		Assert.IsFalse(exception.Message.Contains("SECRETVALUE", StringComparison.Ordinal));
	}

	[TestMethod]
	public void GetFileLocationIgnoresEmptyP4Tickets()
	{
		FileReference defaultLocation = PerforceTickets.GetFileLocation(new FakeEnvironment([]));

		Assert.AreEqual(defaultLocation, PerforceTickets.GetFileLocation(new FakeEnvironment(new Dictionary<string, string> { ["P4TICKETS"] = "" })));
	}

	[TestMethod]
	public async Task ReadUsesP4TicketsLocationAsync()
	{
		FileReference file = FileReference.Combine(_tempDirectory, "p4tickets.txt");
		await FileReference.WriteAllLinesAsync(file, ["localhost:1666=first:AAAA", "localhost:1666=second:BBBB"]);

		IReadOnlyList<PerforceTicket> tickets = await PerforceTickets.ReadAsync(new FakeEnvironment(new Dictionary<string, string> { ["P4TICKETS"] = file.FullName }));

		Assert.AreEqual(2, tickets.Count);
		Assert.AreEqual("second", tickets[1].UserName);
	}

	[TestMethod]
	public async Task ReadReturnsEmptyWithoutTicketsFileAsync()
	{
		FileReference file = FileReference.Combine(_tempDirectory, "p4tickets.txt");

		Assert.AreEqual(0, (await PerforceTickets.ReadAsync(new FakeEnvironment(new Dictionary<string, string> { ["P4TICKETS"] = file.FullName }))).Count);
	}

	[TestMethod]
	public async Task ReadResolvesRelativeP4TicketsLocationAsync()
	{
		// Relative to the current directory, which can be on a different drive than the temp directory
		_relativeDirectory = DirectoryReference.Combine(new DirectoryReference(Environment.CurrentDirectory), $"PerforceTicketsTests_{Guid.NewGuid():N}");
		DirectoryReference.CreateDirectory(_relativeDirectory);
		await FileReference.WriteAllLinesAsync(FileReference.Combine(_relativeDirectory, "p4tickets.txt"), ["localhost:1666=first:AAAA"]);

		string relativePath = Path.Combine(Path.GetFileName(_relativeDirectory.FullName), "p4tickets.txt");
		IReadOnlyList<PerforceTicket> tickets = await PerforceTickets.ReadAsync(new FakeEnvironment(new Dictionary<string, string> { ["P4TICKETS"] = relativePath }));

		Assert.AreEqual(1, tickets.Count);
	}
}
