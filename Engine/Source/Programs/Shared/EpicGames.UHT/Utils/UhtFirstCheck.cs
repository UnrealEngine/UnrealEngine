// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;

namespace EpicGames.UHT.Utils
{

	/// <summary>
	/// Helper structure to manage if this is the first call for something
	/// </summary>
	public record struct UhtFirstCheck
	{
		private bool _notFirst = false;

		/// <summary>
		/// Initialize the check
		/// </summary>
		/// <param name="startAsFirst">If set, the first call to CheckFirst will return true</param>
		public UhtFirstCheck(bool startAsFirst = true)
		{
			_notFirst = !startAsFirst;
		}

		/// <summary>
		/// Checks to see if this is not the first invocation.
		/// The first state is modified during this call
		/// </summary>
		/// <returns>True if this is not the first invocation</returns>
		public bool CheckNotFirst() => !CheckFirst();

		/// <summary>
		/// Checks to see if this is the first invocation.
		/// The first state is modified during this call
		/// </summary>
		/// <returns>True if this is the first invocation</returns>
		public bool CheckFirst()
		{
			bool notFirst = _notFirst;
			_notFirst = true;
			return !notFirst;
		}
	}

	/// <summary>
	/// Helper structure to output append for all calls except for the first
	/// </summary>
	public record struct UhtFirstAppend
	{
		private UhtFirstCheck _firstCheck;

		/// <summary>
		/// Destination builder for the append class
		/// </summary>
		public StringBuilder Builder { get; }

		/// <summary>
		/// Initialize the check
		/// </summary>
		/// <param name="builder">Builder to use for the append class</param>
		/// <param name="startAsFirst">If set, the first call to CheckFirst will return true</param>
		public UhtFirstAppend(StringBuilder builder, bool startAsFirst = true)
		{
			_firstCheck = new(startAsFirst);
			Builder = builder;
		}

		/// <summary>
		/// Append the given text if not the first call
		/// </summary>
		/// <param name="text">Text to append</param>
		/// <returns>True if the text was appended</returns>
		public bool AppendNotFirst(string text)
		{
			if (CheckNotFirst())
			{
				Builder.Append(text);
				return true;
			}
			return false;
		}

		/// <summary>
		/// Invoke the given action if not the first call
		/// </summary>
		/// <param name="action">Action to invoke</param>
		/// <returns>True if the text was appended</returns>
		public bool AppendNotFirst(Action<StringBuilder> action)
		{
			if (CheckNotFirst())
			{
				action(Builder);
				return true;
			}
			return false;
		}

		/// <summary>
		/// Checks to see if this is not the first invocation.
		/// The first state is modified during this call
		/// </summary>
		/// <returns>True if this is not the first invocation</returns>
		public bool CheckNotFirst() => _firstCheck.CheckNotFirst();

		/// <summary>
		/// Checks to see if this is the first invocation.
		/// The first state is modified during this call
		/// </summary>
		/// <returns>True if this is the first invocation</returns>
		public bool CheckFirst() => _firstCheck.CheckFirst();
	}
}
