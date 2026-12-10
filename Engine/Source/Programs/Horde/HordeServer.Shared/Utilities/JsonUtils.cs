// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Reflection;
using System.Text.Json;
using System.Text.Json.Serialization.Metadata;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Jobs;
using HordeServer.Configuration;

namespace HordeServer.Utilities
{
	/// <summary>
	/// Helper methods for json serialization
	/// </summary>
	public static class JsonUtils
	{
		/// <summary>
		/// Default JSON serialization options
		/// </summary>
		public static JsonSerializerOptions DefaultSerializerOptions { get; } = CreateDefaultJsonSerializerOptions();

		static JsonSerializerOptions CreateDefaultJsonSerializerOptions()
		{
			JsonSerializerOptions options = new JsonSerializerOptions();
			JsonUtils.ConfigureJsonSerializer(options);
			options.MakeReadOnly(true);
			return options;
		}

		/// <summary>
		/// Configure a json serializer with all standard Horde converters
		/// </summary>
		public static void ConfigureJsonSerializer(JsonSerializerOptions options)
		{
			HordeHttpClient.ConfigureJsonSerializer(options);
			options.Converters.Add(new ObjectIdJsonConverter());
			options.Converters.Add(new ObjectIdJsonConverterFactory());
			options.Converters.Add(new JsonKnownTypesConverterFactory());
			options.Converters.Add(new SubResourceIdJsonConverterFactory());
			options.Converters.Add(new DateTimeJsonConverter());
			options.Converters.Add(new TimeSpanJsonConverter());
			options.Converters.Add(new DateTimeOffsetJsonConverter());
		}

		/// <summary>
		/// Value written in place of a redacted secret
		/// </summary>
		public const string RedactedValue = "[redacted]";

		/// <summary>
		/// Creates a copy of the given options which replaces the values of properties marked with <see cref="SensitiveAttribute"/> or <see cref="ResolveSecretAttribute"/> with <see cref="RedactedValue"/>.
		/// Only for showing objects outside the server; the output cannot be read back.
		/// </summary>
		public static JsonSerializerOptions CreateRedactingSerializerOptions(JsonSerializerOptions baseOptions)
		{
			JsonSerializerOptions options = new JsonSerializerOptions(baseOptions);
			options.TypeInfoResolver = new DefaultJsonTypeInfoResolver { Modifiers = { RedactSensitiveProperties } };
			return options;
		}

		/// <summary>
		/// Redacts a single sensitive value. Null and empty values are kept, so it is still visible whether a value is set.
		/// Unresolved secret references (horde:secret:...) are kept too, since they only point to the secret.
		/// </summary>
		public static string? RedactValue(string? value)
		{
			if (String.IsNullOrEmpty(value) || value.StartsWith("horde:secret:", StringComparison.Ordinal))
			{
				return value;
			}
			return RedactedValue;
		}

		static void RedactSensitiveProperties(JsonTypeInfo typeInfo)
		{
			if (typeInfo.Kind != JsonTypeInfoKind.Object)
			{
				return;
			}

			foreach (JsonPropertyInfo propertyInfo in typeInfo.Properties)
			{
				Func<object, object?>? getter = propertyInfo.Get;
				if (getter == null || !IsSensitive(propertyInfo))
				{
					continue;
				}

				Type propertyType = propertyInfo.PropertyType;
				if (propertyType == typeof(string))
				{
					propertyInfo.Get = obj => RedactValue((string?)getter(obj));
				}
				else if (propertyType == typeof(Dictionary<string, string>))
				{
					propertyInfo.Get = obj => ((Dictionary<string, string>?)getter(obj))?.ToDictionary(x => x.Key, x => RedactValue(x.Value)!);
				}
				else
				{
					// Unknown shape; leave the property out rather than risk showing the value
					propertyInfo.ShouldSerialize = (_, _) => false;
				}
			}
		}

		static bool IsSensitive(JsonPropertyInfo propertyInfo)
		{
			if (propertyInfo.AttributeProvider is not MemberInfo member)
			{
				return false;
			}
			return Attribute.IsDefined(member, typeof(SensitiveAttribute), true) || Attribute.IsDefined(member, typeof(ResolveSecretAttribute), true);
		}
	}
}
