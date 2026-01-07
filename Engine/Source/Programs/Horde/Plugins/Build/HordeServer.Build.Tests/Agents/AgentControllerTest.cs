// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Horde.Agents;
using HordeServer.Agents;
using Microsoft.AspNetCore.Mvc;

namespace HordeServer.Tests.Agents;

[TestClass]
public class AgentControllerDbTest : BuildTestSetup
{
	[TestMethod]
	public async Task UpdateAgentAsync()
	{
		Fixture fixture = await CreateFixtureAsync();
		IAgent fixtureAgent = fixture.Agent1;

		ActionResult<object> obj = await AgentsController.GetAgentAsync(fixtureAgent.Id);
		GetAgentResponse getRes = (obj.Value as GetAgentResponse)!;
		Assert.AreEqual(fixture!.Agent1Name.ToUpper(), getRes.Name);
		Assert.IsNull(getRes.Comment);

		UpdateAgentRequest updateReq = new(Comment: "foo bar baz");
		await AgentsController.UpdateAgentAsync(fixtureAgent.Id, updateReq);

		obj = await AgentsController.GetAgentAsync(fixtureAgent.Id);
		getRes = (obj.Value as GetAgentResponse)!;
		Assert.AreEqual("foo bar baz", getRes.Comment);
	}

	[TestMethod]
	public async Task UpdateAgentFullConformWithDiskSpaceNeededAsync()
	{
		Fixture fixture = await CreateFixtureAsync();
		IAgent agent = fixture.Agent1;

		GetAgentResponse response = Deref((await AgentsController.GetAgentAsync(agent.Id)).Value as GetAgentResponse);
		Assert.IsFalse(response.PendingFullConform);
		Assert.IsFalse(response.PendingConformSkipWhenDiskFreeSpaceIsAvailable);

		await AgentsController.UpdateAgentAsync(agent.Id, new UpdateAgentRequest(RequestFullConform: true, RequestConformSkipWhenAvailableFreeDiskSpace: true));

		response = Deref((await AgentsController.GetAgentAsync(agent.Id)).Value as GetAgentResponse);
		Assert.IsTrue(response.PendingFullConform);
		Assert.IsTrue(response.PendingConformSkipWhenDiskFreeSpaceIsAvailable);
	}

	[TestMethod]
	public async Task UpdateAgentFullConformWithoutDiskSpaceNeededAsync()
	{
		Fixture fixture = await CreateFixtureAsync();
		IAgent agent = fixture.Agent1;

		GetAgentResponse response = Deref((await AgentsController.GetAgentAsync(agent.Id)).Value as GetAgentResponse);
		Assert.IsFalse(response.PendingFullConform);
		Assert.IsFalse(response.PendingConformSkipWhenDiskFreeSpaceIsAvailable);

		await AgentsController.UpdateAgentAsync(agent.Id, new UpdateAgentRequest(RequestFullConform: true));

		response = Deref((await AgentsController.GetAgentAsync(agent.Id)).Value as GetAgentResponse);
		Assert.IsTrue(response.PendingFullConform);
		Assert.IsFalse(response.PendingConformSkipWhenDiskFreeSpaceIsAvailable);
	}

	[TestMethod]
	public async Task UpdateAgentIgnoreDiskSpaceNeededWhenNotFullConformAsync()
	{
		Fixture fixture = await CreateFixtureAsync();
		IAgent agent = fixture.Agent1;

		GetAgentResponse response = Deref((await AgentsController.GetAgentAsync(agent.Id)).Value as GetAgentResponse);
		Assert.IsFalse(response.PendingFullConform);
		Assert.IsFalse(response.PendingConform);
		Assert.IsFalse(response.PendingConformSkipWhenDiskFreeSpaceIsAvailable);

		// check disk space option is ignored when a conform is not requested
		await AgentsController.UpdateAgentAsync(agent.Id, new UpdateAgentRequest(RequestConformSkipWhenAvailableFreeDiskSpace: true));

		response = Deref((await AgentsController.GetAgentAsync(agent.Id)).Value as GetAgentResponse);
		Assert.IsFalse(response.PendingFullConform);
		Assert.IsFalse(response.PendingConform);
		Assert.IsFalse(response.PendingConformSkipWhenDiskFreeSpaceIsAvailable);

		// When not a full conform check disk space option should be ignored because untracked files won't be deleted
		await AgentsController.UpdateAgentAsync(agent.Id, new UpdateAgentRequest(RequestConform: true, RequestConformSkipWhenAvailableFreeDiskSpace: true));

		response = Deref((await AgentsController.GetAgentAsync(agent.Id)).Value as GetAgentResponse);
		Assert.IsTrue(response.PendingConform);
		Assert.IsFalse(response.PendingConformSkipWhenDiskFreeSpaceIsAvailable);
	}

	[TestMethod]
	public async Task UpdateAgentSuccessiveFullConformRemovePreviousDiskSpaceNeededAsync()
	{
		Fixture fixture = await CreateFixtureAsync();
		IAgent agent = fixture.Agent1;

		GetAgentResponse response = Deref((await AgentsController.GetAgentAsync(agent.Id)).Value as GetAgentResponse);
		Assert.IsFalse(response.PendingFullConform);
		Assert.IsFalse(response.PendingConformSkipWhenDiskFreeSpaceIsAvailable);

		await AgentsController.UpdateAgentAsync(agent.Id, new UpdateAgentRequest(RequestFullConform: true, RequestConformSkipWhenAvailableFreeDiskSpace: true));

		response = Deref((await AgentsController.GetAgentAsync(agent.Id)).Value as GetAgentResponse);
		Assert.IsTrue(response.PendingFullConform);
		Assert.IsTrue(response.PendingConformSkipWhenDiskFreeSpaceIsAvailable);

		// Successive full conform request without an explicit check disk space option will remove it
		await AgentsController.UpdateAgentAsync(agent.Id, new UpdateAgentRequest(RequestFullConform: true));

		response = Deref((await AgentsController.GetAgentAsync(agent.Id)).Value as GetAgentResponse);
		Assert.IsNotNull(response);
		Assert.IsTrue(response.PendingFullConform);
		Assert.IsFalse(response.PendingConformSkipWhenDiskFreeSpaceIsAvailable);
	}

	[TestMethod]
	public async Task UpdateAgentSuccessiveConformRemovePreviousDiskSpaceNeededAsync()
	{
		Fixture fixture = await CreateFixtureAsync();
		IAgent agent = fixture.Agent1;

		GetAgentResponse response = Deref((await AgentsController.GetAgentAsync(agent.Id)).Value as GetAgentResponse);
		Assert.IsFalse(response.PendingFullConform);
		Assert.IsFalse(response.PendingConform);
		Assert.IsFalse(response.PendingConformSkipWhenDiskFreeSpaceIsAvailable);

		await AgentsController.UpdateAgentAsync(agent.Id, new UpdateAgentRequest(RequestFullConform: true, RequestConformSkipWhenAvailableFreeDiskSpace: true));

		response = Deref((await AgentsController.GetAgentAsync(agent.Id)).Value as GetAgentResponse);
		Assert.IsTrue(response.PendingFullConform);
		Assert.IsTrue(response.PendingConformSkipWhenDiskFreeSpaceIsAvailable);

		// Successive conform request will remove the check disk space option
		await AgentsController.UpdateAgentAsync(agent.Id, new UpdateAgentRequest(RequestConform: true));

		response = Deref((await AgentsController.GetAgentAsync(agent.Id)).Value as GetAgentResponse);
		Assert.IsNotNull(response);
		Assert.IsTrue(response.PendingConform);
		// The previous full conform remains but check disk space needed is removed by the new conform request
		Assert.IsTrue(response.PendingFullConform);
		Assert.IsFalse(response.PendingConformSkipWhenDiskFreeSpaceIsAvailable);
	}
}