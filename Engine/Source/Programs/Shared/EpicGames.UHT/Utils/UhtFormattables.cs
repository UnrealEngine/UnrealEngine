// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Utils
{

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
