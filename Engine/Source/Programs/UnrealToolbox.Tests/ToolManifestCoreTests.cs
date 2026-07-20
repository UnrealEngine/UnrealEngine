// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ToolManifestCoreTests
	{
		[Fact]
		public void SchemaDescribesGenericToolExtensionFields()
		{
			using MemoryStream stream = new MemoryStream();
			ToolManifestSchema.Write(stream);
			stream.Position = 0;

			using JsonDocument document = JsonDocument.Parse(stream);
			JsonElement extensionProperties = document.RootElement
				.GetProperty("$defs")
				.GetProperty("toolExtension")
				.GetProperty("properties");

			Assert.True(extensionProperties.TryGetProperty("host", out _));
			Assert.True(extensionProperties.TryGetProperty("kind", out _));
			Assert.True(extensionProperties.TryGetProperty("id", out _));
			Assert.True(extensionProperties.TryGetProperty("parameters", out _));
		}

		[Fact]
		public void JsonRoundTripsGenericToolExtension()
		{
			ToolConfig source = new ToolConfig
			{
				ToolExtensions = new List<ToolExtensionConfig>
				{
					new ToolExtensionConfig
					{
						Host = "sampleHost",
						Kind = "package",
						Id = "sample-extension",
						Parameters = new Dictionary<string, string>
						{
							["channel"] = "stable",
						},
					},
				},
			};

			byte[] json = JsonSerializer.SerializeToUtf8Bytes(source, ToolManifestJson.SerializerOptions);
			ToolConfig result = JsonSerializer.Deserialize<ToolConfig>(json, ToolManifestJson.DeserializerOptions)!;

			ToolExtensionConfig extension = Assert.Single(result.ToolExtensions!);
			Assert.Equal("sampleHost", extension.Host);
			Assert.Equal("package", extension.Kind);
			Assert.Equal("sample-extension", extension.Id);
			Assert.Equal("stable", extension.Parameters!["channel"]);
		}

		[Fact]
		public void JsonRejectsUnknownToolExtensionProperties()
		{
			const string Json = """
				{
				  "toolExtensions": [
				    {
				      "host": "sampleHost",
				      "kind": "package",
				      "id": "sample-extension",
				      "unexpected": true
				    }
				  ]
				}
				""";

			Assert.Throws<JsonException>(() => JsonSerializer.Deserialize<ToolConfig>(Json, ToolManifestJson.DeserializerOptions));
		}
	}
}
