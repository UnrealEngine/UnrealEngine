// Copyright Epic Games, Inc. All Rights Reserved.

using System.Net;
using System.Text.Json;
using System.Text.Json.Serialization;
using Avalonia.Controls;
using EpicGames.Core;
using EpicGames.Horde;
using FluentAvalonia.UI.Controls;
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;

namespace HordeTrayApp.Plugins.HordeProxy
{
	class HordeProxyPlugin : ITrayAppPlugin
	{
		readonly FileReference _settingsFile;
		readonly BackgroundTask _serverTask;
		readonly IHordeClientProvider _hordeClientProvider;
		readonly AsyncEvent _restartServerEvent = new AsyncEvent();
		readonly SynchronizationContext? _synchronizationContext;

		string _status = "Starting...";

		byte[] _settingsData = Array.Empty<byte>();
		HordeProxySettings _settings = new HordeProxySettings();

		public HordeProxySettings Settings => _settings;

		public event Action? OnStatusChanged;

		public string Name => "Horde Proxy";

		public string Status => _status;

		public IconSource Icon => new SymbolIconSource() { Symbol = Symbol.Filter };

		public HordeProxyPlugin(IHordeClientProvider hordeClientProvider)
		{
			_hordeClientProvider = hordeClientProvider;
			_hordeClientProvider.OnStateChanged += OnStateChanged;
			_synchronizationContext = SynchronizationContext.Current;

			DirectoryReference ? settingsRoot = DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.CommonApplicationData);
			settingsRoot ??= DirectoryReference.GetCurrentDirectory();
			_settingsFile = FileReference.Combine(settingsRoot, "Epic", "Horde", "Proxy", "Settings.json");

			LoadSettings();

			_serverTask = BackgroundTask.StartNew(RunServerAsync);
		}

		public Control CreateSettingsPage(SettingsContext context)
			=> new HordeProxySettingsPage(this);

		public void UpdateSettings(HordeProxySettings settings)
		{
			byte[] data = JsonSerializer.SerializeToUtf8Bytes(settings, GetJsonSerializerOptions());
			if (!data.SequenceEqual(_settingsData))
			{
				_settings = settings;
				_settingsData = data;
				_restartServerEvent.Pulse();

				DirectoryReference.CreateDirectory(_settingsFile.Directory);
				FileReference.WriteAllBytes(_settingsFile, data);
			}
		}

		public void SetStatus(string status)
		{
			_status = status;

			if (_synchronizationContext == null)
			{
				OnStatusChanged?.Invoke();
			}
			else
			{
				_synchronizationContext.Post(_ => OnStatusChanged?.Invoke(), null);
			}
		}

		public async ValueTask DisposeAsync()
		{
			_hordeClientProvider.OnStateChanged -= OnStateChanged;
			await _serverTask.DisposeAsync();
		}

		void OnStateChanged()
		{
			_restartServerEvent.Pulse();
		}

		static JsonSerializerOptions GetJsonSerializerOptions()
		{
			JsonSerializerOptions options = new JsonSerializerOptions();
			options.PropertyNamingPolicy = JsonNamingPolicy.CamelCase;
			options.PropertyNameCaseInsensitive = true;
			options.DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull;
			options.AllowTrailingCommas = true;
			options.WriteIndented = true;
			options.Converters.Add(new JsonStringEnumConverter());
			return options;
		}

		void LoadSettings()
		{
			if (FileReference.Exists(_settingsFile))
			{
				try
				{
					byte[] data = FileReference.ReadAllBytes(_settingsFile);
					if (!data.SequenceEqual(_settingsData))
					{
						_settings = JsonSerializer.Deserialize<HordeProxySettings>(data, GetJsonSerializerOptions())!;
						_settingsData = data;
						_restartServerEvent.Pulse();
						return;
					}
				}
				catch (Exception)
				{
				}
			}

			UpdateSettings(new HordeProxySettings());
		}

		public void PopulateContextMenu(NativeMenu contextMenu)
		{
		}

		public TrayAppPluginStatus GetStatus()
			=> TrayAppPluginStatus.Default;

		async Task RunServerAsync(CancellationToken cancellationToken)
		{
			while (!cancellationToken.IsCancellationRequested)
			{
				Task restartServerTask = _restartServerEvent.Task;

				HordeProxySettings settings = _settings;
				if (settings.Enabled)
				{
					using CancellationTokenSource cancellationSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
					Task stoppedTask = _restartServerEvent.Task.ContinueWith(_ => cancellationSource.Cancel(), cancellationSource.Token, TaskContinuationOptions.None, TaskScheduler.Default);

					try
					{
						SetStatus($"Running on http://localhost:{settings.Port}");

						WebApplicationBuilder builder = WebApplication.CreateBuilder();
						builder.Services.AddHttpClient();
						builder.Services.AddHorde();
						builder.WebHost.ConfigureKestrel(options => options.ListenLocalhost(settings.Port));

						await using WebApplication app = builder.Build();
						app.Map("/{*Route}", ForwardRequestAsync);
						await app.RunAsync(cancellationSource.Token);
					}
					catch (OperationCanceledException)
					{
						throw;
					}
					catch (Exception ex)
					{
						SetStatus($"Error: {ex.Message}");
					}

					await stoppedTask;
				}
				else
				{
					SetStatus("Stopped");
					await restartServerTask.WaitAsync(cancellationToken);
				}
				await Task.Delay(TimeSpan.FromSeconds(2.0), cancellationToken);
			}
		}

		static async Task ForwardRequestAsync(HttpContext context)
		{
			IHordeClient hordeClient = context.RequestServices.GetRequiredService<IHordeClient>();
			HttpClient httpClient = hordeClient.CreateHttpClient().HttpClient;

			if (context.Request.Method != "GET")
			{
				context.Response.StatusCode = (int)HttpStatusCode.MethodNotAllowed;
				return;
			}

			using HttpRequestMessage request = new HttpRequestMessage();
			request.Method = HttpMethod.Parse(context.Request.Method);
			request.RequestUri = new Uri(hordeClient.ServerUrl, $"{context.Request.Path}");
			request.Content = new StreamContent(context.Request.Body);

			using HttpResponseMessage response = await httpClient.SendAsync(request, context.RequestAborted);
			context.Response.StatusCode = (int)response.StatusCode;
			context.Response.ContentType = response.Content.Headers.ContentType?.MediaType;
			context.Response.ContentLength = response.Content.Headers.ContentLength;

			using Stream stream = await response.Content.ReadAsStreamAsync(context.RequestAborted);
			await stream.CopyToAsync(context.Response.Body, context.RequestAborted);
		}
	}
}
