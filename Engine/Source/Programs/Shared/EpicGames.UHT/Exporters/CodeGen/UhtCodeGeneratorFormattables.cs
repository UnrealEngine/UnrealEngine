// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using System.Runtime.CompilerServices;
using System.Runtime.Intrinsics;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen
{

	/// <summary>
	/// File ID for the given header
	/// </summary>
	public record struct UhtHeaderFileID : ISpanFormattable
	{
		private readonly string _fileID;

		/// <summary>
		/// Generate the file ID for the header file
		/// </summary>
		/// <param name="headerFile"></param>
		public UhtHeaderFileID(UhtHeaderFile headerFile)
		{
			_fileID = GenerateFileID(headerFile.Session, headerFile.FilePath);
		}

		/// <summary>
		/// Return the macro name formattable for this header file id 
		/// </summary>
		/// <param name="lineNumber"></param>
		/// <param name="macroSuffix"></param>
		/// <param name="defineScope"></param>
		/// <param name="includeSuffix"></param>
		/// <returns></returns>
		public readonly UhtMacroName MacroName(int lineNumber, string macroSuffix, UhtDefineScope defineScope = UhtDefineScope.None, bool includeSuffix = true)
			=> new(this, lineNumber, macroSuffix, defineScope, includeSuffix);

		/// <summary>
		/// Return the macro name formattable for this header file id 
		/// </summary>
		/// <param name="type"></param>
		/// <param name="macroSuffix"></param>
		/// <param name="defineScope"></param>
		/// <param name="includeSuffix"></param>
		/// <returns></returns>
		public readonly UhtMacroName MacroName(UhtType type, string macroSuffix, UhtDefineScope defineScope = UhtDefineScope.None, bool includeSuffix = true)
			=> new(this, type, macroSuffix, defineScope, includeSuffix);

		/// <inheritdoc/>
		public override readonly string ToString() => _fileID;

		/// <summary>
		/// Convert to a string
		/// </summary>
		/// <param name="format"></param>
		/// <param name="formatProvider"></param>
		/// <returns></returns>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => _fileID;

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
			return destination.TryWrite($"{_fileID}", out charsWritten);
		}

		private static string GenerateFileID(UhtSession session, string filePath)
		{
			// Try and make a relative path to either the engine or project directory
			bool isRelative = !Path.IsPathRooted(filePath);
			(filePath, isRelative) = MakeRelativePath(filePath, isRelative, session.EngineDirectory);
			(filePath, isRelative) = MakeRelativePath(filePath, isRelative, session.ProjectDirectory);

			// Remove any leading ..\ or ../
			ReadOnlySpan<char> sourceSpan = filePath.AsSpan();
			if (isRelative)
			{
				while (sourceSpan.Length > 2 &&
					sourceSpan[0] == '.' &&
					sourceSpan[1] == '.' &&
					(sourceSpan[2] == '\\' || sourceSpan[2] == '/'))
				{
					sourceSpan = sourceSpan[3..];
				}
			}

			// Copy the remaining characters and replace anything that isn't alpha or numeric with '_'
			Span<char> destinationSpan = stackalloc char[sourceSpan.Length];
			sourceSpan.CopyTo(destinationSpan);
			for (int index = 0; index < destinationSpan.Length; ++index)
			{
				if (!UhtFCString.IsAlnum(destinationSpan[index]))
				{
					destinationSpan[index] = '_';
				}
			}

			// Format the final string
			return $"FID_{destinationSpan}";
		}

		private static (string filePath, bool isRelative) MakeRelativePath(string filePath, bool isRelative, string? possibleRoot)
		{
			if (!isRelative && possibleRoot != null)
			{
				string? directory = Path.GetDirectoryName(possibleRoot);
				if (!String.IsNullOrEmpty(directory))
				{
					filePath = Path.GetRelativePath(directory, filePath);
					isRelative = !Path.IsPathRooted(filePath);
				}
			}
			return (filePath, isRelative);
		}
	}

	/// <summary>
	/// Generates a macro name
	/// </summary>
	public record struct UhtMacroName : ISpanFormattable
	{
		private readonly UhtHeaderFileID _fileID;
		private readonly int _lineNumber;
		private readonly string _macroSuffix;
		private readonly UhtDefineScope _defineScope;

		/// <summary>
		/// Construct a new macro name formattable
		/// </summary>
		/// <param name="fileID"></param>
		/// <param name="lineNumber"></param>
		/// <param name="macroSuffix"></param>
		/// <param name="defineScope"></param>
		/// <param name="includeSuffix"></param>
		public UhtMacroName(UhtHeaderFileID fileID, int lineNumber, string macroSuffix, UhtDefineScope defineScope = UhtDefineScope.None, bool includeSuffix = true)
		{
			_fileID = fileID;
			_lineNumber = lineNumber;
			_macroSuffix = macroSuffix;
			_defineScope = includeSuffix ? defineScope : UhtDefineScope.None;
		}

		/// <summary>
		/// Construct a new macro name formattable
		/// </summary>
		/// <param name="fileID"></param>
		/// <param name="type"></param>
		/// <param name="macroSuffix"></param>
		/// <param name="defineScope"></param>
		/// <param name="includeSuffix"></param>
		public UhtMacroName(UhtHeaderFileID fileID, UhtType type, string macroSuffix, UhtDefineScope defineScope = UhtDefineScope.None, bool includeSuffix = true)
		{
			_fileID = fileID;
			_lineNumber = GetMacroLineNumber(type);
			_macroSuffix = macroSuffix;
			_defineScope = includeSuffix? defineScope : UhtDefineScope.None;
		}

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
			return destination.TryWrite($"{_fileID}_{_lineNumber}_{_macroSuffix}{GetScopeSuffix()}", out charsWritten);
		}

		private static int GetMacroLineNumber(UhtType type)
		{
			return type switch
			{
				UhtClass classObj => classObj.GeneratedBodyLineNumber,
				UhtScriptStruct scriptStruct => scriptStruct.MacroDeclaredLineNumber,
				UhtPartial partial => partial.MacroDeclaredLineNumber,
				UhtFunction function => function.MacroLineNumber,
				_ => throw new UhtException(type, "Can not use given type to create a macro"),
			};
		}

		private string GetScopeSuffix()
		{
			return _defineScope switch
			{
				UhtDefineScope.None => "",
				UhtDefineScope.EditorOnlyData => "_EOD",
				UhtDefineScope.Editor => "_EDITOR",
				UhtDefineScope.Tests => "_TESTS",
				UhtDefineScope.VerseVM => "_VM",
				UhtDefineScope.VerseBPVM => "_BPVM",
				_ => $"_{(int)_defineScope}",
			};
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
			return destination.TryWrite($"{Class.SelfOrNativeInterface.SourceName[1..]}", out charsWritten);
		}
	}

	/// <summary>
	/// Generate a UTF8 string literal
	/// </summary>
	public record struct UhtUtf8Literal(string? Literal) : ISpanFormattable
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
			if (String.IsNullOrEmpty(Literal))
			{
				return destination.TryWrite($"\"\"", out charsWritten);
			}

			ReadOnlySpan<char> source = Literal.AsSpan();
			if (Vector128.IsHardwareAccelerated)
			{
				if (source.IndexOfAnyExceptInRange((char)32, (char)127) == -1 && source.IndexOf('"') == -1 && source.IndexOf('\\') == -1)
				{
					return destination.TryWrite($"\"{source}\"", out charsWritten);
				}
			}

			int destinationLength = destination.Length;
			charsWritten = 0;

			// Start the string
			if (!TryAddChar(ref destination, '\"'))
			{
				return false;
			}

			bool trailingHex = false;
			while (true)
			{

				// Scan through the string copying anything that doesn't need encoding 
				{
					int length = source.Length;
					int index = 0;

					// Scan forward looking for anything that can just be blindly copied
					while (index < length)
					{
						char cskip = source[index];
						if (cskip < 31 || cskip > 127 || cskip == '"' || cskip == '\\')
						{
							break;
						}
						++index;
					}

					// If we found anything
					if (index > 0)
					{
						// We close and open the literal here in order to ensure that successive hex characters aren't appended to the hex sequence, causing a different number
						if (trailingHex && UhtFCString.IsHexDigit(source[0]))
						{
							if (!TryAddCharPair(ref destination, '\"', '\"'))
							{
								return false;
							}
						}
						if (destination.Length < index)
						{
							return false;
						}
						source[..index].CopyTo(destination[..index]);
						source = source[index..];
						destination = destination[index..];
					}
				}

				// We have either reached the end of the string, break
				if (source.Length == 0)
				{
					break;
				}

				// This character requires special processing
				char c = source[0];
				source = source[1..];
				switch (c)
				{
					case '\r':
						// We always drop the \r.  Don't reset trailingHex since we didn't add anything
						break;
					case '\n':
						trailingHex = false;
						if (!TryAddCharPair(ref destination, '\\', 'n'))
						{
							return false;
						}
						break;
					case '\\':
						trailingHex = false;
						if (!TryAddCharPair(ref destination, '\\', '\\'))
						{
							return false;
						}
						break;
					case '\"':
						trailingHex = false;
						if (!TryAddCharPair(ref destination, '\\', '\"'))
						{
							return false;
						}
						break;
					default:
						if (c < 31)
						{
							trailingHex = true;
							if (!TryEscapeUtf32(ref destination, c))
							{
								return false;
							}
						}
						else
						{
							trailingHex = false;
							if (Char.IsHighSurrogate(c))
							{
								if (source.Length == 0)
								{
									if (!TryAddChar(ref destination, '?'))
									{
										return false;
									}
									break;
								}

								char clow = source[0];
								if (Char.IsLowSurrogate(clow))
								{
									source = source[1..];
									trailingHex = true;
									if (!TryEscapeUtf32(ref destination, (ulong)Char.ConvertToUtf32(c, clow)))
									{
										return false;
									}
								}
								else
								{
									if (!TryAddChar(ref destination, '?'))
									{
										return false;
									}
								}
							}
							else if (Char.IsLowSurrogate(c))
							{
								if (!TryAddChar(ref destination, '?'))
								{
									return false;
								}
							}
							else
							{
								trailingHex = true;
								if (!TryEscapeUtf32(ref destination, c))
								{
									return false;
								}
							}
						}
						break;
				}
			}

			// Terminate the string
			if (!TryAddChar(ref destination, '\"'))
			{
				return false;
			}
			charsWritten = destinationLength - destination.Length;
			return true;
		}

		/// <summary>
		/// Encode a single UTF32 value as UTF8 characters
		/// </summary>
		/// <param name="destination"></param>
		/// <param name="c">Value to write</param>
		/// <returns>True if there was room in destination</returns>
		private static bool TryEscapeUtf32(ref Span<char> destination, ulong c)
		{
			int charsWritten;
			bool result;
			if (c < 0x80)
			{
				result = destination.TryWrite($"\\x{c,0:x2}", out charsWritten);
			}
			else if (c < 0x800)
			{
				result = destination.TryWrite($"\\x{(0xC0 + (c >> 6)),0:x2}\\x{(0x80 + (c & 0x3f)),0:x2}", out charsWritten);
			}
			else if (c < 0x10000)
			{
				result = destination.TryWrite($"\\x{(0xE0 + (c >> 12)),0:x2}\\x{(0x80 + ((c >> 6) & 0x3f)),0:x2}\\x{(0x80 + (c & 0x3f)),0:x2}", out charsWritten);
			}
			else
			{
				result = destination.TryWrite($"\\x{(0xF0 + (c >> 18)),0:x2}\\x{(0x80 + ((c >> 12) & 0x3f)),0:x2}\\x{(0x80 + ((c >> 6) & 0x3f)),0:x2}\\x{(0x80 + (c & 0x3f)),0:x2}", out charsWritten);
			}
			if (result)
			{
				destination = destination[charsWritten..];
			}
			return result;
		}

		/// <summary>
		/// Add a single character to the destination
		/// </summary>
		/// <param name="destination"></param>
		/// <param name="c"></param>
		/// <returns></returns>
		[MethodImpl(MethodImplOptions.AggressiveInlining)]
		private static bool TryAddChar(ref Span<char> destination, char c)
		{
			if (destination.Length < 1)
			{
				return false;
			}
			destination[0] = c;
			destination = destination[1..];
			return true;
		}

		/// <summary>
		/// Add a pair of characters to the destination
		/// </summary>
		/// <param name="destination"></param>
		/// <param name="c1"></param>
		/// <param name="c2"></param>
		/// <returns></returns>
		[MethodImpl(MethodImplOptions.AggressiveInlining)]
		private static bool TryAddCharPair(ref Span<char> destination, char c1, char c2)
		{
			if (destination.Length < 2)
			{
				return false;
			}
			destination[0] = c1;
			destination[1] = c2;
			destination = destination[2..];
			return true;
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

#pragma warning disable CA1034 // Nested types should not be visible
		extension(string literal)
#pragma warning restore CA1034 // Nested types should not be visible
		{

			/// <summary>
			/// Return formattable to generate a UTF8 string literal
			/// </summary>
			/// <returns></returns>
			public UhtUtf8Literal Utf8Literal => new(literal);
		}
	}
}
