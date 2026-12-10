// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using HordeServer.Configuration;
using HordeServer.Plugins;
using HordeServer.Server;
using HordeServer.Utilities;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace HordeServer.Tests.Utilities;

[TestClass]
public class RedactingJsonTests
{
	class TestObject
	{
		public string Plain { get; set; } = "plain";
		[Sensitive] public string Value { get; set; } = "secret";
		[Sensitive] public string? NullValue { get; set; }
		[Sensitive] public string EmptyValue { get; set; } = String.Empty;
		[Sensitive] public string Reference { get; set; } = "horde:secret:foo.bar";
		[ResolveSecret] public string Resolved { get; set; } = "secret";
		[Sensitive] public Dictionary<string, string> Data { get; set; } = new() { ["Key"] = "secret" };
		[Sensitive] public int Number { get; set; } = 42;
	}

	[TestMethod]
	public void RedactsSensitiveProperties()
	{
		JsonSerializerOptions options = JsonUtils.CreateRedactingSerializerOptions(JsonUtils.DefaultSerializerOptions);
		JsonObject obj = JsonNode.Parse(JsonSerializer.Serialize(new TestObject(), options))!.AsObject();

		Assert.AreEqual("plain", (string?)obj["plain"]);
		Assert.AreEqual("[redacted]", (string?)obj["value"]);
		Assert.IsFalse(obj.ContainsKey("nullValue"));
		Assert.AreEqual(String.Empty, (string?)obj["emptyValue"]);
		Assert.AreEqual("horde:secret:foo.bar", (string?)obj["reference"]);
		Assert.AreEqual("[redacted]", (string?)obj["resolved"]);
		Assert.AreEqual("[redacted]", (string?)obj["data"]!["Key"]);
		Assert.IsFalse(obj.ContainsKey("number"));
	}

	/// <summary>
	/// Every config and settings property whose name looks like a secret must be marked as sensitive
	/// </summary>
	[TestMethod]
	public void SecretPropertiesAreMarked()
	{
		IEnumerable<Type> pluginTypes = Directory.EnumerateFiles(AppContext.BaseDirectory, "HordeServer.*.dll")
			.Where(x => !x.Contains(".Tests", StringComparison.OrdinalIgnoreCase))
			.SelectMany(x => Assembly.LoadFrom(x).GetExportedTypes())
			.Select(x => x.GetCustomAttribute<PluginAttribute>())
			.SelectMany(x => new[] { x?.GlobalConfigType, x?.ServerConfigType })
			.OfType<Type>();

		List<string> unmarked = new List<string>();
		HashSet<Type> visited = new HashSet<Type>();
		foreach (Type type in pluginTypes.Append(typeof(GlobalConfig)).Append(typeof(ServerSettings)))
		{
			FindUnmarkedProperties(type, visited, unmarked);
		}
		Assert.AreEqual(String.Empty, String.Join(", ", unmarked));
	}

	static void FindUnmarkedProperties(Type type, HashSet<Type> visited, List<string> unmarked)
	{
		foreach (Type argument in type.IsArray ? new[] { type.GetElementType()! } : type.GetGenericArguments())
		{
			FindUnmarkedProperties(argument, visited, unmarked);
		}
		if (type.Namespace?.StartsWith("HordeServer", StringComparison.Ordinal) != true || !visited.Add(type))
		{
			return;
		}

		foreach (PropertyInfo property in type.GetProperties(BindingFlags.Public | BindingFlags.Instance).Where(x => x.GetIndexParameters().Length == 0))
		{
			bool sensitive = Attribute.IsDefined(property, typeof(SensitiveAttribute), true) || Attribute.IsDefined(property, typeof(ResolveSecretAttribute), true);
			if (!sensitive && property.PropertyType == typeof(string) && Regex.IsMatch(property.Name, "(Secret|Password|Token|ApiKey|Connection(String|Config))$"))
			{
				unmarked.Add($"{type.FullName}.{property.Name}");
			}
			FindUnmarkedProperties(property.PropertyType, visited, unmarked);
		}
	}
}
