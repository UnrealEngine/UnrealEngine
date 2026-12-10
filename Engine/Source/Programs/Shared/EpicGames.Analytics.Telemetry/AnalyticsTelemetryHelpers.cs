// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections;
using System.Linq;
using System.Reflection;
using EpicGames.Analytics.Telemetry;

namespace EpicGames.Analytics
{
	/// <summary>
	/// Common utilities for working with telemetry records.
	/// </summary>
	public static class AnalyticsTelemetryHelpers
	{
		/// <summary>
		/// Gets the event name for a telemetry payload, from its <see cref="TelemetryEventAttribute"/> or an EventName property.
		/// </summary>
		/// <param name="payload">The telemetry payload to inspect.</param>
		/// <returns>The event name, or null if the payload declares neither.</returns>
		public static string? GetEventName(object payload)
		{
			TelemetryEventAttribute? attribute = payload.GetType().GetCustomAttributes(typeof(TelemetryEventAttribute), false)
				.OfType<TelemetryEventAttribute>()
				.FirstOrDefault();

			if (attribute != null)
			{
				return attribute.EventName;
			}

			PropertyInfo? eventNameProperty = payload.GetType().GetProperty("EventName");
			return eventNameProperty?.GetValue(payload) as string;
		}

		/// <summary>
		/// Merges the right hashtable into the left, without mutating the left hashtable.
		/// </summary>
		/// <param name="left">The target hashtable to be merged into.</param>
		/// <param name="right">The hashtable to merge from.</param>
		/// <param name="overrideTarget">True to override keys in left, false otherwise.</param>
		/// <returns>The left hashtable with all the right table's elements merged in.</returns>
		public static Hashtable MergeLeftCopy(Hashtable left, Hashtable right, bool overrideTarget = true)
		{
			Hashtable result = new(left);

			MergeLeft(result, right, overrideTarget);

			return result;
		}

		/// <summary>
		/// Merges the right hashtable into the left.
		/// </summary>
		/// <param name="left">The target hashtable to be merged into.</param>
		/// <param name="right">The hashtable to merge from.</param>
		/// <param name="overrideTarget">True to override keys in left, false otherwise.</param>
		/// <returns>The left hashtable with all the right table's elements merged in. Overwrites the values in the left.</returns>
		public static Hashtable MergeLeft(Hashtable left, Hashtable right, bool overrideTarget = true)
		{
			if (left == right)
			{
				return left;
			}

			foreach (DictionaryEntry entry in right)
			{
				if (!overrideTarget && left.ContainsKey(entry.Key))
				{
					continue;
				}

				left[entry.Key] = entry.Value;
			}

			return left;
		}
	}
}