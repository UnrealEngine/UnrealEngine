// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Core.Tests.Logging;

[TestClass]
public class LogTests
{
	[TestMethod]
	public void TestLogScopeCollectionManagesScopesCorrectly()
	{
		LoggerScopeCollection scopeCollection = new();
		using (scopeCollection.BeginScope(new SortedDictionary<string, object?> { { "Greeting", "Hello" }, { "NumThings", 3 }, { "pi", 3.1415 } }))
		{
			// The collection does not recognize states that aren't of the type `IEnumerable<KeyValuePair<string, object?>>` but it should be possible
			// to use without introducing errors.
			using (scopeCollection.BeginScope("MyExcitingState"))
			{
				using (scopeCollection.BeginScope(new List<KeyValuePair<string, object?>> { new("Pi", 3.14), new("IsAScope", true), new("Null", null) }))
				{
					List<KeyValuePair<string, object?>> properties = [.. scopeCollection.GetProperties()];
					Assert.HasCount(6, properties);
					// Properties are kept in order as of this implementation.
					// Properties are case-sensitive as of this implementation.
					Assert.AreEqual("Greeting",  properties[0].Key);
					Assert.AreEqual("Hello",     properties[0].Value);
					Assert.AreEqual("NumThings", properties[1].Key);
					Assert.AreEqual(3,           properties[1].Value);
					Assert.AreEqual("pi",        properties[2].Key);
					Assert.AreEqual(3.1415,      properties[2].Value);
					Assert.AreEqual("Pi",        properties[3].Key);
					Assert.AreEqual(3.14,        properties[3].Value);
					Assert.AreEqual("IsAScope",  properties[4].Key);
					Assert.AreEqual(true,        properties[4].Value);
					Assert.AreEqual("Null",      properties[5].Key);
					Assert.AreEqual(null,        properties[5].Value);
				}
			}
		}
	}

	[TestMethod]
	public async Task TestLogScopeCollectionIsConcurrencySafeAsync()
	{
		LoggerScopeCollection scopeCollection = new();

		ParallelOptions options = new()
		{
			CancellationToken = TestContext.CancellationToken,
		};
		await Parallel.ForAsync(0, 4096, options, async (i, cancellationToken) =>
		{
			if (i % 2 == 0)
			{
				using (scopeCollection.BeginScope(new Dictionary<string, object?> { { $"Property{i}", i } }))
				{
					await Task.Delay(10, cancellationToken);
				}
			}
			else
			{
				List<KeyValuePair<string, object?>> properties = [.. scopeCollection.GetProperties()];
				Assert.IsNotNull(properties);
			}
		});
	}

	[TestMethod]
	public void ActiveActivityIsNotIncludedInStructuredEvents()
	{
		using DefaultLogger logger = new();
		using Activity activity = new("BuildGraph.Task");
		activity.SetTag("resource", "Command");
		activity.SetTag("source", "Engine/Build/Graph.xml(123)");
		activity.Start();

		JsonLogEvent logEvent = logger.CreateJsonLogEvent(LogLevel.Information, default, "Representative process output", null, static (state, _) => state);

		Assert.IsFalse(logEvent.Any(x => x.Key.Equals("Activity", StringComparison.Ordinal)));

		using (logger.BeginScope(new Dictionary<string, object?> { ["ScopeProperty"] = "ScopeValue" }))
		{
			JsonLogEvent scopedLogEvent = logger.CreateJsonLogEvent(LogLevel.Information, default, "Representative scoped process output", null, static (state, _) => state);

			Assert.IsFalse(scopedLogEvent.Any(x => x.Key.Equals("Activity", StringComparison.Ordinal)));
			Assert.IsTrue(scopedLogEvent.Any(x => x.Key.Equals("ScopeProperty", StringComparison.Ordinal) && Equals(x.Value, "ScopeValue")));
		}
	}

	[TestMethod]
	public void GetFreeLogFileReturnsUnclaimedNameUnchanged()
	{
		FileReference logFile = GetUniqueLogFile("Loglog.txt");

		Assert.AreEqual(logFile, Log.GetFreeLogFile(logFile));
	}

	[TestMethod]
	public void GetFreeLogFileAddsSuffixWhileNameIsClaimed()
	{
		FileReference logFile = GetUniqueLogFile("Frog.txt");

		Assert.AreEqual(logFile, Log.GetFreeLogFile(logFile));
		Assert.AreEqual(FileReference.Combine(logFile.Directory, "Frog_1.txt"), Log.GetFreeLogFile(logFile));
		Assert.AreEqual(FileReference.Combine(logFile.Directory, "Frog_2.txt"), Log.GetFreeLogFile(logFile));
	}

	[TestMethod]
	public void GetFreeLogFileClaimCoversEveryExtension()
	{
		FileReference logFile = GetUniqueLogFile("Log.txt");

		Assert.AreEqual(logFile, Log.GetFreeLogFile(logFile));
		Assert.AreEqual(FileReference.Combine(logFile.Directory, "Log_1.json"), Log.GetFreeLogFile(logFile.ChangeExtension(".json")));
	}

	public TestContext TestContext { get; set; }

	/// <summary>
	/// Gets a log file in a folder of its own, since claims last until the test process exits
	/// </summary>
	/// <param name="fileName">Name of the log file</param>
	/// <returns>The log file, which isn't created</returns>
	private static FileReference GetUniqueLogFile(string fileName) => FileReference.Combine(DirectoryReference.GetTempPath(), Guid.NewGuid().ToString("N"), fileName);
}
