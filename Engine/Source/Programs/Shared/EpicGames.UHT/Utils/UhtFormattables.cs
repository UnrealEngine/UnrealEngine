// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Runtime.InteropServices;
using EpicGames.Core;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Utils
{

	/// <summary>
	/// Helpers for formattables that write their output in pieces
	/// </summary>
	internal static class UhtSpanWriter
	{

		/// <summary>
		/// Append text to the destination and advance it
		/// </summary>
		/// <param name="destination">Remaining destination</param>
		/// <param name="text">Text to append</param>
		/// <returns>True if there was room in the destination</returns>
		public static bool TryAppend(ref Span<char> destination, ReadOnlySpan<char> text)
		{
			if (!text.TryCopyTo(destination))
			{
				return false;
			}
			destination = destination[text.Length..];
			return true;
		}

		/// <summary>
		/// Append a character to the destination and advance it
		/// </summary>
		/// <param name="destination">Remaining destination</param>
		/// <param name="c">Character to append</param>
		/// <returns>True if there was room in the destination</returns>
		public static bool TryAppend(ref Span<char> destination, char c)
		{
			if (destination.IsEmpty)
			{
				return false;
			}
			destination[0] = c;
			destination = destination[1..];
			return true;
		}
	}

	/// <summary>
	/// Type tokens formatted the way they appear in C++: identifiers are separated by a space, and commas are followed by one
	/// </summary>
	public readonly struct UhtTokensText : ISpanFormattable
	{
		private readonly ReadOnlyMemory<UhtToken> _tokens;
		private readonly List<UhtToken>? _tokenList;
		private readonly bool _isNullList;

		/// <summary>
		/// Construct the text of the given tokens
		/// </summary>
		/// <param name="tokens">Tokens to format</param>
		public UhtTokensText(ReadOnlyMemory<UhtToken> tokens)
		{
			_tokens = tokens;
			_tokenList = null;
			_isNullList = false;
		}

		/// <summary>
		/// Construct the text of the given token list.  A null list formats as nothing.
		/// </summary>
		/// <param name="tokenList">Tokens to format</param>
		public UhtTokensText(List<UhtToken>? tokenList)
		{
			_tokens = ReadOnlyMemory<UhtToken>.Empty;
			_tokenList = tokenList;
			_isNullList = tokenList == null;
		}

		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <inheritdoc/>
		public readonly bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			if (_isNullList)
			{
				charsWritten = 0;
				return true;
			}
			return TryFormat(_tokenList != null ? CollectionsMarshal.AsSpan(_tokenList) : _tokens.Span, destination, out charsWritten);
		}

		/// <summary>
		/// Format the given tokens
		/// </summary>
		/// <param name="tokens">Tokens to format</param>
		/// <param name="destination">Destination of the text</param>
		/// <param name="charsWritten">Number of characters written</param>
		/// <returns>True if there was room in the destination</returns>
		public static bool TryFormat(ReadOnlySpan<UhtToken> tokens, Span<char> destination, out int charsWritten)
		{
			charsWritten = 0;
			Span<char> remaining = destination;
			if (tokens.IsEmpty)
			{
				if (!UhtSpanWriter.TryAppend(ref remaining, "(empty type)"))
				{
					return false;
				}
			}
			else
			{
				bool priorIsIdentifier = false;
				foreach (UhtToken token in tokens)
				{
					bool isIdentifier = token.IsIdentifier();
					if (priorIsIdentifier && isIdentifier && !UhtSpanWriter.TryAppend(ref remaining, ' '))
					{
						return false;
					}
					if (!UhtSpanWriter.TryAppend(ref remaining, token.IsEndType() ? "<none>" : token.Value.Span))
					{
						return false;
					}
					if (token.IsSymbol(',') && !UhtSpanWriter.TryAppend(ref remaining, ' '))
					{
						return false;
					}
					priorIsIdentifier = isIdentifier;
				}
			}
			charsWritten = destination.Length - remaining.Length;
			return true;
		}
	}

	/// <summary>
	/// Name of the variable holding a function thunk parameter (Z_Param_[Out_]Name)
	/// </summary>
	/// <param name="Property">Parameter property</param>
	public record struct UhtFunctionThunkParameterName(UhtProperty Property) : ISpanFormattable
	{

		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <inheritdoc/>
		public readonly bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			return Property.PropertyFlags.HasAnyFlags(EPropertyFlags.OutParm)
				? destination.TryWrite($"{UhtProperty.FunctionParameterThunkPrefix}Out_{Property.EngineName}", out charsWritten)
				: destination.TryWrite($"{UhtProperty.FunctionParameterThunkPrefix}{Property.EngineName}", out charsWritten);
		}
	}

	/// <summary>
	/// Name of the static wrapper function of a property getter or setter
	/// </summary>
	/// <param name="Property">Property in question</param>
	/// <param name="IsGetter">If true, the getter wrapper, otherwise the setter wrapper</param>
	public record struct UhtPropertyAccessorWrapperName(UhtProperty Property, bool IsGetter) : ISpanFormattable
	{

		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <inheritdoc/>
		public readonly bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			return destination.TryWrite($"{(IsGetter ? "Get" : "Set")}{Property.SourceName}_WrapperImpl", out charsWritten);
		}
	}

	/// <summary>
	/// A Verse name encoded so it can be represented as an FName
	/// </summary>
	/// <param name="Name">Verse name to encode</param>
	public record struct UhtEncodedVerseName(string Name) : ISpanFormattable
	{

		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <summary>
		/// Maximum length of the encoded form of a name (every character can be encoded as _xx)
		/// </summary>
		/// <param name="nameLength">Length of the name</param>
		/// <returns>Maximum length of the encoded name</returns>
		public static int MaxEncodedLength(int nameLength) => nameLength * 3;

		/// <inheritdoc/>
		public readonly bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			return TryFormat(Name, destination, out charsWritten);
		}

		/// <summary>
		/// Encode the given Verse name
		/// </summary>
		/// <param name="name">Name to encode</param>
		/// <param name="destination">Destination of the encoded name</param>
		/// <param name="charsWritten">Number of characters written</param>
		/// <returns>True if there was room in the destination</returns>
		public static bool TryFormat(ReadOnlySpan<char> name, Span<char> destination, out int charsWritten)
		{
			charsWritten = 0;
			Span<char> remaining = destination;
			bool isFirstChar = true;
			while (!name.IsEmpty)
			{
				char c = name[0];
				name = name[1..];

				bool appended;
				if ((c >= 'a' && c <= 'z')
					|| (c >= 'A' && c <= 'Z')
					|| (c >= '0' && c <= '9' && !isFirstChar))
				{
					appended = UhtSpanWriter.TryAppend(ref remaining, c);
				}
				else if (c == '[' && !name.IsEmpty && name[0] == ']')
				{
					name = name[1..];
					appended = UhtSpanWriter.TryAppend(ref remaining, "_K");
				}
				else if (c == '-' && !name.IsEmpty && name[0] == '>')
				{
					name = name[1..];
					appended = UhtSpanWriter.TryAppend(ref remaining, "_T");
				}
				else if (c >= 0x80)
				{
					throw new UhtIceException("UHT does not currently support non-ASCII characters in Verse names");
				}
				else
				{
					string? escape = c switch
					{
						'_' => "__",
						'(' => "_L",
						',' => "_M",
						':' => "_N",
						'^' => "_P",
						'?' => "_Q",
						')' => "_R",
						'\'' => "_U",
						_ => null,
					};
					if (escape != null)
					{
						appended = UhtSpanWriter.TryAppend(ref remaining, escape);
					}
					else
					{
						appended = remaining.TryWrite(CultureInfo.InvariantCulture, $"_{(uint)c:x2}", out int hexWritten);
						if (appended)
						{
							remaining = remaining[hexWritten..];
						}
					}
				}

				if (!appended)
				{
					return false;
				}
				isFirstChar = false;
			}
			charsWritten = destination.Length - remaining.Length;
			return true;
		}
	}

	/// <summary>
	/// Expression used to format the outer names of a type
	/// </summary>
	/// <param name="Outer">The type in question</param>
	public record struct UhtOuterNames(UhtType? Outer) : ISpanFormattable
	{
		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <inheritdoc/>
		public readonly bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			if (Outer == null)
			{
				charsWritten = 0;
				return true;
			}
			else if (Outer is UhtClass)
			{
				return destination.TryWrite($"_{Outer.SourceName}", out charsWritten);
			}
			else if (Outer is UhtScriptStruct)
			{
				// Structs can also have UPackage outer.
				if (Outer.Outer is not UhtPackage)
				{
					return destination.TryWrite($"{new UhtOuterNames(Outer.Outer)}_{Outer.SourceName}", out charsWritten);
				}
				else
				{
					return destination.TryWrite($"_{Outer.SourceName}", out charsWritten);
				}
			}
			else if (Outer is UhtPackage package)
			{
				return destination.TryWrite($"_{package.Module.ShortName}", out charsWritten);
			}
			else
			{
				return destination.TryWrite($"{new UhtOuterNames(Outer.Outer)}_{Outer.EngineName}", out charsWritten);
			}
		}
	}

	/// <summary>
	/// Stripped package name
	/// </summary>
	/// <param name="Package">Package in question</param>
	public record struct UhtPackageStrippedName(UhtPackage Package) : ISpanFormattable
	{

		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <inheritdoc/>
		public readonly bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			if (destination.Length < Package.SourceName.Length)
			{
				charsWritten = 0;
				return false;
			}
			charsWritten = Package.SourceName.Length;
			Span<char> strippedName = destination[..charsWritten];
			Package.SourceName.CopyTo(strippedName);
			strippedName.Replace('/', '_');
			return true;
		}
	}

	/// <summary>
	/// Name of the registration singleton
	/// </summary>
	/// <param name="Object">Object in question</param>
	public record struct UhtRegisteredSingletonName(UhtObject Object) : ISpanFormattable
	{

		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <inheritdoc/>
		public bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			if (Object is null)
			{
				return destination.TryWrite($"nullptr", out charsWritten);
			}
			else if (Object is UhtPackage package)
			{
				return destination.TryWrite($"Z_Construct_UPackage_{package.StrippedName}", out charsWritten);
			}
			else
			{
				return destination.TryWrite($"Z_Construct_U{Object.EngineClassName}{new UhtOuterNames(Object)}", out charsWritten);
			}
		}
	}

	/// <summary>
	/// Code snippet for referencing a registered type
	/// </summary>
	/// <param name="Object">Object in question</param>
	public record struct UhtRegisteredExternalDecl(UhtObject Object) : ISpanFormattable
	{

		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <inheritdoc/>
		public bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			if (Object is null)
			{
				return destination.TryWrite($"nullptr", out charsWritten);
			}
			else if (Object is UhtPackage package)
			{
				return destination.TryWrite($"UPackage* {package.RegisteredSingletonName}(ETypeConstructPhase);", out charsWritten);
			}
			else
			{
				return destination.TryWrite($"{Object.Module.Api}U{Object.EngineLinkClassName}* {Object.RegisteredSingletonName}(ETypeConstructPhase);", out charsWritten);
			}
		}
	}

	/// <summary>
	/// Name of the const init singleton
	/// </summary>
	/// <param name="Object">Object in question</param>
	public record struct UhtConstInitSingletonName(UhtObject Object) : ISpanFormattable
	{

		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <inheritdoc/>
		public bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			if (Object is null)
			{
				return destination.TryWrite($"nullptr", out charsWritten);
			}
			else if (Object is UhtPackage package)
			{
				return destination.TryWrite($"Z_ConstInit_UPackage_{package.StrippedName}", out charsWritten);
			}
			else if (Object is UhtPartial)
			{
				return destination.TryWrite($"{Object.RegisteredSingletonName}_PartialParams", out charsWritten);
			}
			else
			{
				return destination.TryWrite($"Z_ConstInit_U{Object.EngineClassName}{new UhtOuterNames(Object)}", out charsWritten);
			}
		}
	}

	/// <summary>
	/// Code snippet to reference a type
	/// </summary>
	/// <param name="Object">Object in question</param>
	public record struct UhtConstInitExternalDecl(UhtObject Object) : ISpanFormattable
	{

		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <inheritdoc/>
		public bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			if (Object is null)
			{
				return destination.TryWrite($"nullptr", out charsWritten);
			}
			else if (Object is UhtPackage package)
			{
				return destination.TryWrite($"extern UE_CONSTINIT_UOBJECT_DECL UPackage {package.ConstInitSingletonName};", out charsWritten);
			}
			else if (Object is UhtPartial)
			{
				return destination.TryWrite($"extern UE_CONSTINIT_UOBJECT_DECL UE::CoreUObject::Private::FPartialClass {Object.ConstInitSingletonName};", out charsWritten);
			}
			else
			{
				return destination.TryWrite($"extern UE_CONSTINIT_UOBJECT_DECL TNoDestroy<U{Object.EngineClassName}> {Object.ConstInitSingletonName};", out charsWritten);
			}
		}
	}

	/// <summary>
	/// Name of the singleton
	/// </summary>
	/// <param name="Object">Object in question</param>
	/// <param name="SingletonType">The type of singleton requested</param>
	public record struct UhtSingletonName(UhtObject Object, UhtSingletonType SingletonType) : ISpanFormattable
	{

		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <inheritdoc/>
		public bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			return SingletonType switch
			{
				UhtSingletonType.Registered or UhtSingletonType.Unregistered => destination.TryWrite($"{Object.RegisteredSingletonName}", out charsWritten),
				UhtSingletonType.ConstInit => destination.TryWrite($"{Object.ConstInitSingletonName}", out charsWritten),
				_ => throw new UhtIceException("Unexpected singleton type")
			};
		}
	}

	/// <summary>
	/// A structure that will format a references to a given singleton name for an object.
	/// </summary>
	/// <param name="Linker">The linker object used to query information about the singleton and object</param>
	/// <param name="Obj">The object in question, can be null</param>
	/// <param name="Type">The singleton type</param>
	public readonly record struct UhtSingletonRef(IUhtObjectLinker Linker, UhtObject? Obj, UhtSingletonType Type) : ISpanFormattable
	{
		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <inheritdoc/>
		public bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			if (Obj == null)
			{
				return destination.TryWrite($"nullptr", out charsWritten);
			}
			if (Type == UhtSingletonType.ConstInit && Linker.IsCrossModuleRef(Obj))
			{
				return destination.TryWrite($"UHT_LINK_{Obj.Module.ShortName}({Linker.GetModuleIndex(Obj.Module)}, {Linker.GetObjectIndex(Obj)}, &{Obj!.GetSingletonName(Type)})", out charsWritten);
			}
			return destination.TryWrite($"&{Obj!.GetSingletonName(Type)}", out charsWritten);
		}
	}

	/// <summary>
	/// Fully qualified source name
	/// </summary>
	/// <param name="FieldObj">field in question</param>
	public record struct UhtFullyQualifiedSourceName(UhtField? FieldObj) : ISpanFormattable
	{

		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <inheritdoc/>
		public bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			if (FieldObj == null)
			{
				charsWritten = 0;
				return true;
			}
			return destination.TryWrite($"{FieldObj.Namespace.FullSourceName}{FieldObj.SourceName}", out charsWritten);
		}
	}

	/// <summary>
	/// Enum's fully qualified underlying cpp type
	/// </summary>
	/// <param name="Enum">Enum in question</param>
	public record struct UhtFullyQualifiedCppType(UhtEnum Enum) : ISpanFormattable
	{

		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <inheritdoc/>
		public bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			return destination.TryWrite($"{Enum.Namespace.FullSourceName}{Enum.CppType}", out charsWritten);
		}
	}

	/// <summary>
	/// The modules UE Verse VNI package name
	/// </summary>
	/// <param name="Module">Module in question</param>
	public record struct UhtVerseUEVNIPackageName(UhtModule Module) : ISpanFormattable
	{

		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <inheritdoc/>
		public bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			return destination.TryWrite($"/{Module.Module.VerseMountPoint}/_Verse/VNI/{Module.Module.Name}", out charsWritten);
		}
	}

	/// <summary>
	/// The modules UE Verse package name
	/// </summary>
	/// <param name="Module">Module in question</param>
	public record struct UhtVerseUEPackageName(UhtModule Module) : ISpanFormattable
	{

		/// <inheritdoc/>
		public override readonly string ToString() => $"{this}";

		/// <inheritdoc/>
		public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

		/// <inheritdoc/>
		public bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
		{
			return destination.TryWrite($"{Module.Module.VerseMountPoint}/{Module.Module.Name}", out charsWritten);
		}
	}

	/// <summary>
	/// Collection of extensions to return the type expressions
	/// </summary>
	static class UhtFormattablesExtensions
	{
		extension(UhtObject obj)
		{

			/// <summary>
			/// Return the registered singleton name expression for the object 
			/// </summary>
			/// <returns></returns>
			public UhtRegisteredSingletonName RegisteredSingletonName => new(obj);

			/// <summary>
			/// Return the code snippet for referencing the registered object
			/// </summary>
			/// <returns></returns>
			public UhtRegisteredExternalDecl RegisteredExternalDecl => new(obj);

			/// <summary>
			/// Return the const init singleton name expression for the object 
			/// </summary>
			/// <returns></returns>
			public UhtConstInitSingletonName ConstInitSingletonName => new(obj);

			/// <summary>
			/// Returns the code snippet for referencing the const init object
			/// </summary>
			public UhtConstInitExternalDecl ConstInitExternalDecl => new(obj);

			/// <summary>
			/// Get an arbitrary singleton name
			/// </summary>
			/// <param name="singletonType">Singleton name type</param>
			/// <returns></returns>
			public UhtSingletonName GetSingletonName(UhtSingletonType singletonType) => new(obj, singletonType);
		}

		extension(UhtField fieldObj)
		{
			/// <summary>
			/// Fully qualified name of the field in source, i.e. Namespace and SourceName concatenated.
			/// </summary>
			public UhtFullyQualifiedSourceName FullyQualifiedSourceName => new(fieldObj);
		}

		extension(UhtEnum enumObj)
		{
			/// <summary>
			/// Fully qualified cpp type name. Include enclosing namespace as well as CppType (which may include enum's own namespace) 
			/// </summary>
			public UhtFullyQualifiedCppType FullyQualifiedCppType => new(enumObj);
		}

		extension(UhtProperty property)
		{
			/// <summary>
			/// Name of the variable holding the function thunk parameter
			/// </summary>
			public UhtFunctionThunkParameterName FunctionThunkParameterName => new(property);

			/// <summary>
			/// Name of the static wrapper function of the property getter
			/// </summary>
			public UhtPropertyAccessorWrapperName GetterWrapperName => new(property, true);

			/// <summary>
			/// Name of the static wrapper function of the property setter
			/// </summary>
			public UhtPropertyAccessorWrapperName SetterWrapperName => new(property, false);
		}

		extension(Memory<UhtToken> tokens)
		{
			/// <summary>
			/// The tokens formatted as C++ text
			/// </summary>
			public UhtTokensText CppText => new(tokens);
		}

		extension(ReadOnlyMemory<UhtToken> tokens)
		{
			/// <summary>
			/// The tokens formatted as C++ text
			/// </summary>
			public UhtTokensText CppText => new(tokens);
		}

		extension(List<UhtToken>? tokens)
		{
			/// <summary>
			/// The tokens formatted as C++ text.  A null list formats as nothing.
			/// </summary>
			public UhtTokensText CppText => new(tokens);
		}

		extension(string name)
		{
			/// <summary>
			/// The Verse name encoded so it can be represented as an FName
			/// </summary>
			public UhtEncodedVerseName EncodedVerseName => new(name);
		}

		extension(UhtPackage package)
		{
			/// <summary>
			/// Source name of the package with the '/' converted to '_'
			/// </summary>
			public UhtPackageStrippedName StrippedName => new(package);
		}

		extension(UhtModule module)
		{
			/// <summary>
			/// Return the Verse UE VNI package name
			/// </summary>
			public UhtVerseUEVNIPackageName VerseUEVNIPackageName => new(module);

			/// <summary>
			/// Return the Verse UE package name
			/// </summary>
			public UhtVerseUEPackageName VerseUEPackageName => new(module);
		}

		extension(IUhtObjectLinker linker)
		{
			/// <summary>
			/// Returns a structure that will format a references to a given singleton name for an object.
			/// </summary>
			/// <param name="obj">The object in question, can be null</param>
			/// <param name="type">The singleton type</param>
			/// <returns>The structure that will format the reference</returns>
			public UhtSingletonRef GetSingletonRef(UhtObject? obj, UhtSingletonType type) => new(linker, obj, type);

			/// <summary>
			/// Return a structure that will format a const init reference to a given singleton name for an object.
			/// </summary>
			/// <param name="obj"></param>
			/// <returns>The structure that will format the reference</returns>
			public UhtSingletonRef ConstInitSingletonRef(UhtObject? obj) => linker.GetSingletonRef(obj, UhtSingletonType.ConstInit);
		}
	}
}
