// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;

namespace UnrealToolbox
{
	/// <summary>A declared MCP tool that requests closure of the existing application.</summary>
	public sealed class ToolMcpCloseCommand
	{
		/// <summary>The running server's HTTP endpoint. Declare either url or proxyCommand.</summary>
		public string? Url { get; set; }

		/// <summary>A stdio proxy command that connects to the running application's MCP server.</summary>
		public ToolCommand? ProxyCommand { get; set; }

		/// <summary>The exact MCP tool name to invoke.</summary>
		public string Tool { get; set; } = String.Empty;

		/// <summary>Arguments supplied to the declared MCP tool.</summary>
		public Dictionary<string, JsonElement>? Arguments { get; set; }

		/// <summary>HTTP header names mapped to environment variable names. Secret values remain outside the manifest.</summary>
		public Dictionary<string, string>? HeaderEnvironmentVariables { get; set; }
	}
}
