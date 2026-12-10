// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Net;
using System.Threading.Tasks;
using Grpc.Core;
using HordeServer.Server;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Diagnostics;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Mvc;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using MongoDB.Bson;
using MongoDB.Driver;
using MongoDB.Driver.Core.Clusters;
using MongoDB.Driver.Core.Connections;
using MongoDB.Driver.Core.Servers;

namespace HordeServer.Tests.Server;

[TestClass]
public class DatabaseTimeoutExceptionTests
{
	static ConnectionId CreateConnectionId(string host = "localhost")
		=> new ConnectionId(new ServerId(new ClusterId(1), new DnsEndPoint(host, 27017)));

	// MongoDB reports an expired maxTimeMS as code 50, which the driver maps to MongoExecutionTimeoutException
	static MongoExecutionTimeoutException CreateTimeoutException()
		=> new MongoExecutionTimeoutException(CreateConnectionId(), "operation exceeded time limit");

	// Amazon DocumentDB 5.0 reports it as code 11601, which the driver does not map
	static MongoCommandException CreateDocumentDbTimeoutException()
	{
		BsonDocument result = new BsonDocument { { "ok", 0 }, { "code", 11601 }, { "errmsg", "operation was interrupted" } };
		return new MongoCommandException(CreateConnectionId(), "Command aggregate failed: operation was interrupted.", new BsonDocument("aggregate", "Test"), result);
	}

	[TestMethod]
	public void RecognisesTimeLimitErrors()
	{
		Assert.IsTrue(MongoOperationComments.IsTimeLimitExceeded(CreateTimeoutException()));
		Assert.IsTrue(MongoOperationComments.IsTimeLimitExceeded(CreateDocumentDbTimeoutException()));

		// Code 39 is a time limit on DocumentDB 8.0, but FileStreamFailed on MongoDB
		BsonDocument code39Result = new BsonDocument { { "ok", 0 }, { "code", 39 }, { "errmsg", "operation exceeded time limit" } };
		Assert.IsTrue(MongoOperationComments.IsTimeLimitExceeded(new MongoCommandException(CreateConnectionId("horde-1.abc123.us-east-1.docdb.amazonaws.com"), "Command failed", new BsonDocument("find", "Test"), code39Result)));
		Assert.IsTrue(MongoOperationComments.IsTimeLimitExceeded(new MongoCommandException(CreateConnectionId("horde.cluster-abc123.us-east-1.DOCDB.amazonaws.com"), "Command failed", new BsonDocument("find", "Test"), code39Result)));
		Assert.IsFalse(MongoOperationComments.IsTimeLimitExceeded(new MongoCommandException(CreateConnectionId(), "Command failed", new BsonDocument("find", "Test"), code39Result)));
		Assert.IsFalse(MongoOperationComments.IsTimeLimitExceeded(new MongoCommandException(CreateConnectionId("docdb.amazonaws.com.example.com"), "Command failed", new BsonDocument("find", "Test"), code39Result)));

		BsonDocument otherResult = new BsonDocument { { "ok", 0 }, { "code", 2 }, { "errmsg", "bad value" } };
		Assert.IsFalse(MongoOperationComments.IsTimeLimitExceeded(new MongoCommandException(CreateConnectionId(), "Command failed", new BsonDocument("find", "Test"), otherResult)));
	}

	static IEnumerable<Exception> CreateTimeLimitExceptions()
		=> new Exception[] { CreateTimeoutException(), CreateDocumentDbTimeoutException() };

	[TestMethod]
	public void RestMapsToGatewayTimeout()
	{
		foreach (Exception error in CreateTimeLimitExceptions())
		{
			DefaultHttpContext httpContext = new DefaultHttpContext();
			httpContext.Features.Set<IExceptionHandlerPathFeature>(new ExceptionHandlerFeature { Error = error, Path = "/api/v1/test" });

			ExceptionController controller = new ExceptionController(NullLogger<ExceptionController>.Instance);
			controller.ControllerContext = new ControllerContext { HttpContext = httpContext };

			ObjectResult result = (ObjectResult)controller.Exception();
			Assert.AreEqual((int)HttpStatusCode.GatewayTimeout, result.StatusCode);
		}
	}

	[TestMethod]
	public async Task GrpcMapsToDeadlineExceededAsync()
	{
		Startup.GrpcExceptionInterceptor interceptor = new Startup.GrpcExceptionInterceptor(NullLogger<Startup.GrpcExceptionInterceptor>.Instance);
		ServerCallContext context = ServerCallContextStub.ForAdmin();

		foreach (Exception error in CreateTimeLimitExceptions())
		{
			RpcException ex = await Assert.ThrowsExactlyAsync<RpcException>(() => interceptor.UnaryServerHandler<string, string>("request", context, (request, context) => throw error));
			Assert.AreEqual(StatusCode.DeadlineExceeded, ex.StatusCode);
		}
	}
}
