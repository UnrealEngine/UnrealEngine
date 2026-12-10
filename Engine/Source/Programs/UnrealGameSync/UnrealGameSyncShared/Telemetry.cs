// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Reflection;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using System.Web;
using Microsoft.Extensions.Logging;

namespace UnrealGameSync
{
	/// <summary>
	/// Interface for a telemetry sink
	/// </summary>
	public interface ITelemetrySink : IDisposable
	{
		/// <summary>
		/// Sends a telemetry event with the given information
		/// </summary>
		/// <param name="eventName">Name of the event</param>
		/// <param name="attributes">Arbitrary object to include in the payload</param>
		void SendEvent(string eventName, object attributes);
	}

	/// <summary>
	/// Telemetry sink that discards all events
	/// </summary>
	public sealed class NullTelemetrySink : ITelemetrySink
	{
		/// <inheritdoc/>
		public void Dispose()
		{
		}

		/// <inheritdoc/>
		public void SendEvent(string eventName, object attributes)
		{
		}
	}

	/// <summary>
	/// Epic internal telemetry sink using the data router
	/// </summary>
	public sealed class EpicTelemetrySink : ITelemetrySink
	{
		/// <summary>
		/// How long to accumulate events for before posting them, so that a burst of events is coalesced into a
		/// single request rather than one request per event.
		/// </summary>
		static readonly TimeSpan FlushInterval = TimeSpan.FromSeconds(30.0);

		/// <summary>
		/// Approximate size at which a batch is posted without waiting for the rest of the flush interval.
		/// </summary>
		const int MaxPayloadSize = 16 * 1024;

		readonly string _url;
		readonly ILogger _logger;
		readonly HttpClient _httpClient = new HttpClient();
		readonly Channel<string> _channel = Channel.CreateUnbounded<string>(new UnboundedChannelOptions());
		readonly CancellationTokenSource _shutdownSource = new CancellationTokenSource();
		readonly Task _backgroundTask;

		/// <summary>
		/// Constructor
		/// </summary>
		public EpicTelemetrySink(string url, ILogger logger)
		{
			_url = url;
			_logger = logger;

			logger.LogInformation("Posting to URL: {Url}", url);

			_backgroundTask = Task.Run(WriteEventsAsync);
		}

		/// <inheritdoc/>
		public void Dispose()
		{
			// Cancelling cuts short the flush interval, so shutting down doesn't have to wait for the
			// current accumulation window to expire before the last batch goes out.
			_shutdownSource.Cancel();
			_channel.Writer.TryComplete();
			try
			{
				_backgroundTask.Wait();
			}
			catch (OperationCanceledException)
			{
			}
			_shutdownSource.Dispose();
			_httpClient.Dispose();
		}

		/// <inheritdoc/>
		public void SendEvent(string eventName, object attributes)
		{
			string attributesText = JsonSerializer.Serialize(attributes);
			if (attributesText[0] != '{')
			{
				throw new Exception("Expected event data with named properties");
			}

			string eventText = attributesText.Insert(1, String.Format("\"EventName\":\"{0}\",", HttpUtility.JavaScriptStringEncode(eventName)));
			_channel.Writer.TryWrite(eventText);
		}

		/// <summary>
		/// Synchronously sends a telemetry event
		/// </summary>
		async Task WriteEventsAsync()
		{
			string version = Assembly.GetExecutingAssembly().GetName().Version?.ToString() ?? "0.0";
			bool moreQueued = false;
			while (moreQueued || await _channel.Reader.WaitToReadAsync())
			{
				try
				{
					// Accumulate events up till FlushInterval before posting to avoid flooding the telemetry backend with requests.
					if (!moreQueued)
					{
						try
						{
							await Task.Delay(FlushInterval, _shutdownSource.Token);
						}
						catch (OperationCanceledException)
						{
						}
					}

					// Take everything that's queued now, up to the size limit.
					List<string> events = new List<string>();
					int payloadSize = 0;
					while (payloadSize < MaxPayloadSize && _channel.Reader.TryRead(out string? evt))
					{
						events.Add(evt);
						payloadSize += evt.Length + 1;
					}

					moreQueued = payloadSize >= MaxPayloadSize;
					if (events.Count == 0)
					{
						continue;
					}

					// Print all the events we're sending
					foreach (string evt in events)
					{
						_logger.LogInformation("Sending Event: {Event}", evt);
					}

					// Convert the content to UTF8
					string contentText = String.Format("{{\"Events\":[{0}]}}", String.Join(",", events));
					byte[] content = Encoding.UTF8.GetBytes(contentText);

					// Post the event data
					using (HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, _url))
					{
						request.Headers.UserAgent.Add(new ProductInfoHeaderValue("UnrealGameSync", version));
						request.Content = new ByteArrayContent(content);
						request.Content.Headers.ContentType = new MediaTypeHeaderValue("application/json");

						using (HttpResponseMessage response = await _httpClient.SendAsync(request))
						{
							if (response.IsSuccessStatusCode)
							{
								_logger.LogInformation("Response: {StatusCode}", (int)response.StatusCode);
							}
							else
							{
								string responseContent = await response.Content.ReadAsStringAsync();
								_logger.LogError("Unable to send telemetry data to server ({Code}): {Message}", response.StatusCode, responseContent);
							}
						}
					}
				}
				catch (Exception ex)
				{
					_logger.LogError(ex, "Exception while attempting to send event");
				}
			}
		}
	}

	/// <summary>
	/// Global telemetry static class
	/// </summary>
	public static class UgsTelemetry
	{
		/// <summary>
		/// The current telemetry provider
		/// </summary>
		public static ITelemetrySink? ActiveSink
		{
			get; set;
		}

		/// <summary>
		/// Sends a telemetry event with the given information
		/// </summary>
		/// <param name="eventName">Name of the event</param>
		/// <param name="attributes">Arbitrary object to include in the payload</param>
		public static void SendEvent(string eventName, object attributes)
		{
			ActiveSink?.SendEvent(eventName, attributes);
		}
	}
}
