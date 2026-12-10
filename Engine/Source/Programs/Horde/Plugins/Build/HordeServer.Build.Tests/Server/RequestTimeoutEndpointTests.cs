// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Grpc.AspNetCore.Server;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Http.Timeouts;
using Microsoft.AspNetCore.Routing;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;

namespace HordeServer.Tests.Server
{
	[TestClass]
	public class RequestTimeoutEndpointTests
	{
		[TestMethod]
		public async Task EndpointTimeoutMetadataIsValidAsync()
		{
			await using FakeHordeWebApp app = new FakeHordeWebApp();
			using HttpClient client = app.CreateHttpClient();

			IReadOnlyList<Endpoint> endpoints = app.ServiceProvider.GetRequiredService<EndpointDataSource>().Endpoints;
			RequestTimeoutOptions options = app.ServiceProvider.GetRequiredService<IOptionsMonitor<RequestTimeoutOptions>>().CurrentValue;

			// Long polls and streams would break under the default timeout, so every gRPC endpoint must opt out
			List<Endpoint> grpcEndpoints = endpoints.Where(x => x.Metadata.GetMetadata<GrpcMethodMetadata>() != null).ToList();
			CollectionAssert.IsSubsetOf(new[] { "HealthService", "JobRpcService", "RpcService", "LogRpcService", "AgentRelayService", "EnrollmentRpc" }, grpcEndpoints.Select(x => x.Metadata.GetMetadata<GrpcMethodMetadata>()!.ServiceType.Name).Distinct().ToList());
			foreach (Endpoint endpoint in grpcEndpoints)
			{
				Assert.IsNotNull(endpoint.Metadata.GetMetadata<DisableRequestTimeoutAttribute>());
			}

			// A policy name without a registered policy throws on every request to the endpoint
			foreach (Endpoint endpoint in endpoints)
			{
				string? policyName = endpoint.Metadata.GetMetadata<RequestTimeoutAttribute>()?.PolicyName;
				if (policyName != null)
				{
					Assert.IsTrue(options.Policies.ContainsKey(policyName));
				}
			}
		}
	}
}
