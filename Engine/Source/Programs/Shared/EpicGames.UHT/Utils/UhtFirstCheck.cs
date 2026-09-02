// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Text;

namespace EpicGames.UHT.Utils
{

	/// <summary>
	/// Helper structure to manage if this is the first call for something
	/// </summary>
	public record struct UhtFirstCheck()
	{
		private bool _notFirst = false;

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
	/// <param name="Builder"></param>
	public record struct UhtFirstAppend(StringBuilder Builder)
	{
		private UhtFirstCheck _firstCheck = new();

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
