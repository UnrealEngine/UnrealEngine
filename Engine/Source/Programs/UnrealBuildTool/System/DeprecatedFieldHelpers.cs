// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Extension methods for JsonObject to provide some deprecated field helpers
	/// </summary>
	internal static class DeprecatedFieldHelpers
	{
		/// <summary>
		/// Tries to read a string array field by the given name from the object; if that's not found, checks for an older deprecated name
		/// </summary>
		/// <param name="obj">JSON object to check</param>
		/// <param name="fieldName">Name of the field to get</param>
		/// <param name="deprecatedFieldName">Backup field name to check</param>
		/// <param name="result">On success, receives the field value</param>
		/// <returns>True if the field could be read, false otherwise</returns>
		public static bool TryGetStringArrayFieldWithDeprecatedFallback(
			this JsonObject obj,
			string fieldName,
			string deprecatedFieldName,
			[NotNullWhen(true)] out string[]? result)
		{
			if (obj.TryGetStringArrayField(fieldName, out result))
			{
				return true;
			}
			if (obj.TryGetStringArrayField(deprecatedFieldName, out result))
			{
				Log.Logger.LogWarning("Deprecated field name {DeprecatedFieldName} found - this will stop working in UE6.1. Please change this to {FieldName}.",  deprecatedFieldName, fieldName);
				return true;
			}
			return false;
		}

		/// <summary>
		/// Reads an enum array field by the given name from the object; if that's not found, checks for an older deprecated name.
		/// Throws if any invalid values are found.
		/// </summary>
		/// <param name="obj">JSON object to check</param>
		/// <param name="fieldName">Name of the field to get</param>
		/// <param name="deprecatedFieldName">Backup field name to check</param>
		/// <returns>A parsed T[] if one exists, or null if the field is absent</returns>
		/// <exception cref="BuildLogEventException">Thrown if invalid values are found.</exception>
		public static T[]? GetEnumArrayFieldWithDeprecatedFallback<T>(
			this JsonObject obj,
			string fieldName,
			string deprecatedFieldName
		) where T : struct
		{
			T[]? result;
			string? errors;

			if (!obj.ContainsField(fieldName) && !obj.ContainsField(deprecatedFieldName))
			{
				return null;
			}

			if (obj.ContainsField(fieldName) && obj.ContainsField(deprecatedFieldName))
			{
				throw new BuildLogEventException("Field '{DeprecatedFieldName}' must be removed, as '{FieldName}' is already defined", deprecatedFieldName, fieldName);
			}

			if (obj.ContainsField(fieldName))
			{
				if (obj.TryGetEnumArrayField(fieldName, out result, out errors))
				{
					return result;
				}

				throw new BuildLogEventException("{JsonErrors}", errors);
			}

			if (obj.TryGetEnumArrayField(deprecatedFieldName, out result, out errors))
			{
				Log.Logger.LogWarning("Deprecated field name {DeprecatedFieldName} found - this will stop working in UE6.1. Please change this to {FieldName}.",  deprecatedFieldName, fieldName);
				return result;
			}

			throw new BuildLogEventException("{JsonErrors}", errors);
		}
	}
}
