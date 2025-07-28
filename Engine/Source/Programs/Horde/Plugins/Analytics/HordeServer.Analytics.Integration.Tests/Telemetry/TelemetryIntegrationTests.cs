// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections;
using System.Reflection;
using EpicGames.Core;
using EpicGames.Horde.Issues;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Telemetry;
using HordeServer.Analytics.Tests;
using HordeServer.Issues;
using HordeServer.Telemetry;
using HordeServer.Telemetry.Metrics;
using HordeServer.Tests.Issues;
using Microsoft.Extensions.DependencyInjection;

namespace HordeServer.Analytics.Integration.Tests.Telemetry
{
	/// <summary>
	/// Test telemetry writer. Used in dependency injection, and will track all received telemetry events for subsequent assertions.
	/// </summary>
	public class TestTelemetryWriter : ITelemetryWriter
	{
		#region -- Static API --

		private static Hashtable ToHashtable(object anon)
		{
			Hashtable resultingTable = new Hashtable();
			foreach (PropertyInfo prop in anon.GetType().GetProperties(BindingFlags.Instance | BindingFlags.Public))
			{
				resultingTable[prop.Name] = prop.GetValue(anon, null);
			}
			return resultingTable;
		}

		#endregion -- Static API --

		#region -- Members & Properties --

		public bool Enabled => true;
		public IReadOnlyDictionary<TelemetryStoreId, IList<Tuple<TelemetryRecordMeta?, Hashtable>>> RecordedTelemetry => _recordedTelemetry;
		private readonly Dictionary<TelemetryStoreId, IList<Tuple<TelemetryRecordMeta?, Hashtable>>> _recordedTelemetry;

		#endregion -- Members & Properties --

		#region -- Constructor --

		public TestTelemetryWriter()
		{
			_recordedTelemetry = new Dictionary<TelemetryStoreId, IList<Tuple<TelemetryRecordMeta?, Hashtable>>>();
		}

		#endregion -- Constructor --

		#region -- Public API --

		internal void ClearStoredTelemetry()
		{
			_recordedTelemetry.Clear();
		}

		#endregion -- Public API --

		#region -- Interface API --

		public void WriteEvent(TelemetryStoreId telemetryStoreId, object payload)
		{
#pragma warning disable CS8625 // Cannot convert null literal to non-nullable reference type.
			WriteEvent(telemetryStoreId, null, payload);
#pragma warning restore CS8625 // Cannot convert null literal to non-nullable reference type.
		}

		public void WriteEvent(TelemetryStoreId telemetryStoreId, TelemetryRecordMeta metadata, object payload)
		{
			IList<Tuple<TelemetryRecordMeta?, Hashtable>>? telemetryStorePayloads;
			Hashtable convertedPayload = ToHashtable(payload);

			if (_recordedTelemetry.TryGetValue(telemetryStoreId, out telemetryStorePayloads))
			{
				telemetryStorePayloads.Add(new Tuple<TelemetryRecordMeta?, Hashtable>(null, convertedPayload));
			}
			else
			{
				Hashtable convertedHashTable = ToHashtable(payload);
				telemetryStorePayloads = new List<Tuple<TelemetryRecordMeta?, Hashtable>>();
				telemetryStorePayloads.Add(new Tuple<TelemetryRecordMeta?, Hashtable>(null, convertedPayload));
				_recordedTelemetry.Add(telemetryStoreId, telemetryStorePayloads);
			}
		}

		#endregion -- Interface API --
	}

	/// <summary>
	/// Test class used to test the integration of <see cref="AnalyticsPlugin"/> with various other upstream systems.
	/// </summary>
	/// <remarks><see cref="BuildPlugin"/> represents the current upstream integration.</remarks>
	[TestClass]
	public class TelemetryIntegrationTests : AbstractIssueServiceTests
	{
		#region -- Test Constants --

		const string EventNameKeyStr = "EventName";

		#endregion -- Test Constants -- 

		#region -- Interface API --

		protected override void ConfigureServices(IServiceCollection services)
		{
			base.ConfigureServices(services);

			services.AddSingleton<TestTelemetryWriter>();
			services.AddSingleton<ITelemetryWriter>(sp => sp.GetRequiredService<TestTelemetryWriter>());
		}

		#endregion -- Interface API --

		#region -- Test Cases --

		/// <summary>
		/// Test to verify that <see cref="IssueCollection"/> is properly emitting through the <see cref="ITelemetryWriter"/>.
		/// </summary>
		[TestMethod]
		public async Task TestStateIssueAndIssueSpanEmissionAsync()
		{
			// Configure the metric
			TelemetryStoreConfig telemetryStoreConfig = new TelemetryStoreConfig();
			telemetryStoreConfig.Id = TelemetryStoreId.Default;
			AnalyticsConfig analyticsConfig = new AnalyticsConfig();
			analyticsConfig.Stores.Add(telemetryStoreConfig);

			await UpdateConfigAsync(config =>
			{
				config.Plugins.GetBuildConfig().GetStream(_mainStreamId).TelemetryStoreId = TelemetryStoreId.Default;
				config.Plugins.AddAnalyticsTestConfig(analyticsConfig);
			});

			// Test variables
			TestTelemetryWriter concreteTelemetryWriter = ServiceProvider.GetRequiredService<TestTelemetryWriter>();

			// Validate our preconditions
			Assert.IsNotNull(concreteTelemetryWriter);
			Assert.IsTrue(!concreteTelemetryWriter.RecordedTelemetry.ContainsKey(TelemetryStoreId.Default));

			// Generate issue telemetry data
			{
				string[] lines =
				{
					@"WARNING: Engine\Source\Programs\UnrealBuildTool\ProjectFiles\Rider\ToolchainInfo.cs: Missing copyright boilerplate"
				};

				IJob job = CreateJob(_mainStreamId, 105, "Test Build", _graph);
				await ParseEventsAsync(job, 0, 0, lines);
				await UpdateCompleteStepAsync(job, 0, 0, JobStepOutcome.Failure);

				// Validate we have received a telemetry event.
				Assert.IsTrue(concreteTelemetryWriter.RecordedTelemetry.ContainsKey(TelemetryStoreId.Default));

				// Verify presence of Issue telemetry
				IList<Tuple<TelemetryRecordMeta?, Hashtable>> actualTelemetryPayloads = [.. concreteTelemetryWriter.RecordedTelemetry[TelemetryStoreId.Default]];
				Assert.IsTrue(actualTelemetryPayloads.Select(x => x.Item2[EventNameKeyStr] as string == IssueTelemetry.DefaultEventName).Any());
				Assert.IsTrue(actualTelemetryPayloads.Select(x => x.Item2[EventNameKeyStr] as string == IssueSpanTelemetry.DefaultEventName).Any());
			}

			// Update the issue and make sure we get back external issues
			const string ExpectedExternalIssueKey = "NewIssueKey-1010";
			{
				// Reset the writer
				concreteTelemetryWriter.ClearStoredTelemetry();

				IReadOnlyList<IIssue> issues = await IssueCollection.FindIssuesAsync();
				await IssueService.UpdateIssueAsync(issues[0].Id, externalIssueKey: ExpectedExternalIssueKey);

				IList<Tuple<TelemetryRecordMeta?, Hashtable>> actualTelemetryPayloads = [.. concreteTelemetryWriter.RecordedTelemetry[TelemetryStoreId.Default]];
				Hashtable actualStateIssuePayload = actualTelemetryPayloads.Where(x => x.Item2[EventNameKeyStr] as string == IssueTelemetry.DefaultEventName).First().Item2;
				IssueTelemetry? actualIssueTelemetry = actualStateIssuePayload.MapToObject<IssueTelemetry>();

				// Verify new payloads have been set for external issue
				Assert.AreEqual(ExpectedExternalIssueKey, actualIssueTelemetry.ExternalIssueKey);
			}


			// Generate issues with fingerprints
			{
				// Reset the writer
				concreteTelemetryWriter.ClearStoredTelemetry();

				string[] lines =
				{
					FileReference.Combine(_workspaceDir, "FOO.CPP").FullName + @"(170) : warning C6011: Dereferencing NULL pointer 'CurrentProperty'. : Lines: 159, 162, 163, 169, 170, 174, 176, 159, 162, 163, 169, 170",
					FileReference.Combine(_workspaceDir, "foo.cpp").FullName + @"(170) : warning C6011: Dereferencing NULL pointer 'CurrentProperty'. : Lines: 159, 162, 163, 169, 170, 174, 176, 159, 162, 163, 169, 170"
				};

				IJob job = CreateJob(_mainStreamId, 120, "Compile Test", _graph);
				await ParseEventsAsync(job, 0, 0, lines);
				await UpdateCompleteStepAsync(job, 0, 0, JobStepOutcome.Failure);

				IReadOnlyList<IIssue> expectedIssues = await IssueCollection.FindIssuesAsync();
				IIssue expectedIssue = expectedIssues[0];
				IIssueFingerprint expectedFingerprint = expectedIssue.Fingerprints[0];
				IList<Tuple<TelemetryRecordMeta?, Hashtable>> actualTelemetryPayloads = [.. concreteTelemetryWriter.RecordedTelemetry[TelemetryStoreId.Default]];
				Hashtable actualStateIssueSpanPayload = actualTelemetryPayloads.Where(x => x.Item2[EventNameKeyStr] as string == IssueSpanTelemetry.DefaultEventName).First().Item2;
				IssueSpanTelemetry? actualIssueSpanTelemetry = actualStateIssueSpanPayload.MapToObject<IssueSpanTelemetry>();

				// Verify new payloads have been set for fingerprint
				Assert.IsNotNull(actualIssueSpanTelemetry);
				Assert.AreEqual(expectedFingerprint.Type, actualIssueSpanTelemetry.Fingerprint.Type);
				Assert.AreEqual(expectedFingerprint.Keys.Count, actualIssueSpanTelemetry.Fingerprint.Keys.Count);
				Assert.AreEqual(expectedFingerprint.Keys.First(), actualIssueSpanTelemetry.Fingerprint.Keys.First());
			}
		}

		#endregion -- Test Cases --
	}
}