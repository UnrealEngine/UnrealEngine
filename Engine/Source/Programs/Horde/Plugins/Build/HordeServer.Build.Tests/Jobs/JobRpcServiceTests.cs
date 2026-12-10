// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Security.Claims;
using EpicGames.Horde.Agents;
using Grpc.Core;
using Horde.Common.Rpc;
using HordeCommon.Rpc.Messages;
using HordeServer.Agents;
using HordeServer.Agents.Pools;
using HordeServer.Jobs;
using HordeServer.Projects;
using HordeServer.Streams;
using HordeServer.Utilities;
using HordeServer.VersionControl.Perforce;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;

namespace HordeServer.Tests.Jobs;

/// <summary>
/// UpdateAgentWorkspaces takes the agent id from the request and answers with the Perforce credentials of the cluster
/// that agent syncs from, so it must only serve the agent's own session.
/// </summary>
[TestClass]
public class JobRpcServiceTests : BuildTestSetup
{
	private const string ClusterServer = "ssl:perforce-test:1666";
	private const string WorkspaceIdentifier = "Test-Workspace";
	private const string ServiceUser = "svc.build";
	private const string ServicePassword = "secret-password";
	private const string ServiceTicket = "secret-ticket";

	private IPool _pool = default!;
	private IServiceScope? _scope;
	private JobRpcService _jobRpcService = default!;

	[TestInitialize]
	public async Task SetupAsync()
	{
		_pool = await CreatePoolAsync(new PoolConfig { Name = "updateWorkspacesPool" });

		await UpdateConfigAsync(config =>
		{
			BuildConfig buildConfig = config.Plugins.GetBuildConfig();

			buildConfig.PerforceClusters.Clear();
			buildConfig.PerforceClusters.Add(new PerforceCluster
			{
				Name = PerforceCluster.DefaultName,
				Servers = [new PerforceServer { ServerAndPort = ClusterServer }],
				Credentials = [new PerforceCredentials { UserName = ServiceUser, Password = ServicePassword, Ticket = ServiceTicket }]
			});

			buildConfig.Projects.Clear();
			buildConfig.Projects.Add(new ProjectConfig
			{
				Streams =
				[
					new StreamConfig
					{
						WorkspaceTypes = new Dictionary<string, WorkspaceConfig>
						{
							[WorkspaceIdentifier] = new WorkspaceConfig { Identifier = WorkspaceIdentifier, Stream = "//Test/Main", UseAutoSdk = false }
						},
						AgentTypes = new Dictionary<string, AgentConfig>
						{
							["at1"] = new AgentConfig { Pool = _pool.Id, Workspace = WorkspaceIdentifier }
						}
					}
				]
			});
		});

		// Otherwise SelectServerAsync finds no candidate entry for the cluster and falls back to resolving the
		// server over the network.
		PerforceLoadBalancer loadBalancer = ServiceProvider.GetRequiredService<PerforceLoadBalancer>();
		loadBalancer._p4InfoProbeOverride = (serverAndPort, cancellationToken) => Task.FromResult(new PerforceLoadBalancer.ServerHealth(PerforceServerStatus.Healthy, "Stubbed probe"));
		await loadBalancer.UpdateHealthTestOnlyAsync(PerforceCluster.DefaultName, ClusterServer, null, CancellationToken.None);

		// The service reads its config through IOptionsSnapshot, which is scoped. Created after the config update so
		// the snapshot sees the cluster above.
		_scope = ServiceProvider.CreateScope();
		_jobRpcService = ActivatorUtilities.CreateInstance<JobRpcService>(_scope.ServiceProvider);
	}

	/// <inheritdoc/>
	public override async ValueTask DisposeAsync()
	{
		_scope?.Dispose();
		_scope = null;

		await base.DisposeAsync();
		GC.SuppressFinalize(this);
	}

	private static ServerCallContext GetContext(params Claim[] claims)
	{
		return new ServerCallContextStub(new ClaimsPrincipal(new ClaimsIdentity(claims, "TestAuthType")));
	}

	private static Claim GetSessionClaim(IAgent agent)
	{
		return new Claim(HordeClaimTypes.AgentSessionId, agent.SessionId!.Value.ToString());
	}

	private static ServerCallContext GetSessionContext(IAgent agent)
	{
		return GetContext(GetSessionClaim(agent));
	}

	/// <summary>
	/// Creates an agent in the pool which has already conformed the workspace the pool requires
	/// </summary>
	private async Task<IAgent> CreateConformedAgentAsync()
	{
		IAgent agent = await CreateAgentAsync(_pool);

		BuildConfig buildConfig = ServiceProvider.GetRequiredService<IOptionsMonitor<BuildConfig>>().CurrentValue;
		List<AgentWorkspaceInfo> workspaces = [.. await PoolService.GetWorkspacesAsync(agent, Clock.UtcNow, buildConfig, CancellationToken.None)];
		Assert.AreEqual(1, workspaces.Count);

		IAgent? updatedAgent = await agent.TryUpdateWorkspacesAsync(workspaces, false);
		Assert.IsNotNull(updatedAgent);
		Assert.AreEqual(1, updatedAgent.Workspaces.Count);
		return updatedAgent;
	}

	/// <summary>
	/// Request reporting no workspaces. That never matches the required set, so the server always answers with the
	/// pending workspaces and their credentials: this is the request used to read another agent's credentials.
	/// </summary>
	private static RpcUpdateAgentWorkspacesRequest CreateEmptyRequest(IAgent agent)
	{
		return new RpcUpdateAgentWorkspacesRequest { AgentId = agent.Id.ToString() };
	}

	/// <summary>
	/// Request reporting exactly the workspaces the agent is required to have, as a driver does once its conform has
	/// finished. The server takes that as the conform being complete and clears any conform requested for the agent.
	/// </summary>
	private async Task<RpcUpdateAgentWorkspacesRequest> CreateConformedRequestAsync(IAgent agent)
	{
		RpcUpdateAgentWorkspacesRequest request = new() { AgentId = agent.Id.ToString(), RemoveUntrackedFiles = true };
		Assert.IsTrue(await ConformTaskSource.GetWorkspacesAsync(agent, request.Workspaces, CancellationToken.None));
		Assert.AreEqual(1, request.Workspaces.Count);
		return request;
	}

	private async Task<IAgent> GetAgentAsync(IAgent agent)
	{
		IAgent? currentAgent = await AgentService.GetAgentAsync(agent.Id);
		Assert.IsNotNull(currentAgent);
		return currentAgent;
	}

	/// <summary>
	/// Sends the request reporting no workspaces for an agent holding one, and checks that it is refused without the
	/// agent's stored workspaces being replaced.
	/// </summary>
	private async Task AssertDeniedAndUnchangedAsync(IAgent agent, ServerCallContext context)
	{
		StructuredRpcException ex = await Assert.ThrowsExactlyAsync<StructuredRpcException>(() => _jobRpcService.UpdateAgentWorkspaces(CreateEmptyRequest(agent), context));
		Assert.AreEqual(StatusCode.PermissionDenied, ex.StatusCode);

		// An accepted call would have stored the empty list from the request
		Assert.AreEqual(1, (await GetAgentAsync(agent)).Workspaces.Count);
	}

	[TestMethod]
	public async Task UpdateAgentWorkspaces_WithOwnSession_ReturnsPendingWorkspacesAsync()
	{
		IAgent agent = await CreateAgentAsync(_pool);

		RpcUpdateAgentWorkspacesResponse response = await _jobRpcService.UpdateAgentWorkspaces(CreateEmptyRequest(agent), GetSessionContext(agent));

		// Shows that the response does carry the cluster credentials, which is what the denied cases below protect
		Assert.IsTrue(response.Retry);
		Assert.AreEqual(1, response.PendingWorkspaces.Count);

		RpcAgentWorkspace workspace = response.PendingWorkspaces[0];
		Assert.AreEqual(WorkspaceIdentifier, workspace.Identifier);
		Assert.AreEqual(ServiceUser, workspace.UserName);
		Assert.AreEqual(ServicePassword, workspace.Password);
		Assert.AreEqual(ServiceTicket, workspace.Ticket);
	}

	[TestMethod]
	public async Task UpdateAgentWorkspaces_WithOwnSessionAndRequiredWorkspaces_CompletesConformAsync()
	{
		IAgent agent = await CreateAgentAsync(_pool);
		agent = Deref(await agent.TryUpdateAsync(new UpdateAgentOptions(RequestFullConform: true)));
		Assert.AreEqual(0, agent.Workspaces.Count);

		RpcUpdateAgentWorkspacesRequest request = await CreateConformedRequestAsync(agent);
		RpcUpdateAgentWorkspacesResponse response = await _jobRpcService.UpdateAgentWorkspaces(request, GetSessionContext(agent));

		Assert.IsFalse(response.Retry);
		Assert.AreEqual(0, response.PendingWorkspaces.Count);

		IAgent currentAgent = await GetAgentAsync(agent);
		Assert.AreEqual(1, currentAgent.Workspaces.Count);
		Assert.IsFalse(currentAgent.RequestFullConform);
	}

	[TestMethod]
	public async Task UpdateAgentWorkspaces_WithoutSessionClaim_IsDeniedAsync()
	{
		IAgent agent = await CreateConformedAgentAsync();

		// Admin rights are not a substitute for the agent's session
		await AssertDeniedAndUnchangedAsync(agent, ServerCallContextStub.ForAdmin());
	}

	[TestMethod]
	public async Task UpdateAgentWorkspaces_WithAgentClaimOnly_IsDeniedAsync()
	{
		IAgent agent = await CreateConformedAgentAsync();

		// The claim carried by an agent's long-lived registration token, which is not bound to a session
		await AssertDeniedAndUnchangedAsync(agent, GetContext(HordeClaims.GetAgentClaim(agent.Id).ToClaim()));
	}

	[TestMethod]
	public async Task UpdateAgentWorkspaces_WithAnotherAgentsSession_IsDeniedAsync()
	{
		IAgent victim = await CreateConformedAgentAsync();
		IAgent other = await CreateAgentAsync(_pool);
		Assert.AreNotEqual(victim.Id, other.Id);
		Assert.AreNotEqual(victim.SessionId, other.SessionId);

		await AssertDeniedAndUnchangedAsync(victim, GetSessionContext(other));

		// Being an admin as well does not help
		await AssertDeniedAndUnchangedAsync(victim, GetContext(HordeClaims.AdminClaim.ToClaim(), GetSessionClaim(other)));
	}

	[TestMethod]
	public async Task UpdateAgentWorkspaces_WhenDenied_DoesNotDiscloseSessionIdAsync()
	{
		IAgent agent = await CreateConformedAgentAsync();

		StructuredRpcException ex = await Assert.ThrowsExactlyAsync<StructuredRpcException>(() => _jobRpcService.UpdateAgentWorkspaces(CreateEmptyRequest(agent), ServerCallContextStub.ForAdmin()));
		Assert.AreEqual(StatusCode.PermissionDenied, ex.StatusCode);
		Assert.IsFalse(ex.Status.Detail.Contains(agent.SessionId!.Value.ToString(), StringComparison.Ordinal));
	}

	[TestMethod]
	public async Task UpdateAgentWorkspaces_WhenDenied_DoesNotClearRequestedConformAsync()
	{
		IAgent agent = await CreateConformedAgentAsync();
		agent = Deref(await agent.TryUpdateAsync(new UpdateAgentOptions(RequestFullConform: true)));
		Assert.IsTrue(agent.RequestFullConform);

		// No credentials come back for this request, but accepting it would cancel the conform requested for the agent
		RpcUpdateAgentWorkspacesRequest request = await CreateConformedRequestAsync(agent);

		StructuredRpcException ex = await Assert.ThrowsExactlyAsync<StructuredRpcException>(() => _jobRpcService.UpdateAgentWorkspaces(request, ServerCallContextStub.ForAdmin()));
		Assert.AreEqual(StatusCode.PermissionDenied, ex.StatusCode);

		Assert.IsTrue((await GetAgentAsync(agent)).RequestFullConform);
	}

	[TestMethod]
	public async Task UpdateAgentWorkspaces_WithExpiredSession_IsDeniedAsync()
	{
		IAgent agent = await CreateConformedAgentAsync();
		ServerCallContext context = GetSessionContext(agent);

		await Clock.AdvanceAsync(TimeSpan.FromMinutes(20));

		// The session must still be the agent's current one, so that it is the expiry which denies the call
		IAgent expiredAgent = await GetAgentAsync(agent);
		Assert.AreEqual(agent.SessionId, expiredAgent.SessionId);
		Assert.IsFalse(expiredAgent.IsSessionValid(Clock.UtcNow));

		await AssertDeniedAndUnchangedAsync(agent, context);
	}

	[TestMethod]
	public async Task UpdateAgentWorkspaces_WithTerminatedSession_IsDeniedAsync()
	{
		IAgent agent = await CreateConformedAgentAsync();
		ServerCallContext context = GetSessionContext(agent);

		Assert.IsNotNull(await agent.TryTerminateSessionAsync());
		Assert.IsNull((await GetAgentAsync(agent)).SessionId);

		await AssertDeniedAndUnchangedAsync(agent, context);
	}

	[TestMethod]
	public async Task UpdateAgentWorkspaces_WithReplacedSession_IsDeniedAsync()
	{
		IAgent agent = await CreateConformedAgentAsync();
		ServerCallContext staleContext = GetSessionContext(agent);

		// The agent reconnecting, which ends the session a driver started earlier is still holding a token for
		IAgent newAgent = await AgentService.CreateSessionAsync(await GetAgentAsync(agent), new RpcAgentCapabilities(), null);
		Assert.IsNotNull(newAgent.SessionId);
		Assert.AreNotEqual(agent.SessionId, newAgent.SessionId);

		await AssertDeniedAndUnchangedAsync(agent, staleContext);
	}

	/// <summary>
	/// Not a test of the session check: pins that an unknown agent is reported as such before authorization, as the
	/// conform driver's callers and UpdateSession already expect.
	/// </summary>
	[TestMethod]
	public async Task UpdateAgentWorkspaces_WithUnknownAgent_IsOutOfRangeAsync()
	{
		RpcUpdateAgentWorkspacesRequest request = new() { AgentId = new AgentId("no-such-agent").ToString() };

		StructuredRpcException ex = await Assert.ThrowsExactlyAsync<StructuredRpcException>(() => _jobRpcService.UpdateAgentWorkspaces(request, ServerCallContextStub.ForAdmin()));
		Assert.AreEqual(StatusCode.OutOfRange, ex.StatusCode);
	}
}
