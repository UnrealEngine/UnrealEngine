// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Hosting.Server;
using Microsoft.AspNetCore.Hosting.Server.Features;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.DependencyInjection.Extensions;
using Microsoft.Extensions.Hosting;
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Linq;
using System.Net;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace Gauntlet.SelfTest
{
	/// <summary>In-process stand-in for the Horde device service, on a loopback socket with an OS-assigned port.</summary>
	internal sealed class FakeDeviceService : IDisposable
	{
		sealed record FakeDevice(string Name, string Type, string IpOrHostName, bool Enabled, string[] Tags);

		sealed class ReservationRequest
		{
			public string[] DeviceTypes { get; set; }
			public string DeviceName { get; set; }
			public ReservationTags Tags { get; set; }
		}

		sealed class ReservationTags
		{
			public string[] RequiredTags { get; set; }
		}

		sealed class QuietHostLifetime : IHostLifetime
		{
			public Task WaitForStartAsync(CancellationToken CancellationToken) => Task.CompletedTask;
			public Task StopAsync(CancellationToken CancellationToken) => Task.CompletedTask;
		}

		static readonly JsonSerializerOptions JsonOptions = new JsonSerializerOptions { PropertyNamingPolicy = JsonNamingPolicy.CamelCase };
		static readonly JsonSerializerOptions RequestOptions = new JsonSerializerOptions { PropertyNameCaseInsensitive = true };
		static readonly TimeSpan StartupTimeout = TimeSpan.FromSeconds(5);
		static readonly TimeSpan ShutdownTimeout = TimeSpan.FromSeconds(5);

		readonly WebApplication App;
		readonly ConcurrentQueue<string> RequestLog = new ConcurrentQueue<string>();
		readonly ConcurrentDictionary<string, FakeDevice> Devices = new ConcurrentDictionary<string, FakeDevice>(StringComparer.OrdinalIgnoreCase);
		readonly ConcurrentDictionary<Guid, bool> Reservations = new ConcurrentDictionary<Guid, bool>();
		int DeviceCounter;
		bool bDisposed;

		public Uri BaseUri { get; }

		public IReadOnlyList<string> Requests => RequestLog.ToArray();

		public FakeDeviceService()
		{
			WebApplicationBuilder Builder = WebApplication.CreateBuilder();
			Builder.Services.RemoveAll<IHostLifetime>();
			Builder.Services.AddSingleton<IHostLifetime, QuietHostLifetime>();
			Builder.WebHost.ConfigureKestrel(Options => Options.Listen(IPAddress.Loopback, 0));
			Builder.Configuration["Logging:LogLevel:Default"] = "Warning";

			App = Builder.Build();
			App.Run(Handle);
			try
			{
				App.StartAsync().WaitAsync(StartupTimeout).GetAwaiter().GetResult();

				IServer Server = App.Services.GetRequiredService<IServer>();
				string Address = Server.Features.Get<IServerAddressesFeature>().Addresses.First();
				BaseUri = new Uri($"http://{IPAddress.Loopback}:{new Uri(Address).Port}/");
			}
			catch
			{
				try { Dispose(); } catch { /* keep the start failure */ }
				throw;
			}
		}

		public void Dispose()
		{
			if (bDisposed)
			{
				return;
			}

			bDisposed = true;
			try
			{
				App.StopAsync().WaitAsync(ShutdownTimeout).GetAwaiter().GetResult();
			}
			catch (TimeoutException)
			{
			}

			try
			{
				App.DisposeAsync().AsTask().WaitAsync(ShutdownTimeout).GetAwaiter().GetResult();
			}
			catch (TimeoutException)
			{
			}
		}

		async Task Handle(HttpContext Context)
		{
			string Method = Context.Request.Method.ToUpperInvariant();
			string Path = Context.Request.Path.Value ?? string.Empty;
			RequestLog.Enqueue($"{Method} {Path}");

			string[] Parts = Path.Split('/', StringSplitOptions.RemoveEmptyEntries);
			bool bApiV1 = Parts.Length >= 3 && Parts[0].Equals("api", StringComparison.OrdinalIgnoreCase)
				&& Parts[1].Equals("v1", StringComparison.OrdinalIgnoreCase);
			if (!bApiV1)
			{
				Context.Response.StatusCode = StatusCodes.Status404NotFound;
				return;
			}

			string Route = Parts[2].ToLowerInvariant();
			string Argument = Parts.Length == 4 ? Parts[3] : null;

			if (Route == "reservations" && Method == "POST" && Parts.Length == 3)
			{
				await CreateReservation(Context);
			}
			else if (Route == "devices" && Method == "GET" && Argument != null)
			{
				if (Devices.TryGetValue(Argument, out FakeDevice Found))
				{
					await WriteJson(Context, Found);
				}
				else
				{
					Context.Response.StatusCode = StatusCodes.Status404NotFound;
				}
			}
			else if (Route == "reservations" && (Method == "PUT" || Method == "DELETE") && Argument != null)
			{
				bool bKnown = Guid.TryParse(Argument, out Guid Id)
					&& (Method == "PUT" ? Reservations.ContainsKey(Id) : Reservations.TryRemove(Id, out _));
				Context.Response.StatusCode = bKnown ? StatusCodes.Status200OK : StatusCodes.Status404NotFound;
			}
			else if (Route == "deviceerror" && Method == "PUT" && Argument != null)
			{
				Context.Response.StatusCode = StatusCodes.Status200OK;
			}
			else
			{
				Context.Response.StatusCode = StatusCodes.Status404NotFound;
			}
		}

		async Task CreateReservation(HttpContext Context)
		{
			ReservationRequest Request;
			try
			{
				Request = await JsonSerializer.DeserializeAsync<ReservationRequest>(Context.Request.Body, RequestOptions);
			}
			catch (JsonException)
			{
				Request = null;
			}

			string[] DeviceTypes = Request?.DeviceTypes ?? Array.Empty<string>();
			if (DeviceTypes.Length == 0)
			{
				Context.Response.StatusCode = StatusCodes.Status400BadRequest;
				return;
			}

			string DeviceName = Request.DeviceName;
			string[] RequiredTags = Request.Tags?.RequiredTags ?? Array.Empty<string>();
			string Platform = DeviceTypes[0].Split(':')[0];
			string Name = !string.IsNullOrEmpty(DeviceName) ? DeviceName : $"{Platform}-FakeDevice-{Interlocked.Increment(ref DeviceCounter)}";
			Devices[Name] = new FakeDevice(Name, Platform, "127.0.0.1", true, RequiredTags);

			Guid Id = Guid.NewGuid();
			Reservations[Id] = true;
			await WriteJson(Context, new { DeviceNames = new[] { Name }, HostName = "fake", Duration = "00:05:00", Guid = Id.ToString() });
		}

		static async Task WriteJson(HttpContext Context, object Value)
		{
			Context.Response.ContentType = "application/json";
			await Context.Response.WriteAsync(JsonSerializer.Serialize(Value, JsonOptions));
		}
	}
}
