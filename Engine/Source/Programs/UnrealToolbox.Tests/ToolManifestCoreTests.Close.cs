// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolManifestCoreTests
	{
		[Theory]
		[InlineData("http://127.0.0.1:8123/mcp", true)]
		[InlineData("https://example.test/mcp", true)]
		[InlineData("%MY_TOOL_MCP_URL%", true)]
		[InlineData("http://", false)]
		[InlineData("file:///tmp/mcp", false)]
		[InlineData("http://user:password@example.test/mcp", false)]
		public void CloseMcpEndpointUsesTheSharedManifestValidator(string url, bool valid)
		{
			ToolConfig config = new ToolConfig
			{
				CloseMcp = new ToolMcpCloseCommand
				{
					Url = url, Tool = "request_shutdown",
					Arguments = new Dictionary<string, JsonElement> { ["save"] = JsonSerializer.SerializeToElement(true) },
					HeaderEnvironmentVariables = new Dictionary<string, string> { ["Authorization"] = "MY_TOOL_AUTHORIZATION" },
				},
			};
			byte[] json = JsonSerializer.SerializeToUtf8Bytes(config, ToolManifestJson.SerializerOptions);
			ToolConfig restored = Assert.IsType<ToolConfig>(JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.DeserializerOptions));
			Assert.Equal(valid, ToolManifestValidator.Validate(restored, packageDir: null).IsValid);
			Assert.Equal(url, restored.CloseMcp?.Url);
			Assert.True(restored.CloseMcp!.Arguments!["save"].GetBoolean());
			Assert.Equal("MY_TOOL_AUTHORIZATION", restored.CloseMcp.HeaderEnvironmentVariables!["Authorization"]);
		}

		[Fact]
		public void CloseOverridesCannotCompeteAndProxyCommandsRemainDirect()
		{
			ToolCommand helper = new ToolCommand { FileName = "CloseHelper.exe", Arguments = new List<string> { "request-shutdown" } };
			ToolConfig config = new ToolConfig { CloseCommand = helper };
			Assert.True(ToolManifestValidator.Validate(config, packageDir: null).IsValid);
			config.CloseMcp = new ToolMcpCloseCommand { Tool = "request_shutdown", ProxyCommand = helper };
			Assert.False(ToolManifestValidator.Validate(config, packageDir: null).IsValid);
			config.CloseCommand = null;
			Assert.True(ToolManifestValidator.Validate(config, packageDir: null).IsValid);
			config.CloseMcp.Url = "http://127.0.0.1:8123/mcp";
			Assert.False(ToolManifestValidator.Validate(config, packageDir: null).IsValid);
			config.CloseMcp.Url = null;
			helper.LaunchHelper = "terminal";
			Assert.False(ToolManifestValidator.Validate(config, packageDir: null).IsValid);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void CloseOverrideSchemaCoversManagedAndToolOwnedCatalogEntries(bool toolOwned)
		{
			using MemoryStream stream = new MemoryStream();
			ToolManifestSchema.Write(stream, toolOwned);
			using JsonDocument document = JsonDocument.Parse(stream.ToArray());
			JsonElement schema = document.RootElement;
			Assert.Equal("#/$defs/toolCommand", schema.GetProperty("properties").GetProperty("closeCommand").GetProperty("$ref").GetString());
			JsonElement mcp = schema.GetProperty("properties").GetProperty("closeMcp");
			Assert.Contains(mcp.GetProperty("required").EnumerateArray(), field => field.GetString() == "tool");
			Assert.Equal(2, mcp.GetProperty("oneOf").GetArrayLength());
			JsonElement exclusion = toolOwned
				? schema.GetProperty("not").GetProperty("anyOf").EnumerateArray().Single(condition => condition.GetProperty("required").GetArrayLength() == 2)
				: schema.GetProperty("not");
			Assert.Equal(new[] { "closeCommand", "closeMcp" }, exclusion.GetProperty("required").EnumerateArray().Select(field => field.GetString()));
			Assert.Equal(schema.EnumerateObject().Count(), schema.EnumerateObject().Select(property => property.Name).Distinct(StringComparer.Ordinal).Count());
			Assert.True(ToolManifestValidator.Validate(new ToolConfig(), packageDir: null).IsValid);
		}
	}
}
