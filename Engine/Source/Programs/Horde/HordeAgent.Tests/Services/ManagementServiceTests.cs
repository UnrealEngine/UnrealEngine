// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using System.Net;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using HordeAgent.Services;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace HordeAgent.Tests.Services;

internal class HttpListenerRequestStub(Uri? url) : IHttpListenerRequest
{
	public Uri? Url { get; } = url;
}

internal class HttpListenerResponseStub : IHttpListenerResponse
{
	public string? ContentType { get; set; }
	public int StatusCode { get; set; }
	public long ContentLength64 { get; set; }
	public WebHeaderCollection Headers { get; set; } = [];
	public CookieCollection Cookies { get; set; } = new();
	public Stream OutputStream { get; } = new MemoryStream();
	public void Close()
	{
	}
}

[TestClass]
public sealed class ManagementServiceTests
{
	private readonly WorkerServiceStub _workerServiceStub = new();
	
	[TestMethod]
	public async Task HttpRequest_NotFound_Async()
	{
		(ErrorResponse? res, IHttpListenerResponse? httpRes) = await RequestAdminAsync<ErrorResponse>("http://localhost/not-found");
		Assert.AreEqual(404, httpRes.StatusCode);
		Assert.IsFalse(res!.Success);
		Assert.AreEqual("application/json", httpRes.ContentType);
		Assert.AreEqual("Not Found", res.Message);
	}
	
	[TestMethod]
	public async Task HttpRequest_HealthCheck_Async()
	{
		{
			_workerServiceStub.IsConnected = true;
			(HealthCheckResponse? res, IHttpListenerResponse? httpRes) = await RequestHealthAsync<HealthCheckResponse>("http://localhost/");
			Assert.AreEqual(200, httpRes.StatusCode);
			Assert.IsTrue(res!.IsHealthy);
			Assert.IsTrue(res.IsConnected);
		}
		{
			_workerServiceStub.IsConnected = false;
			(HealthCheckResponse? res, IHttpListenerResponse? httpRes) = await RequestHealthAsync<HealthCheckResponse>("http://localhost/");
			Assert.AreEqual(503, httpRes.StatusCode);
			Assert.IsFalse(res!.IsHealthy);
			Assert.IsFalse(res.IsConnected);
		}
	}
	
	private Task<(T?, IHttpListenerResponse)> RequestAdminAsync<T>(string path)
	{
		return RequestAsync<T>(path, (ms, req, res) => ms.TestAdminRouteAsync(req, res));
	}
	
	private Task<(T?, IHttpListenerResponse)> RequestHealthAsync<T>(string path)
	{
		return RequestAsync<T>(path, (ms, req, res) => ms.TestHealthRouteAsync(req, res));
	}
	
	private async Task<(T?, IHttpListenerResponse)> RequestAsync<T>(string path, Func<ManagementService, IHttpListenerRequest, IHttpListenerResponse, Task> cb)
	{
		await using ManagementService ms = GetMs();
		HttpListenerRequestStub req = new(new Uri(path));
		HttpListenerResponseStub res = new();
		await cb(ms, req, res);
		res.OutputStream.Position = 0;
		
		T? deserialized = await JsonSerializer.DeserializeAsync<T>(res.OutputStream, ManagementService.JsonSerializerOptions, CancellationToken.None);
		return (deserialized, res);
	}
	
	private ManagementService GetMs()
	{
		AgentSettings settings = new ();
		TestOptionsMonitor<AgentSettings> settingsOpt = new(settings);
		return new ManagementService(settingsOpt, _workerServiceStub, NullLogger<ManagementService>.Instance);
	}
}
