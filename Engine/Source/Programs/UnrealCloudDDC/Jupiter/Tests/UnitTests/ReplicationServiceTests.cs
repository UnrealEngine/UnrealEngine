// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Implementation;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit;

[TestClass]
public class ReplicationServiceTests
{
	[TestMethod]
	public async Task FailedReplicatorWaitsForLaterPollWithoutBlockingOthersAsync()
	{
		await using ServiceProvider provider = new ServiceCollection().BuildServiceProvider();
		ReplicationSettings settings = new ReplicationSettings { Enabled = true };
		await using ReplicationService service = new ReplicationService(
			Mock.Of<IOptionsMonitor<ReplicationSettings>>(options => options.CurrentValue == settings),
			Mock.Of<IOptionsMonitor<ClusterSettings>>(options => options.CurrentValue == new ClusterSettings()), provider,
			Mock.Of<ILeaderElection>(leader => leader.IsThisInstanceLeader()), NullLogger<ReplicationService>.Instance);
		Mock<IReplicator> failed = Replicator("failed");
		failed.Setup(replicator => replicator.TriggerNewReplicationsAsync()).Returns(Task.FromException<bool>(new RemoteServiceException("DataStore unavailable", new InvalidOperationException())));
		Mock<IReplicator> independent = Replicator("independent");
		TaskCompletionSource<bool> pending = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
		independent.Setup(replicator => replicator.TriggerNewReplicationsAsync()).Returns(pending.Task);
		Mock<IReplicator> completed = Replicator("completed");
		completed.Setup(replicator => replicator.TriggerNewReplicationsAsync()).ReturnsAsync(true);
		service.State.Replicators.Add(failed.Object);
		service.State.Replicators.Add(independent.Object);
		service.State.Replicators.Add(completed.Object);

		TimeSpan timeout = TimeSpan.FromSeconds(10);
		Task<bool>? poll = null;
		try
		{
			poll = service.OnPollAsync(service.State, CancellationToken.None);
			await poll.WaitAsync(timeout);
			failed.Verify(replicator => replicator.TriggerNewReplicationsAsync(), Times.Once);
			independent.Verify(replicator => replicator.TriggerNewReplicationsAsync(), Times.Once);
			completed.Verify(replicator => replicator.TriggerNewReplicationsAsync(), Times.Once);
			// The next poll observes the failure. It must neither retry immediately nor overlap independent work.
			poll = service.OnPollAsync(service.State, CancellationToken.None);
			await poll.WaitAsync(timeout);
			failed.Verify(replicator => replicator.TriggerNewReplicationsAsync(), Times.Once);
			independent.Verify(replicator => replicator.TriggerNewReplicationsAsync(), Times.Once);
			completed.Verify(replicator => replicator.TriggerNewReplicationsAsync(), Times.Exactly(2));
			pending.SetResult(true);
			poll = service.OnPollAsync(service.State, CancellationToken.None);
			await poll.WaitAsync(timeout);
			failed.Verify(replicator => replicator.TriggerNewReplicationsAsync(), Times.Exactly(2));
			independent.Verify(replicator => replicator.TriggerNewReplicationsAsync(), Times.Exactly(2));
			completed.Verify(replicator => replicator.TriggerNewReplicationsAsync(), Times.Exactly(3));
		}
		finally
		{
			pending.TrySetResult(true);
			if (poll != null)
			{
				await poll.WaitAsync(timeout);
			}
		}
	}

	[TestMethod]
	public async Task SynchronousStartFailureAndSameNamedNamespacesDoNotBlockDispatchAsync()
	{
		await using ServiceProvider provider = new ServiceCollection().BuildServiceProvider();
		await using ReplicationService service = new(
			Mock.Of<IOptionsMonitor<ReplicationSettings>>(options => options.CurrentValue == new ReplicationSettings { Enabled = true }),
			Mock.Of<IOptionsMonitor<ClusterSettings>>(options => options.CurrentValue == new ClusterSettings()), provider,
			Mock.Of<ILeaderElection>(leader => leader.IsThisInstanceLeader()), NullLogger<ReplicationService>.Instance);
		Mock<IReplicator> failed = Replicator("failed");
		failed.Setup(replicator => replicator.TriggerNewReplicationsAsync()).Throws(new InvalidOperationException("start failed"));
		Mock<IReplicator> first = Replicator("same-name");
		Mock<IReplicator> second = Replicator("same-name");
		second.SetupGet(replicator => replicator.Info).Returns(new ReplicatorInfo("same-name", new NamespaceId("second"), new ReplicatorState()));
		TaskCompletionSource<bool> gate = new(TaskCreationOptions.RunContinuationsAsynchronously);
		first.Setup(replicator => replicator.TriggerNewReplicationsAsync()).Returns(gate.Task);
		second.Setup(replicator => replicator.TriggerNewReplicationsAsync()).ReturnsAsync(true);
		service.State.Replicators.AddRange(new[] { failed.Object, first.Object, second.Object });
		try
		{
			await service.OnPollAsync(service.State, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5));
			await service.OnPollAsync(service.State, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5));
			first.Verify(replicator => replicator.TriggerNewReplicationsAsync(), Times.Once);
			second.Verify(replicator => replicator.TriggerNewReplicationsAsync(), Times.Exactly(2));
			failed.Verify(replicator => replicator.TriggerNewReplicationsAsync(), Times.Exactly(2));
		}
		finally
		{
			gate.TrySetResult(true);
		}
	}

	[TestMethod]
	public async Task StopUsesLegacyReplicatorStopContractWithoutWaitingForItsPendingInitializationAsync()
	{
		await using ServiceProvider provider = new ServiceCollection().BuildServiceProvider();
		await using ReplicationService service = new(
			Mock.Of<IOptionsMonitor<ReplicationSettings>>(options => options.CurrentValue == new ReplicationSettings { Enabled = true }),
			Mock.Of<IOptionsMonitor<ClusterSettings>>(options => options.CurrentValue == new ClusterSettings()), provider,
			Mock.Of<ILeaderElection>(leader => leader.IsThisInstanceLeader()), NullLogger<ReplicationService>.Instance);
		Mock<IReplicator> legacy = Replicator("legacy");
		TaskCompletionSource<bool> pending = new(TaskCreationOptions.RunContinuationsAsynchronously);
		legacy.Setup(replicator => replicator.TriggerNewReplicationsAsync()).Returns(pending.Task);
		service.State.Replicators.Add(legacy.Object);
		try
		{
			await service.OnPollAsync(service.State, CancellationToken.None);
			await service.StopAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5));
			Assert.IsFalse(pending.Task.IsCompleted);
			legacy.Verify(replicator => replicator.StopReplicatingAsync(), Times.Once);
			legacy.Verify(replicator => replicator.Dispose(), Times.Once);
		}
		finally
		{
			pending.TrySetException(new IOException("late initialization failure"));
		}
	}

	private static Mock<IReplicator> Replicator(string name)
	{
		Mock<IReplicator> replicator = new Mock<IReplicator>();
		replicator.SetupGet(value => value.Info).Returns(new ReplicatorInfo(name, new NamespaceId("tests"), new ReplicatorState()));
		replicator.Setup(value => value.StopReplicatingAsync()).Returns(Task.CompletedTask);
		return replicator;
	}
}
