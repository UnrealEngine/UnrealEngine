// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Runtime.CompilerServices;
using System.Runtime.Intrinsics;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen
{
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
			UhtObject? ownerObject = Outer?.OwnerObject;
			if (ownerObject == null)
			{
				throw new UhtIceException("Unexpected null value for function's outer");
			}
			else if (ownerObject is UhtClass classObj)
			{
				return TryFormat(destination, classObj.EngineName, out charsWritten);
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
	/// Class flags passed to COMPILED_IN_FLAGS in DECLARE_CLASS2
	/// </summary>
	/// <param name="Class">Class in question</param>
	public record struct UhtCompiledInClassFlags(UhtClass Class) : ISpanFormattable
	{
		/// <summary>
		/// Flags in the order they are emitted after CLASS_Abstract (or 0)
		/// </summary>
		private static readonly (EClassFlags Flag, string Text)[] s_flags =
		[
			(EClassFlags.Transient, " | CLASS_Transient"),
			(EClassFlags.Optional, " | CLASS_Optional"),
			(EClassFlags.Partial, " | CLASS_Partial"),
			(EClassFlags.DefaultConfig, " | CLASS_DefaultConfig"),
			(EClassFlags.GlobalUserConfig, " | CLASS_GlobalUserConfig"),
			(EClassFlags.ProjectUserConfig, " | CLASS_ProjectUserConfig"),
			(EClassFlags.PerPlatformConfig, " | CLASS_PerPlatformConfig"),
			(EClassFlags.Config, " | CLASS_Config"),
			(EClassFlags.Interface, " | CLASS_Interface"),
			(EClassFlags.Deprecated, " | CLASS_Deprecated"),
		];

		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <inheritdoc/>
		public readonly bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			charsWritten = 0;
			Span<char> remaining = destination;
			if (!UhtSpanWriter.TryAppend(ref remaining, Class.ClassFlags.HasAnyFlags(EClassFlags.Abstract) ? "CLASS_Abstract" : "0"))
			{
				return false;
			}
			foreach ((EClassFlags flag, string text) in s_flags)
			{
				if (Class.ClassFlags.HasAnyFlags(flag) && !UhtSpanWriter.TryAppend(ref remaining, text))
				{
					return false;
				}
			}
			charsWritten = destination.Length - remaining.Length;
			return true;
		}
	}

	/// <summary>
	/// Access specifier emitted at the end of the GENERATED_BODY() macro
	/// </summary>
	/// <param name="Class">Class in question</param>
	public record struct UhtGeneratedBodyAccessSpecifier(UhtClass Class) : ISpanFormattable
	{
		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <inheritdoc/>
		public readonly bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			return Class.GeneratedBodyAccessSpecifier switch
			{
				UhtAccessSpecifier.Public => destination.TryWrite($"public:", out charsWritten),
				UhtAccessSpecifier.Private => destination.TryWrite($"private:", out charsWritten),
				UhtAccessSpecifier.Protected => destination.TryWrite($"protected:", out charsWritten),
				_ => destination.TryWrite($"static_assert(false, \"Unknown access specifier for GENERATED_BODY() macro in class {Class.EngineName}.\");", out charsWritten),
			};
		}
	}

	/// <summary>
	/// Overall return type of the C++ wrapper of a native callable Verse function
	/// </summary>
	/// <param name="Function">Function in question</param>
	public record struct UhtVerseNativeCallableReturnType(UhtFunction Function) : ISpanFormattable
	{
		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <inheritdoc/>
		public readonly bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			UhtProperty? returnProperty = Function.ReturnProperty;
			if (Function.FunctionExportFlags.HasAnyFlags(UhtFunctionExportFlags.VerseSuspends))
			{
				// The result of a coroutine is the R of TVerseTask<R> (see AppendVerseNativeCallableStubSignature)
				if (returnProperty == null)
				{
					return destination.TryWrite($"TVerseTask<void>", out charsWritten);
				}
				if (Function.Session.IsIncompleteReturn(returnProperty))
				{
					return destination.TryWrite($"TVerseTask<EVerseNativeCallResult>", out charsWritten);
				}
				return destination.TryWrite($"TVerseTask<{returnProperty.TypeTokens.GetFullDeclarationTokensWithoutWrapper("TVerseTask").CppText}>", out charsWritten);
			}
			if (returnProperty == null)
			{
				return destination.TryWrite($"void", out charsWritten);
			}
			if (Function.Session.IsIncompleteReturn(returnProperty))
			{
				return destination.TryWrite($"EVerseNativeCallResult", out charsWritten);
			}
			return destination.TryWrite($"TIfNoRuntimeError<{returnProperty.TypeTokens.AllTokens.CppText}>", out charsWritten);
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

			/// <summary>
			/// Return the class flags passed to COMPILED_IN_FLAGS
			/// </summary>
			public UhtCompiledInClassFlags CompiledInClassFlags => new(type);

			/// <summary>
			/// Return the access specifier emitted at the end of GENERATED_BODY()
			/// </summary>
			public UhtGeneratedBodyAccessSpecifier GeneratedBodyAccessSpecifierText => new(type);
		}

#pragma warning disable CA1034 // Nested types should not be visible
		extension(UhtFunction function)
#pragma warning restore CA1034 // Nested types should not be visible
		{

			/// <summary>
			/// Return the overall return type of the native callable wrapper
			/// </summary>
			public UhtVerseNativeCallableReturnType VerseNativeCallableReturnType => new(function);
		}

#pragma warning disable CA1034 // Nested types should not be visible
		extension(UhtModule type)
#pragma warning restore CA1034 // Nested types should not be visible
		{

			/// <summary>
			/// Return the symbol name for linkable objects
			/// </summary>
			public UhtCppIdentifier LinkableObjects => new("Z_LinkableObjects_", type.ShortName, null);

			/// <summary>
			/// Return the symbol name for linkable modules
			/// </summary>
			public UhtCppIdentifier LinkedModules => type.SortedReferencedModules.Count == 0
				? new(null, "{}", null)
				: new("Z_LinkedModules_", type.ShortName, null);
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

#pragma warning disable CA1034 // Nested types should not be visible
		extension(StringBuilder builder)
#pragma warning restore CA1034 // Nested types should not be visible
		{

			/// <summary>
			/// Append the VNI type description (not a formattable...)
			/// </summary>
			/// <param name="fieldObj"></param>
			/// <returns></returns>
			public StringBuilder AppendVniTypeDesc(UhtField fieldObj)
			{
				UhtModule module = fieldObj.Package.Module;
				builder.AppendLine($$"""
					static constexpr FVniTypeDesc NativeTypeDesc
					{
						.UEPackageName = TEXT("{{fieldObj.Package.EngineName}}"),
						.UEName = TEXT("{{fieldObj.EngineName}}"),
						.VersePackageDesc = &{{module.VniModuleStatics}}::{{module.VniPackageDesc}},
						.VersePackageName = TEXT("{{module.Module.VersePackageName}}"),
						.VerseModulePath = TEXT("{{module.Module.VersePath}}"),
						.VerseScopeName = TEXT("{{fieldObj.VerseName}}"),
					};
				""");
				return builder;
			}
		}
	}
}
