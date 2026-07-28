// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen
{

	/// <summary>
	/// File ID for the given header
	/// </summary>
	public record struct UhtHeaderFileID(UhtHeaderFile HeaderFile) : ISpanFormattable
	{
		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <summary>
		/// Convert to a string
		/// </summary>
		/// <param name="format"></param>
		/// <param name="formatProvider"></param>
		/// <returns></returns>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <summary>
		/// Format the expression
		/// </summary>
		/// <param name="destination"></param>
		/// <param name="charsWritten"></param>
		/// <param name="format"></param>
		/// <param name="provider"></param>
		/// <returns></returns>
		public bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{

			// Convert the file path to a C identifier
			string filePath = HeaderFile.FilePath;
			bool isRelative = !Path.IsPathRooted(filePath);
			if (!isRelative && HeaderFile.Session.EngineDirectory != null)
			{
				string? directory = Path.GetDirectoryName(HeaderFile.Session.EngineDirectory);
				if (!String.IsNullOrEmpty(directory))
				{
					filePath = Path.GetRelativePath(directory, filePath);
					isRelative = !Path.IsPathRooted(filePath);
				}
			}
			if (!isRelative && HeaderFile.Session.ProjectDirectory != null)
			{
				string? directory = Path.GetDirectoryName(HeaderFile.Session.ProjectDirectory);
				if (!String.IsNullOrEmpty(directory))
				{
					filePath = Path.GetRelativePath(directory, filePath);
					isRelative = !Path.IsPathRooted(filePath);
				}
			}
			filePath = filePath.Replace('\\', '/');
			if (isRelative)
			{
				while (filePath.StartsWith("../", StringComparison.Ordinal))
				{
					filePath = filePath[3..];
				}
			}

			Span<char> filePathSpan = stackalloc char[filePath.Length];
			filePath.CopyTo(filePathSpan);
			for (int index = 0; index < filePathSpan.Length; ++index)
			{
				if (!UhtFCString.IsAlnum(filePathSpan[index]))
				{
					filePathSpan[index] = '_';
				}
			}

			return destination.TryWrite($"FID_{filePathSpan}", out charsWritten);
		}
	}

	/// <summary>
	/// Name of an event's parameter structure
	/// </summary>
	/// <param name="Outer"></param>
	/// <param name="FunctionName"></param>
	public record struct UhtEventStructParametersName(UhtType? Outer, string FunctionName) : ISpanFormattable
	{
		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <summary>
		/// Convert to a string
		/// </summary>
		/// <param name="format"></param>
		/// <param name="formatProvider"></param>
		/// <returns></returns>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <summary>
		/// Format the expression
		/// </summary>
		/// <param name="destination"></param>
		/// <param name="charsWritten"></param>
		/// <param name="format"></param>
		/// <param name="provider"></param>
		/// <returns></returns>
		public bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			if (Outer == null)
			{
				throw new UhtIceException("Unexpected null value for function's outer");
			}
			else if (Outer is UhtClass classObj)
			{
				return TryFormat(destination, classObj.EngineName, out charsWritten);
			}
			else if (Outer is UhtPartial partial)
			{
				// For functions in partials, use the extended class name for parameter struct naming
				return TryFormat(destination, partial.OwnerClass!.EngineName, out charsWritten);
			}
			else if (Outer is UhtPackage package)
			{
				Span<char> strippedName = stackalloc char[package.SourceName.Length];
				package.SourceName.CopyTo(strippedName);
				strippedName.Replace('/', '_');
				return TryFormat(destination, strippedName, out charsWritten);
			}
			else
			{
				return TryFormat(destination, "", out charsWritten);
			}
		}

		private bool TryFormat(Span<char> destination, ReadOnlySpan<char> outerName, out int charsWritten)
		{
			if (outerName.Length != 0 && UhtFCString.IsDigit(outerName[0]))
			{
				return destination.TryWrite($"_{outerName}_event{FunctionName}_Parms", out charsWritten);
			}
			else
			{
				return destination.TryWrite($"{outerName}_event{FunctionName}_Parms", out charsWritten);
			}
		}
	}

	/// <summary>
	/// Static name for an object
	/// </summary>
	/// <param name="Object">The object in question</param>
	public record struct UhtStaticsName(UhtObject Object) : ISpanFormattable
	{
		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <summary>
		/// Convert to a string
		/// </summary>
		/// <param name="format"></param>
		/// <param name="formatProvider"></param>
		/// <returns></returns>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <summary>
		/// Format the expression
		/// </summary>
		/// <param name="destination"></param>
		/// <param name="charsWritten"></param>
		/// <param name="format"></param>
		/// <param name="provider"></param>
		/// <returns></returns>
		public bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			return destination.TryWrite($"{new UhtRegisteredSingletonName(Object)}_Statics", out charsWritten);
		}
	}

	/// <summary>
	/// Proxy name of a verse class
	/// </summary>
	/// <param name="Class">The object in question</param>
	public record struct UhtVerseProxyName(UhtClass Class) : ISpanFormattable
	{
		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <summary>
		/// Convert to a string
		/// </summary>
		/// <param name="format"></param>
		/// <param name="formatProvider"></param>
		/// <returns></returns>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <summary>
		/// Format the expression
		/// </summary>
		/// <param name="destination"></param>
		/// <param name="charsWritten"></param>
		/// <param name="format"></param>
		/// <param name="provider"></param>
		/// <returns></returns>
		public bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			return destination.TryWrite($"{Class.SelfOrNativeInterface.SourceName}{UhtNames.VerseProxySuffix}", out charsWritten);
		}
	}

	/// <summary>
	/// Collection of extensions to return the type expressions
	/// </summary>
#pragma warning disable CA1708 // Identifiers should differ by more than case
	public static class UhtCodeGeneratorFormattablesExtensions
#pragma warning restore CA1708 // Identifiers should differ by more than case
	{

#pragma warning disable CA1034 // Nested types should not be visible
		extension(UhtHeaderFile headerFile)
#pragma warning restore CA1034 // Nested types should not be visible
		{

			/// <summary>
			/// Return the file id for the header (THIS IS EXPENSIVE)
			/// </summary>
			/// <returns></returns>
			public UhtHeaderFileID ExpensiveFileID => new(headerFile);
		}

#pragma warning disable CA1034 // Nested types should not be visible
		extension(UhtType type)
#pragma warning restore CA1034 // Nested types should not be visible
		{

			/// <summary>
			/// Return the event parameters struct name
			/// </summary>
			/// <param name="functionName">Name of the function</param>
			/// <returns></returns>
			public UhtEventStructParametersName GetEventStructParametersName(string functionName) => new(type, functionName);
		}

#pragma warning disable CA1034 // Nested types should not be visible
		extension(UhtObject type)
#pragma warning restore CA1034 // Nested types should not be visible
		{

			/// <summary>
			/// Return the statics name expression for the object
			/// </summary>
			/// <returns></returns>
			public UhtStaticsName StaticsName => new(type);
		}

#pragma warning disable CA1034 // Nested types should not be visible
		extension(UhtClass type)
#pragma warning restore CA1034 // Nested types should not be visible
		{

			/// <summary>
			/// Return the verse proxy name
			/// </summary>
			/// <returns></returns>
			public UhtVerseProxyName VerseProxyName => new(type);
		}
	}
}
