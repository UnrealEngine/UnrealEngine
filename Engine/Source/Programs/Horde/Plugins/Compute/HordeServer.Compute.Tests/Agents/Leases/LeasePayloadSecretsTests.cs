// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Agents;
using EpicGames.Horde.Agents.Leases;
using EpicGames.Horde.Agents.Sessions;
using Google.Protobuf;
using Google.Protobuf.WellKnownTypes;
using HordeCommon.Rpc.Messages;
using HordeCommon.Rpc.Tasks;
using HordeServer.Agents.Leases;

namespace HordeServer.Tests.Agents.Leases;

[TestClass]
public class LeasePayloadSecretsTests : ComputeTestSetup
{
	static RpcAgentWorkspace CreateWorkspace()
	{
		return new RpcAgentWorkspace { Cluster = "cluster", Stream = "//Test/Main", Identifier = "ws", UserName = "user", Password = "fake-password", Ticket = "fake-ticket", ServerAndPort = "server:1666" };
	}

	static ExecuteJobTask CreateJobTask()
	{
		return new ExecuteJobTask { JobId = "aaaaaaaaaaaaaaaaaaaaaaaa", BatchId = "bbbb", LogId = "cccccccccccccccccccccccc", JobName = "Job", Token = "fake-token", Workspace = CreateWorkspace(), AutoSdkWorkspace = CreateWorkspace() };
	}

	static ComputeTask CreateComputeTask()
	{
		ComputeTask task = new ComputeTask { Encryption = ComputeEncryption.Aes, Nonce = ByteString.CopyFrom(1, 2, 3), Key = ByteString.CopyFrom(4, 5, 6), Certificate = ByteString.CopyFrom(7, 8, 9), LogId = "cccccccccccccccccccccccc", ParentLeaseId = "dddddddddddddddddddddddd", Protocol = 2, InactivityTimeoutMs = 500 };
		task.Resources["cpu"] = 4;
		return task;
	}

	static Any Unpack(byte[] payload)
	{
		return Any.Parser.ParseFrom(payload);
	}

	[TestMethod]
	public void ExecuteJobTask_ClearsTokenAndCredentials()
	{
		Any original = Any.Pack(CreateJobTask());
		byte[]? cleared = LeasePayloadSecrets.Clear(original.ToByteArray());

		Assert.IsNotNull(cleared);
		Any any = Unpack(cleared);
		Assert.AreEqual(original.TypeUrl, any.TypeUrl);

		ExecuteJobTask task = any.Unpack<ExecuteJobTask>();
		Assert.AreEqual(String.Empty, task.Token);
		Assert.IsNull(task.Workspace.Password);
		Assert.IsNull(task.Workspace.Ticket);
		Assert.IsNull(task.AutoSdkWorkspace.Password);
		Assert.IsNull(task.AutoSdkWorkspace.Ticket);

		Assert.AreEqual("aaaaaaaaaaaaaaaaaaaaaaaa", task.JobId);
		Assert.AreEqual("bbbb", task.BatchId);
		Assert.AreEqual("cccccccccccccccccccccccc", task.LogId);
		Assert.AreEqual("Job", task.JobName);
		Assert.AreEqual("user", task.Workspace.UserName);
		Assert.AreEqual("//Test/Main", task.Workspace.Stream);
		Assert.AreEqual("server:1666", task.AutoSdkWorkspace.ServerAndPort);
	}

	[TestMethod]
	public void ExecuteJobTask_WithoutWorkspaces_ClearsToken()
	{
		ExecuteJobTask source = new ExecuteJobTask { JobId = "aaaaaaaaaaaaaaaaaaaaaaaa", Token = "fake-token" };
		byte[]? cleared = LeasePayloadSecrets.Clear(Any.Pack(source).ToByteArray());

		Assert.IsNotNull(cleared);
		ExecuteJobTask task = Unpack(cleared).Unpack<ExecuteJobTask>();
		Assert.AreEqual(String.Empty, task.Token);
		Assert.AreEqual("aaaaaaaaaaaaaaaaaaaaaaaa", task.JobId);
		Assert.IsNull(task.Workspace);
	}

	[TestMethod]
	public void ComputeTask_ClearsKeyNonceAndCertificate()
	{
		Any original = Any.Pack(CreateComputeTask());
		byte[]? cleared = LeasePayloadSecrets.Clear(original.ToByteArray());

		Assert.IsNotNull(cleared);
		Any any = Unpack(cleared);
		Assert.AreEqual(original.TypeUrl, any.TypeUrl);

		ComputeTask task = any.Unpack<ComputeTask>();
		Assert.IsTrue(task.Nonce.IsEmpty);
		Assert.IsTrue(task.Key.IsEmpty);
		Assert.IsTrue(task.Certificate.IsEmpty);

		Assert.AreEqual(ComputeEncryption.Aes, task.Encryption);
		Assert.AreEqual("cccccccccccccccccccccccc", task.LogId);
		Assert.AreEqual("dddddddddddddddddddddddd", task.ParentLeaseId);
		Assert.AreEqual(2, task.Protocol);
		Assert.AreEqual(500, task.InactivityTimeoutMs);
		Assert.AreEqual(4, task.Resources["cpu"]);
	}

	[TestMethod]
	public void ConformTask_ClearsWorkspaceCredentials()
	{
		ConformTask source = new ConformTask { LogId = "cccccccccccccccccccccccc", RemoveUntrackedFiles = true, DriverName = "driver" };
		source.Workspaces.Add(CreateWorkspace());
		source.Workspaces.Add(CreateWorkspace());

		Any original = Any.Pack(source);
		byte[]? cleared = LeasePayloadSecrets.Clear(original.ToByteArray());

		Assert.IsNotNull(cleared);
		Any any = Unpack(cleared);
		Assert.AreEqual(original.TypeUrl, any.TypeUrl);

		ConformTask task = any.Unpack<ConformTask>();
		Assert.AreEqual(2, task.Workspaces.Count);
		foreach (RpcAgentWorkspace workspace in task.Workspaces)
		{
			Assert.IsNull(workspace.Password);
			Assert.IsNull(workspace.Ticket);
			Assert.AreEqual("user", workspace.UserName);
			Assert.AreEqual("//Test/Main", workspace.Stream);
		}
		Assert.AreEqual("cccccccccccccccccccccccc", task.LogId);
		Assert.IsTrue(task.RemoveUntrackedFiles);
		Assert.AreEqual("driver", task.DriverName);
	}

	[TestMethod]
	public void TasksWithoutSecrets_AreLeftAlone()
	{
		Assert.IsNull(LeasePayloadSecrets.Clear(Any.Pack(new UpgradeTask { SoftwareId = "sw", LogId = "log" }).ToByteArray()));
		Assert.IsNull(LeasePayloadSecrets.Clear(Any.Pack(new ShutdownTask { LogId = "log" }).ToByteArray()));
		Assert.IsNull(LeasePayloadSecrets.Clear(Any.Pack(new RestartTask { LogId = "log" }).ToByteArray()));
	}

	[TestMethod]
	public void AlreadyCleared_ReturnsNull()
	{
		byte[] once = LeasePayloadSecrets.Clear(Any.Pack(CreateJobTask()).ToByteArray())!;
		Assert.IsNull(LeasePayloadSecrets.Clear(once));

		byte[] computeOnce = LeasePayloadSecrets.Clear(Any.Pack(CreateComputeTask()).ToByteArray())!;
		Assert.IsNull(LeasePayloadSecrets.Clear(computeOnce));
	}

	[TestMethod]
	public void EmptyOrInvalidPayload_ReturnsNull()
	{
		Assert.IsNull(LeasePayloadSecrets.Clear(Array.Empty<byte>()));
		Assert.IsNull(LeasePayloadSecrets.Clear(new byte[] { 1, 2, 3, 4, 5 }));
		Assert.IsNull(LeasePayloadSecrets.Clear(new byte[] { 0xff, 0xff, 0xff }));
	}

	[TestMethod]
	public void MismatchedTypeUrlContent_ReturnsNull()
	{
		Any broken = new Any { TypeUrl = Any.Pack(new ExecuteJobTask()).TypeUrl, Value = ByteString.CopyFrom(0xff, 0xff, 0xff) };
		Assert.IsNull(LeasePayloadSecrets.Clear(broken.ToByteArray()));
	}

	[TestMethod]
	public async Task SetOutcome_ClearsSecretsAndKeepsTypeAsync()
	{
		byte[] jobPayload = Any.Pack(CreateJobTask()).ToByteArray();
		byte[] computePayload = Any.Pack(CreateComputeTask()).ToByteArray();
		LeaseId jobLeaseId = LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaaa");
		LeaseId computeLeaseId = LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaab");

		await AddLeaseAsync(jobLeaseId, jobPayload);
		await AddLeaseAsync(computeLeaseId, computePayload);

		Assert.IsTrue(await LeaseCollection.TrySetOutcomeAsync(jobLeaseId, DateTime.UtcNow, LeaseOutcome.Success, LeaseOutcomeReason.None, null, null));

		ILease job = (await LeaseCollection.GetAsync(jobLeaseId))!;
		Assert.AreEqual(LeaseOutcome.Success, job.Outcome);
		Assert.IsNotNull(job.FinishTime);
		Any jobAny = Any.Parser.ParseFrom(job.Payload.ToArray());
		Assert.IsTrue(jobAny.Is(ExecuteJobTask.Descriptor));
		ExecuteJobTask jobTask = jobAny.Unpack<ExecuteJobTask>();
		Assert.AreEqual(String.Empty, jobTask.Token);
		Assert.IsNull(jobTask.Workspace.Password);
		Assert.AreEqual("aaaaaaaaaaaaaaaaaaaaaaaa", jobTask.JobId);

		// A lease which has not completed keeps its secrets
		ILease running = (await LeaseCollection.GetAsync(computeLeaseId))!;
		Assert.IsNull(running.FinishTime);
		CollectionAssert.AreEqual(computePayload, running.Payload.ToArray());

		Assert.IsTrue(await LeaseCollection.TrySetOutcomeAsync(computeLeaseId, DateTime.UtcNow, LeaseOutcome.Cancelled, LeaseOutcomeReason.None, null, null));
		ILease compute = (await LeaseCollection.GetAsync(computeLeaseId))!;
		ComputeTask computeTask = Any.Parser.ParseFrom(compute.Payload.ToArray()).Unpack<ComputeTask>();
		Assert.IsTrue(computeTask.Key.IsEmpty);
		Assert.AreEqual("cccccccccccccccccccccccc", computeTask.LogId);
	}

	[TestMethod]
	public async Task SetOutcome_CompletionCallbackSeesClearedPayloadAsync()
	{
		LeaseId leaseId = LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaaa");
		await AddLeaseAsync(leaseId, Any.Pack(CreateJobTask()).ToByteArray());

		ExecuteJobTask? seen = null;
		LeaseCollection concreteCollection = (LeaseCollection)LeaseCollection;
		OnLeaseCompleteDelegate handler = lease => seen = Any.Parser.ParseFrom(lease.Payload.ToArray()).Unpack<ExecuteJobTask>();
		concreteCollection.OnLeaseComplete += handler;
		try
		{
			Assert.IsTrue(await LeaseCollection.TrySetOutcomeAsync(leaseId, DateTime.UtcNow, LeaseOutcome.Failed, LeaseOutcomeReason.None, null, null));
		}
		finally
		{
			concreteCollection.OnLeaseComplete -= handler;
		}

		Assert.IsNotNull(seen);
		Assert.AreEqual("aaaaaaaaaaaaaaaaaaaaaaaa", seen.JobId);
		Assert.AreEqual(String.Empty, seen.Token);
	}

	[TestMethod]
	public async Task SetOutcome_SecondCompletionDoesNotChangeLeaseAsync()
	{
		LeaseId leaseId = LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaaa");
		await AddLeaseAsync(leaseId, Any.Pack(CreateJobTask()).ToByteArray());

		Assert.IsTrue(await LeaseCollection.TrySetOutcomeAsync(leaseId, DateTime.UtcNow, LeaseOutcome.Success, LeaseOutcomeReason.None, null, null));
		byte[] first = (await LeaseCollection.GetAsync(leaseId))!.Payload.ToArray();

		Assert.IsFalse(await LeaseCollection.TrySetOutcomeAsync(leaseId, DateTime.UtcNow, LeaseOutcome.Failed, LeaseOutcomeReason.None, null, null));
		ILease lease = (await LeaseCollection.GetAsync(leaseId))!;
		Assert.AreEqual(LeaseOutcome.Success, lease.Outcome);
		CollectionAssert.AreEqual(first, lease.Payload.ToArray());
	}

	[TestMethod]
	public async Task SetOutcome_MissingLease_ReturnsFalseAsync()
	{
		Assert.IsFalse(await LeaseCollection.TrySetOutcomeAsync(LeaseId.Parse("cccccccccccccccccccccccc"), DateTime.UtcNow, LeaseOutcome.Success, LeaseOutcomeReason.None, null, null));
	}

	[TestMethod]
	public async Task SetOutcome_UnrecognizedPayload_IsKeptAsync()
	{
		LeaseId leaseId = LeaseId.Parse("aaaaaaaaaaaaaaaaaaaaaaaa");
		byte[] payload = [1, 2, 3, 4, 5];
		await AddLeaseAsync(leaseId, payload);

		Assert.IsTrue(await LeaseCollection.TrySetOutcomeAsync(leaseId, DateTime.UtcNow, LeaseOutcome.Success, LeaseOutcomeReason.None, null, null));
		CollectionAssert.AreEqual(payload, (await LeaseCollection.GetAsync(leaseId))!.Payload.ToArray());
	}

	Task<ILease> AddLeaseAsync(LeaseId id, byte[] payload)
	{
		return LeaseCollection.AddAsync(id, null, "lease", new AgentId("agent1"), SessionId.Parse("bbbbbbbbbbbbbbbbbbbbbbbb"), null, null, null, DateTime.UtcNow, payload);
	}
}
