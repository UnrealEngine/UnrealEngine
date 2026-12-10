// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace Gauntlet;

/// <summary>
/// A WebDriver session on an Appium server, over plain HTTP. Covers only the commands <see cref="AppiumContainer"/>
/// uses.
/// </summary>
internal sealed class AppiumSession : IDisposable
{
	/// <summary>
	/// Starts a session with the given capabilities.
	/// </summary>
	/// <param name="serverUrl">The Appium server's base URL</param>
	/// <param name="capabilities">The capabilities for the new session</param>
	public AppiumSession(Uri serverUrl, AppiumCapabilities capabilities)
	{
		_client = new HttpClient
		{
			BaseAddress = serverUrl,
			Timeout = s_commandTimeout
		};
		_client.DefaultRequestHeaders.Accept.ParseAdd("application/json; charset=utf-8");
		// Lets the server treat a retried request as the same new session.
		Dictionary<string, string> headers = new() { ["X-Idempotency-Key"] = Guid.NewGuid().ToString() };
		AppiumNewSession session = Send<AppiumNewSession>(
			HttpMethod.Post,
			"session",
			new
			{
				Capabilities = new
				{
					FirstMatch = new[] { capabilities },
				},
			},
			headers)
			?? throw NoValue("a session ID");
		SessionId = session.SessionId;
	}

	public string SessionId { get; }

	/// <summary>
	/// Gets the open alert's text, throwing an <see cref="AppiumException.NoSuchAlert"/> error when there isn't one.
	/// </summary>
	/// <returns>The alert's text</returns>
	public string? GetAlertText() => Send<string>(HttpMethod.Get, $"session/{SessionId}/alert/text");

	/// <summary>
	/// Finds the element an XPath matches, throwing an <see cref="AppiumException.NoSuchElement"/> error when none does.
	/// </summary>
	/// <param name="xPath">The XPath to match</param>
	/// <returns>The element's ID</returns>
	public string FindElement(string xPath)
	{
		AppiumElement element = Send<AppiumElement>(HttpMethod.Post, $"session/{SessionId}/element", GetLocator(xPath)) ?? throw NoValue("an element");
		return element.Id;
	}

	public IReadOnlyList<string> FindElements(string xPath)
	{
		AppiumElement[] elements = Send<AppiumElement[]>(HttpMethod.Post, $"session/{SessionId}/elements", GetLocator(xPath)) ?? throw NoValue("a list of elements");
		return [.. elements.Select(element => element.Id)];
	}

	public void Click(string elementId) => Send(HttpMethod.Post, $"session/{SessionId}/element/{elementId}/click", new { });

	public string? GetAttribute(string elementId, string name) => Send<string>(HttpMethod.Get, $"session/{SessionId}/element/{elementId}/attribute/{name}");

	public byte[] GetScreenshotPng()
	{
		string base64Screenshot = Send<string>(HttpMethod.Get, $"session/{SessionId}/screenshot") ?? throw NoValue("a screenshot");
		return Convert.FromBase64String(base64Screenshot);
	}

	public AppiumAppState QueryAppState(string bundleId)
	{
		object body = new { Script = "mobile:queryAppState", Args = new[] { new { BundleId = bundleId } } };
		return Send<AppiumAppState?>(HttpMethod.Post, $"session/{SessionId}/execute/sync", body) ?? throw NoValue("an app state");
	}

	public void ActivateApp(string bundleId) => Send(HttpMethod.Post, $"session/{SessionId}/appium/device/activate_app", new { AppId = bundleId });

	/// <summary>
	/// Ends the session, ignoring any error since the server may already have stopped.
	/// </summary>
	public void Dispose()
	{
		try
		{
			Send(HttpMethod.Delete, $"session/{SessionId}");
		}
		catch (Exception ex)
		{
			Log.Verbose("Error ending Appium session {0}: {1}", SessionId, ex.Message);
		}
		_client.Dispose();
	}

	private const string UnknownError = "unknown error";

	private static readonly TimeSpan s_commandTimeout = TimeSpan.FromSeconds(60);

	// WebDriver's JSON is camelCase. Respecting nullable annotations makes a null where a result type doesn't allow one
	// fail to deserialize, as a missing required member does.
	private static readonly JsonSerializerOptions s_jsonOptions = new(JsonSerializerDefaults.Web)
	{
		DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
		RespectNullableAnnotations = true,
	};

	private readonly HttpClient _client;

	private static object GetLocator(string xPath) => new { Using = "xpath", Value = xPath };

	private static AppiumException NoValue(string description) => new(UnknownError, $"Appium didn't return {description}");

	private static AppiumError? TryGetError(string text)
	{
		try
		{
			return JsonSerializer.Deserialize<AppiumResponse<AppiumError>>(text, s_jsonOptions)?.Value;
		}
		catch (JsonException)
		{
			return null;
		}
	}

	private void Send(HttpMethod method, string path, object? body = null) => SendRequest(method, path, body, null);

	private T? Send<T>(HttpMethod method, string path, object? body = null, IReadOnlyDictionary<string, string>? headers = null)
	{
		return JsonSerializer.Deserialize<AppiumResponse<T>>(SendRequest(method, path, body, headers), s_jsonOptions) is { } response
			? response.Value
			: default;
	}

	/// <summary>
	/// Sends a command and returns the response's text, throwing an <see cref="AppiumException"/> when the command
	/// failed.
	/// </summary>
	private string SendRequest(HttpMethod method, string path, object? body, IReadOnlyDictionary<string, string>? headers)
	{
		using HttpRequestMessage request = new(method, path);
		if (body != null)
		{
			request.Content = new StringContent(JsonSerializer.Serialize(body, s_jsonOptions), Encoding.UTF8, "application/json");
		}
		foreach ((string name, string headerValue) in headers ?? new Dictionary<string, string>())
		{
			request.Headers.Add(name, headerValue);
		}
		using HttpResponseMessage response = _client.Send(request);
		using StreamReader reader = new(response.Content.ReadAsStream());
		string text = reader.ReadToEnd();
		if (!response.IsSuccessStatusCode)
		{
			AppiumError? error = TryGetError(text);
			throw new AppiumException(error?.Error ?? UnknownError, error?.Message ?? $"{(int)response.StatusCode} {response.ReasonPhrase}");
		}
		return text;
	}
}
