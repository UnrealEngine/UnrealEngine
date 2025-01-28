// Copyright Epic Games, Inc. All Rights Reserved.

using System.Net;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

using RoutesDict = System.Collections.Generic.Dictionary<string, System.Action<HordeAgent.Services.IHttpListenerRequest, HordeAgent.Services.IHttpListenerResponse>>;

namespace HordeAgent.Services;

#region Wrapper classes for HttpListener to make it testable
internal interface IHttpListenerRequest
{
	Uri? Url { get; }
}

internal interface IHttpListenerResponse
{
	string? ContentType { get; set;  }
	Stream OutputStream { get; }
	void Close();
}

internal class WrappedHttpListenerRequest(HttpListenerRequest impl) : IHttpListenerRequest
{
	public Uri? Url => impl.Url;
}

internal class WrappedHttpListenerResponse(HttpListenerResponse impl) : IHttpListenerResponse
{
	public string? ContentType
	{
		get => impl.ContentType;
		set => impl.ContentType = value;
	}
	
	public Stream OutputStream => impl.OutputStream;
	public void Close() => impl.Close();
}
#endregion

internal class ErrorResponse(bool success, string message)
{
	public bool Success { get; set; } = success;
	public string Message { get; set; } = message;
}

internal class HealthCheckResponse(bool isHealthy, bool isConnected)
{
	public bool IsHealthy { get; set; } = isHealthy;
	public bool IsConnected { get; set; } = isConnected;
}

/// <summary>
/// Handles agent's built-in HTTP server used for admin tasks and health check
/// </summary>
internal class ManagementService : IHostedService, IAsyncDisposable
{
	private readonly HttpListener? _adminListener;
	private readonly HttpListener? _healthListener;
	private readonly BackgroundTask? _adminTask;
	private readonly BackgroundTask? _healthTask;
	private readonly ILogger<ManagementService> _logger;
	private static readonly JsonSerializerOptions s_jsonSerializerOptions = new () { WriteIndented = true, PropertyNameCaseInsensitive = true, PropertyNamingPolicy = JsonNamingPolicy.CamelCase};
	
	private readonly RoutesDict _adminRoutes = new()
	{
		["/"] = HandleJson((_, _) => "Admin server"),
	};
	
	private readonly RoutesDict _healthRoutes;
	
	private static Action<IHttpListenerRequest, IHttpListenerResponse> HandleJson<T>(Func<IHttpListenerRequest, IHttpListenerResponse, T> callback)
	{
		return (req, res) =>
		{
			res.ContentType = "application/json";
			T result = callback(req, res);
			JsonSerializer.Serialize(res.OutputStream, result, s_jsonSerializerOptions);
		};
	}
	
	/// <summary>
	/// Constructor
	/// </summary>
	public ManagementService(IOptionsMonitor<AgentSettings> settings, IWorkerService workerService, ILogger<ManagementService> logger)
	{
		_logger = logger;
		_healthRoutes = new RoutesDict
		{
			["/"] = HandleJson<HealthCheckResponse>((_, _) => new HealthCheckResponse(workerService.IsConnected, workerService.IsConnected)),
		};
		
		string SettingsEndpointToPrefix(string endpoint) => $"http://{endpoint}/";
		
		if (settings.CurrentValue.AdminEndpoints.Length > 0)
		{
			_adminListener = new HttpListener();
			foreach (string endpoint in settings.CurrentValue.AdminEndpoints)
			{
				_adminListener.Prefixes.Add(SettingsEndpointToPrefix(endpoint));
			}
			_logger.LogInformation("Admin HTTP server listening on {Endpoints}", String.Join(",", settings.CurrentValue.AdminEndpoints));
			_adminTask = new BackgroundTask(ct => RunServerAsync(_adminListener, _adminRoutes, ct));
		}
		
		if (settings.CurrentValue.HealthCheckEndpoints.Length > 0)
		{
			_healthListener = new HttpListener();
			foreach (string endpoint in settings.CurrentValue.HealthCheckEndpoints)
			{
				_healthListener.Prefixes.Add(SettingsEndpointToPrefix(endpoint));
			}
			_logger.LogInformation("Health check HTTP server listening on {Endpoints}", String.Join(",", settings.CurrentValue.HealthCheckEndpoints));
			_healthTask = new BackgroundTask(ct => RunServerAsync(_healthListener, _healthRoutes, ct));
		}
	}

	/// <inheritdoc/>
	public async ValueTask DisposeAsync()
	{
		_adminListener?.Close();
		_healthListener?.Close();
		
		if (_adminTask != null)
		{
			await _adminTask.DisposeAsync();
		}
		
		if (_healthTask != null)
		{
			await _healthTask.DisposeAsync();
		}
	}

	/// <inheritdoc/>
	public Task StartAsync(CancellationToken cancellationToken)
	{
		try
		{
			_adminListener?.Start();
			_healthListener?.Start();
			_adminTask?.Start();
			_healthTask?.Start();
		}
		catch (Exception e)
		{
			_logger.LogError(e, "Failed to start built-in HTTP server(s) for administration and health checks");
		}
		
		return Task.CompletedTask;
	}

	/// <inheritdoc/>
	public async Task StopAsync(CancellationToken cancellationToken)
	{
		if (_adminTask != null)
		{
			await _adminTask.StopAsync(cancellationToken);
		}
		
		if (_healthTask != null)
		{
			await _healthTask.StopAsync(cancellationToken);
		}

		_adminListener?.Stop();
		_healthListener?.Stop();
	}
	
	internal Task TestAdminRouteAsync(IHttpListenerRequest req, IHttpListenerResponse res)
	{
		return HandleRequestAsync(req, res, _adminRoutes);
	}
	
	internal Task TestHealthRouteAsync(IHttpListenerRequest req, IHttpListenerResponse res)
	{
		return HandleRequestAsync(req, res, _healthRoutes);
	}
	
	private Task HandleRequestAsync(IHttpListenerRequest req, IHttpListenerResponse res, RoutesDict routes)
	{
		try
		{
			string path = req.Url?.AbsolutePath ?? "/";
			if (routes.TryGetValue(path, out Action<IHttpListenerRequest, IHttpListenerResponse>? handler))
			{
				handler(req, res);
			}
			else
			{
				HandleJson((_, _) => new ErrorResponse(false, "Not Found"))(req, res);
			}
		}
		catch (Exception e)
		{
			HandleJson((_, _) => new ErrorResponse(false, "Internal Server Error"))(req, res);
			_logger.LogError(e, "Error while serving HTTP request for management service: {Exception}", e);
		}
		finally
		{
			res.Close();
		}
		
		return Task.CompletedTask;
	}
	
	private async Task RunServerAsync(HttpListener listener, RoutesDict routes, CancellationToken cancellationToken)
	{
		while (!cancellationToken.IsCancellationRequested)
		{
			HttpListenerContext context = await listener.GetContextAsync();
			WrappedHttpListenerRequest wrappedReq = new (context.Request);
			WrappedHttpListenerResponse wrappedRes = new (context.Response);
			await HandleRequestAsync(wrappedReq, wrappedRes, routes);
		}
	}
}
