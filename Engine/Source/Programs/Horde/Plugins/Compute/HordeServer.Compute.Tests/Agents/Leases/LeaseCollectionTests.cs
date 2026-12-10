// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

extern alias HordeAgent;
using EpicGames.Horde.Agents;
using EpicGames.Horde.Agents.Leases;
using EpicGames.Horde.Agents.Sessions;
using Google.Protobuf;
using Google.Protobuf.WellKnownTypes;
using HordeCommon.Rpc.Tasks;
using HordeServer.Agents.Leases;
using HordeServer.Server;
using Microsoft.Extensions.DependencyInjection;
using MongoDB.Bson;
using MongoDB.Driver;

namespace HordeServer.Tests.Agents.Leases;

[TestClass]
public class LeaseCollectionTests : ComputeTestSetup
{
	[TestMethod]
	public async Task SetOutcome_WithMetrics_Async()
	{
		ILease? lease = await CreateLeaseAsync();

		lease = await LeaseCollection.GetAsync(lease.Id);
		Assert.IsNull(lease!.Metrics);
		Assert.AreEqual(LeaseOutcome.Unspecified, lease.Outcome);

		LeaseCpuTime cpuTime = new (TimeSpan.FromSeconds(3), TimeSpan.FromSeconds(2), TimeSpan.FromSeconds(1));
		LeaseMetrics metrics = new (TimeSpan.FromSeconds(10), TimeSpan.FromSeconds(20), 5, 0.59, cpuTime);
		Assert.IsTrue(await LeaseCollection.TrySetOutcomeAsync(lease.Id, DateTime.UtcNow, LeaseOutcome.Success, LeaseOutcomeReason.None, null, metrics));
		
		lease = await LeaseCollection.GetAsync(lease.Id);
		Assert.IsNotNull(lease!.Metrics);
		Assert.AreEqual(LeaseOutcome.Success, lease.Outcome);
		Assert.AreEqual(TimeSpan.FromSeconds(10), lease.Metrics.SetupTime);
		Assert.AreEqual(TimeSpan.FromSeconds(20), lease.Metrics.TeardownTime);
		Assert.AreEqual(5, lease.Metrics.CpuCount);
		Assert.AreEqual(0.59, lease.Metrics.GlobalCpuUtilization, delta: 0.001);
		Assert.AreEqual(TimeSpan.FromSeconds(3), lease.Metrics.GlobalCpuTime.User);
		Assert.AreEqual(TimeSpan.FromSeconds(2), lease.Metrics.GlobalCpuTime.System);
		Assert.AreEqual(TimeSpan.FromSeconds(1), lease.Metrics.GlobalCpuTime.Idle);
	}
	
	[TestMethod]
	public async Task SetOutcome_WithoutMetrics_Async()
	{
		ILease? lease = await CreateLeaseAsync();
		
		Assert.IsTrue(await LeaseCollection.TrySetOutcomeAsync(lease.Id, DateTime.UtcNow, LeaseOutcome.Failed, LeaseOutcomeReason.None, null, null));
		lease = await LeaseCollection.GetAsync(lease.Id);
		Assert.IsNull(lease!.Metrics);
		Assert.AreEqual(LeaseOutcome.Failed, lease.Outcome);
	}

	[TestMethod]
	public async Task GetMany_Empty_Async()
	{
		IReadOnlyDictionary<LeaseId, ILease> result = await LeaseCollection.GetManyAsync(Array.Empty<LeaseId>());
		Assert.AreEqual(0, result.Count);
	}

	[TestMethod]
	public async Task GetMany_FoundAndMissing_Async()
	{
		ILease lease1 = await CreateLeaseAsync(LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaaa"), "lease1");
		ILease lease2 = await CreateLeaseAsync(LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaab"), "lease2");
		LeaseId missing = LeaseId.Parse("cccccccccccccccccccccccc");

		IReadOnlyDictionary<LeaseId, ILease> result = await LeaseCollection.GetManyAsync([lease1.Id, lease2.Id, missing]);

		Assert.AreEqual(2, result.Count);
		Assert.AreEqual("lease1", result[lease1.Id].Name);
		Assert.AreEqual("lease2", result[lease2.Id].Name);
		Assert.IsFalse(result.ContainsKey(missing));
	}

	[TestMethod]
	public async Task GetMany_Duplicates_Async()
	{
		ILease lease = await CreateLeaseAsync(LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaaa"), "lease1");

		IReadOnlyDictionary<LeaseId, ILease> result = await LeaseCollection.GetManyAsync([lease.Id, lease.Id, lease.Id]);

		Assert.AreEqual(1, result.Count);
	}

	[TestMethod]
	public async Task GetMany_IncludesPayload_Async()
	{
		byte[] payload = [1, 2, 3, 4, 5];
		ILease lease = await CreateLeaseAsync(LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaaa"), "lease1", payload);

		IReadOnlyDictionary<LeaseId, ILease> result = await LeaseCollection.GetManyAsync([lease.Id]);

		CollectionAssert.AreEqual(payload, result[lease.Id].Payload.ToArray());
	}

	[TestMethod]
	public async Task GetManySummaries_Empty_Async()
	{
		IReadOnlyDictionary<LeaseId, ILease> result = await LeaseCollection.GetManySummariesAsync(Array.Empty<LeaseId>());
		Assert.AreEqual(0, result.Count);
	}

	[TestMethod]
	public async Task GetManySummaries_FoundAndMissing_Async()
	{
		ILease lease1 = await CreateLeaseAsync(LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaaa"), "lease1");
		ILease lease2 = await CreateLeaseAsync(LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaab"), "lease2");
		LeaseId missing = LeaseId.Parse("cccccccccccccccccccccccc");

		IReadOnlyDictionary<LeaseId, ILease> result = await LeaseCollection.GetManySummariesAsync([lease1.Id, lease2.Id, missing]);

		Assert.AreEqual(2, result.Count);
		Assert.AreEqual("lease1", result[lease1.Id].Name);
		Assert.AreEqual("lease2", result[lease2.Id].Name);
		Assert.IsFalse(result.ContainsKey(missing));
	}

	[TestMethod]
	public async Task GetManySummaries_ProjectsOutPayload_Async()
	{
		byte[] payload = [1, 2, 3, 4, 5];
		LeaseCpuTime cpuTime = new(TimeSpan.FromSeconds(3), TimeSpan.FromSeconds(2), TimeSpan.FromSeconds(1));
		LeaseMetrics metrics = new(TimeSpan.FromSeconds(10), TimeSpan.FromSeconds(20), 5, 0.59, cpuTime);

		ILease lease = await CreateLeaseAsync(LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaaa"), "lease1", payload);
		Assert.IsTrue(await LeaseCollection.TrySetOutcomeAsync(lease.Id, DateTime.UtcNow, LeaseOutcome.Success, LeaseOutcomeReason.None, [9, 9, 9], metrics));

		IReadOnlyDictionary<LeaseId, ILease> result = await LeaseCollection.GetManySummariesAsync([lease.Id]);

		ILease projected = result[lease.Id];
		Assert.AreEqual(0, projected.Payload.Length);
		Assert.AreEqual(0, projected.Output.Length);
		Assert.IsNull(projected.Metrics);
		Assert.AreEqual("lease1", projected.Name);
		Assert.AreEqual(LeaseOutcome.Success, projected.Outcome);
	}

	[TestMethod]
	public async Task Kind_FromPayload_Async()
	{
		(IMessage Message, string Kind)[] cases =
		[
			(new ExecuteJobTask(), "ExecuteJobTask"),
			(new ComputeTask(), "ComputeTask"),
			(new ConformTask(), "ConformTask"),
			(new UpgradeTask(), "UpgradeTask"),
			(new ShutdownTask(), "ShutdownTask"),
			(new RestartTask(), "RestartTask"),
		];

		for (int idx = 0; idx < cases.Length; idx++)
		{
			LeaseId id = LeaseId.Parse($"aaaaaaaaaaaaaaaaaaaaaaa{idx}");
			await CreateLeaseAsync(id, "lease", Any.Pack(cases[idx].Message).ToByteArray());

			ILease? lease = await LeaseCollection.GetAsync(id);
			Assert.AreEqual(cases[idx].Kind, lease!.Kind);

			lease = (await LeaseCollection.GetManySummariesAsync([id]))[id];
			Assert.AreEqual(cases[idx].Kind, lease.Kind);
		}

		Assert.AreEqual("ExecuteJobTask", LeaseKinds.ExecuteJob);
		Assert.AreEqual("ComputeTask", LeaseKinds.Compute);
		Assert.AreEqual("ConformTask", LeaseKinds.Conform);
		Assert.AreEqual("UpgradeTask", LeaseKinds.Upgrade);
		Assert.AreEqual("ShutdownTask", LeaseKinds.Shutdown);
		Assert.AreEqual("RestartTask", LeaseKinds.Restart);
	}

	[TestMethod]
	public async Task Kind_ForeignMessageType_UsesItsName_Async()
	{
		ILease lease = await CreateLeaseAsync(LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaaa"), "lease1", Any.Pack(new StringValue { Value = "x" }).ToByteArray());
		Assert.AreEqual("google.protobuf.StringValue", lease.Kind);
		Assert.AreEqual("google.protobuf.StringValue", (await LeaseCollection.GetAsync(lease.Id))!.Kind);
	}

	[TestMethod]
	public async Task Kind_UnparseableOrEmptyPayload_IsNull_Async()
	{
		ILease lease = await CreateLeaseAsync(LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaaa"), "lease1", [1, 2, 3, 4, 5]);
		Assert.IsNull(lease.Kind);
		Assert.IsNull((await LeaseCollection.GetAsync(lease.Id))!.Kind);

		lease = await CreateLeaseAsync(LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaab"), "lease2", []);
		Assert.IsNull(lease.Kind);
	}

	[TestMethod]
	public void Kind_TypeUrlEdgeCases()
	{
		Assert.AreEqual("ComputeTask", LeaseKinds.FromPayload(new Any { TypeUrl = "type.googleapis.com/ComputeTask" }.ToByteArray()));
		Assert.AreEqual("ComputeTask", LeaseKinds.FromPayload(new Any { TypeUrl = "type.example.com/a/b/ComputeTask" }.ToByteArray()));
		Assert.AreEqual("ComputeTask", LeaseKinds.FromPayload(new Any { TypeUrl = "/ComputeTask" }.ToByteArray()));
		Assert.IsNull(LeaseKinds.FromPayload(new Any { TypeUrl = "type.googleapis.com/" }.ToByteArray()));
		Assert.IsNull(LeaseKinds.FromPayload(new Any { TypeUrl = "ComputeTask" }.ToByteArray()));
		Assert.IsNull(LeaseKinds.FromPayload(new Any().ToByteArray()));
		Assert.IsNull(LeaseKinds.FromPayload([]));
	}

	[TestMethod]
	public async Task Kind_StoredAsStringAndOmittedWhenUnknown_Async()
	{
		IMongoCollection<BsonDocument> raw = ServiceProvider.GetRequiredService<IMongoService>().GetCollection<BsonDocument>("Leases");

		await CreateLeaseAsync(LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaaa"), "known", Any.Pack(new ComputeTask()).ToByteArray());
		await CreateLeaseAsync(LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaab"), "unknown", [1, 2, 3]);

		BsonDocument known = await raw.Find(Builders<BsonDocument>.Filter.Eq("Name", "known")).FirstAsync();
		Assert.AreEqual("ComputeTask", known["Kind"].AsString);

		BsonDocument unknown = await raw.Find(Builders<BsonDocument>.Filter.Eq("Name", "unknown")).FirstAsync();
		Assert.IsFalse(unknown.Contains("Kind"));
	}

	[TestMethod]
	public async Task Kind_LegacyDocumentWithoutKind_Deserializes_Async()
	{
		IMongoCollection<BsonDocument> raw = ServiceProvider.GetRequiredService<IMongoService>().GetCollection<BsonDocument>("Leases");
		await CreateLeaseAsync(LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaaa"), "legacy", Any.Pack(new ComputeTask()).ToByteArray());
		await raw.UpdateOneAsync(Builders<BsonDocument>.Filter.Eq("Name", "legacy"), Builders<BsonDocument>.Update.Unset("Kind"));

		ILease? lease = await LeaseCollection.GetAsync(LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaaa"));
		Assert.IsNotNull(lease);
		Assert.IsNull(lease.Kind);
		Assert.AreEqual("legacy", lease.Name);
	}

	private Task<ILease> CreateLeaseAsync()
	{
		return CreateLeaseAsync(LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaaa"), "lease1");
	}

	private Task<ILease> CreateLeaseAsync(LeaseId id, string name, byte[]? payload = null)
	{
		return LeaseCollection.AddAsync(id, null, name, new AgentId("agent1"),
			SessionId.Parse("bbbbbbbbbbbbbbbbbbbbbbbb"), null, null, null, DateTime.UtcNow, payload ?? Array.Empty<byte>());
	}
}