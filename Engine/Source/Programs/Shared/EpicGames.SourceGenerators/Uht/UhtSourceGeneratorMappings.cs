// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using EpicGames.SourceGenerators.Annotations;
using Microsoft.CodeAnalysis;

namespace EpicGames.SourceGenerators.Uht;

/// <summary>
/// Emits invocation of "Read{Type}" and "Write{Type}" methods on the
/// input cache reader and writers.  The invoked methods can not contain any predicates.
/// </summary>
/// <param name="FunctionSuffix">Type being read/written</param>
internal sealed record UhtSimpleTypeMapping(string FunctionSuffix) : IUhtTypeMapping
{
	private static readonly IUhtTypeMapping s_stringMapping = new UhtSimpleTypeMapping("String");
	private static readonly IUhtTypeMapping s_optionalStringMapping = new UhtSimpleTypeMapping("OptionalString");
	private static readonly IUhtTypeMapping s_booleanMapping = new UhtSimpleTypeMapping("Boolean");
	private static readonly IUhtTypeMapping s_int8Mapping = new UhtSimpleTypeMapping("Int8");
	private static readonly IUhtTypeMapping s_int16Mapping = new UhtSimpleTypeMapping("Int16");
	private static readonly IUhtTypeMapping s_int32Mapping = new UhtSimpleTypeMapping("Int32");
	private static readonly IUhtTypeMapping s_int64Mapping = new UhtSimpleTypeMapping("Int64");
	private static readonly IUhtTypeMapping s_uint8Mapping = new UhtSimpleTypeMapping("UInt8");
	private static readonly IUhtTypeMapping s_uint16Mapping = new UhtSimpleTypeMapping("UInt16");
	private static readonly IUhtTypeMapping s_uint32Mapping = new UhtSimpleTypeMapping("UInt32");
	private static readonly IUhtTypeMapping s_uint64Mapping = new UhtSimpleTypeMapping("UInt64");

	public void AppendInputCacheRead(StringBuilder builder, string elementName)
	{
		builder.Append($"reader.Read{FunctionSuffix}()");
	}

	public void AppendInputCacheWrite(StringBuilder builder, string elementName)
	{
		builder.Append($"writer.Write{FunctionSuffix}({elementName})");
	}

	public static IUhtTypeMapping? Map(ITypeSymbol type, bool isOptional)
	{
		if (type.SpecialType == SpecialType.System_String)
		{
			return isOptional ? s_optionalStringMapping : s_stringMapping;
		}
		return GetPrimitiveMapping(type.SpecialType);
	}

	public static IUhtTypeMapping? GetPrimitiveMapping(SpecialType specialType) => specialType switch
	{
		SpecialType.System_Boolean => s_booleanMapping,
		SpecialType.System_SByte => s_int8Mapping,
		SpecialType.System_Int16 => s_int16Mapping,
		SpecialType.System_Int32 => s_int32Mapping,
		SpecialType.System_Int64 => s_int64Mapping,
		SpecialType.System_Byte => s_uint8Mapping,
		SpecialType.System_UInt16 => s_uint16Mapping,
		SpecialType.System_UInt32 => s_uint32Mapping,
		SpecialType.System_UInt64 => s_uint64Mapping,
		_ => null,
	};
}

/// <summary>
/// Emits invocation of the underlying integer type including the casting required to convert to and from
/// the enum type.
/// </summary>
/// <param name="EnumType">The fully qualified name of the enum type</param>
/// <param name="UnderlyingType">The fully qualified name of the underlying integer type</param>
/// <param name="UnderlyingMapping">Mapping for the underlying integer type</param>
internal sealed record UhtEnumTypeMapping(string EnumType, string UnderlyingType, IUhtTypeMapping UnderlyingMapping) : IUhtTypeMapping
{
	public void AppendInputCacheRead(StringBuilder builder, string elementName)
	{
		builder.Append($"({EnumType})");
		UnderlyingMapping.AppendInputCacheRead(builder, elementName);
	}

	public void AppendInputCacheWrite(StringBuilder builder, string elementName)
	{
		UnderlyingMapping.AppendInputCacheWrite(builder, $"({UnderlyingType}){elementName}");
	}

	public static IUhtTypeMapping? Map(ITypeSymbol type)
	{
		if (type is not INamedTypeSymbol { TypeKind: TypeKind.Enum, EnumUnderlyingType: INamedTypeSymbol underlying })
		{
			return null;
		}

		IUhtTypeMapping? underlyingMapping = UhtSimpleTypeMapping.GetPrimitiveMapping(underlying.SpecialType);
		return underlyingMapping != null ? new UhtEnumTypeMapping(type.FullyQualifiedName, underlying.FullyQualifiedName, underlyingMapping) : null;
	}
}

/// <summary>
/// Emits the code to read/write from arrays and lists.  Includes the predicate to read/write each individual element.
/// </summary>
/// <param name="Reader">Method name used to read the collection</param>
/// <param name="Writer">Method name used to write the collection</param>
/// <param name="ElementMapping">Mapping object used to read/write each element</param>
internal sealed record UhtSequenceTypeMapping(string Reader, string Writer, IUhtTypeMapping ElementMapping) : IUhtTypeMapping
{
	public void AppendInputCacheRead(StringBuilder builder, string elementName)
	{
		builder.Append($"reader.{Reader}((reader) => ");
		ElementMapping.AppendInputCacheRead(builder, "");
		builder.Append($")");
	}

	public void AppendInputCacheWrite(StringBuilder builder, string elementName)
	{
		builder.Append($"writer.{Writer}({elementName}, (reader, value) => ");
		ElementMapping.AppendInputCacheWrite(builder, "value");
		builder.Append($")");
	}

	public static IUhtTypeMapping? Map(ITypeSymbol type, UhtSourceContext context, bool isOptional)
	{
		ITypeSymbol? element = SequenceElement(type, out bool isArray);
		if (element == null)
		{
			return null;
		}

		// ReadOptionalVariableLengthArray turns a -1 length back into an empty array rather than null, so a
		// nullable array cannot round-trip. The caller reports UHTC004 for this.
		if (isArray && isOptional)
		{
			return null;
		}

		IUhtTypeMapping? elementMapping = UhtSourceGeneratorMappings.Map(element, context);
		if (elementMapping == null)
		{
			return null;
		}

		if (isOptional)
		{
			return new UhtSequenceTypeMapping("ReadOptionalList", "WriteOptionalVariableLengthArray", elementMapping);
		}
		else if (isArray)
		{
			return new UhtSequenceTypeMapping("ReadVariableLengthArray", "WriteVariableLengthArray", elementMapping);
		}
		else
		{
			return new UhtSequenceTypeMapping("ReadList", "WriteVariableLengthArray", elementMapping);
		}
	}

	/// <summary>
	/// The element type of a supported sequence, or null when the type is not a sequence. Reads always
	/// materialize a <c>List&lt;T&gt;</c>, so the read-only collection interfaces are supported too.
	/// </summary>
	public static ITypeSymbol? SequenceElement(ITypeSymbol type, out bool isArray)
	{
		isArray = false;
		if (type is IArrayTypeSymbol { Rank: 1 } array)
		{
			isArray = true;
			return array.ElementType;
		}

		if (type is not INamedTypeSymbol { IsGenericType: true, TypeArguments.Length: 1 } named)
		{
			return null;
		}

		return named.OriginalDefinition.FullyQualifiedName switch
		{
			"global::System.Collections.Generic.List<T>"
			or "global::System.Collections.Generic.IReadOnlyList<T>"
			or "global::System.Collections.Generic.IList<T>"
			or "global::System.Collections.Generic.ICollection<T>"
			or "global::System.Collections.Generic.IReadOnlyCollection<T>"
			or "global::System.Collections.Generic.IEnumerable<T>" => named.TypeArguments[0],
			_ => null,
		};
	}
}

/// <summary>
/// Emits the code to read/write any type derived from UhtType.
/// </summary>
/// <param name="Cast">If required, the fully qualified name of the type being read/written.  Used for casting.</param>
/// <param name="IsOptional">True if the type being read/written is nullable</param>
internal sealed record UhtTypeTypeMapping(string Cast, bool IsOptional) : IUhtTypeMapping
{
	public void AppendInputCacheRead(StringBuilder builder, string elementName)
	{
		if (!IsOptional)
		{
			builder.Append('(');
		}
		builder.Append($"reader.ReadType()");
		if (!String.IsNullOrEmpty(Cast))
		{
			builder.Append($" as {Cast}");
		}
		if (!IsOptional)
		{
			builder.Append($")!");
		}
	}

	public void AppendInputCacheWrite(StringBuilder builder, string elementName)
	{
		builder.Append($"writer.WriteType({elementName})");
	}

	public static IUhtTypeMapping? Map(ITypeSymbol type, UhtSourceContext context, bool isOptional)
	{
		if (context.UhtType == null || !type.DerivesFrom(context.UhtType))
		{
			return null;
		}
		return new UhtTypeTypeMapping(type.IsOriginalDefinitionOfType(context.UhtType) ? "" : type.FullyQualifiedName, isOptional);
	}
}

/// <summary>
/// Handles the mapper for UHT types that have methods defined in the input cache reader and writer based 
/// on the name of the type.
/// </summary>
internal static class UhtInputCacheImplementedTypes
{
	/// <summary>
	/// Picks up reader/writer methods that already exist for a specific type, such as
	/// <c>ReadNamespace</c>/<c>WriteNamespace</c> for <c>UhtNamespace</c>, so those keep using the
	/// de-duplicating path the cache provides for them.
	/// </summary>
	public static IUhtTypeMapping? Map(ITypeSymbol type, UhtSourceContext context)
	{
		if (context.Reader == null || context.Writer == null || type.TypeKind is not (TypeKind.Class or TypeKind.Struct))
		{
			return null;
		}

		foreach (string suffix in ConventionSuffixes(type.Name))
		{
			if (UhtSourceGeneratorMappings.HasReadMethod(context.Reader, "Read" + suffix, type) && 
				UhtSourceGeneratorMappings.HasWriteMethod(context.Writer, "Write" + suffix, type))
			{
				return new UhtSimpleTypeMapping(suffix);
			}
		}
		return null;
	}

	private static IEnumerable<string> ConventionSuffixes(string typeName)
	{
		yield return typeName;
		if (typeName.StartsWith("Uht", StringComparison.Ordinal) && typeName.Length > 3)
		{
			yield return typeName.Substring(3);
		}
	}
}

/// <summary>
/// Emits the code required to read/write an C# object type.
/// </summary>
/// <param name="TypeName">Fully qualified type name.</param>
/// <param name="IsOptional">True if the object is nullable</param>
internal sealed record UhtObjectTypeMapping(string TypeName, bool IsOptional) : IUhtTypeMapping
{
	public void AppendInputCacheRead(StringBuilder builder, string elementName)
	{
		if (IsOptional)
		{
			builder.Append($"reader.ReadOptionalObject((reader) => new {TypeName}(reader))");
		}
		else
		{
			builder.Append($"new {TypeName}(reader)");
		}
	}

	public void AppendInputCacheWrite(StringBuilder builder, string elementName)
	{
		if (IsOptional)
		{
			builder.Append($"writer.WriteOptionalObject({elementName}, (writer) => {elementName}!.Write(writer))");
		}
		else
		{
			builder.Append($"{elementName}.Write(writer)");
		}
	}

	public static IUhtTypeMapping? Map(ITypeSymbol type, UhtSourceContext context, bool isOptional)
	{
		if (type.TypeKind is not (TypeKind.Class or TypeKind.Struct) || !IsCachedType(type, context))
		{
			return null;
		}
		return new UhtObjectTypeMapping(type.FullyQualifiedName, isOptional);
	}

	/// <summary>
	/// A type participates in the cache when it is marked, or when it already has the hand-written shape
	/// (a constructor taking the reader, plus a Write taking the writer).
	/// </summary>
	private static bool IsCachedType(ITypeSymbol type, UhtSourceContext context)
	{
		if (type.HasAttribute(UhtSourceGeneratorMappings.NonEngineTypeAttributeName))
		{
			return true;
		}
		if (type is not INamedTypeSymbol named || context.Reader == null || context.Writer == null)
		{
			return false;
		}

		bool hasReadConstructor = false;
		foreach (IMethodSymbol constructor in named.Constructors)
		{
			if (constructor.Parameters.Length == 1 && constructor.Parameters[0].Type.IsOriginalDefinitionOfType(context.Reader))
			{
				hasReadConstructor = true;
				break;
			}
		}
		return hasReadConstructor && UhtSourceGeneratorMappings.HasWriteMethod(named, UhtSourceGeneratorMappings.WriteMethodName, context.Writer);
	}
}

/// <summary>
/// Maps a member's type onto the matching <c>UhtInputCacheReader</c> / <c>UhtInputCacheWriter</c> calls.
///
/// Every mapping produces both halves at once, from the same type, which is what guarantees the read and
/// write sides stay symmetric.
/// </summary>
internal static class UhtSourceGeneratorMappings
{
	private const string AnnotationsNamespace = "EpicGames.SourceGenerators.Annotations";

	/// <summary>Metadata name of the type marker attribute. Named via nameof so it cannot drift.</summary>
	public const string NonEngineTypeAttributeName = AnnotationsNamespace + "." + nameof(UhtNonEngineTypeAttribute);

	/// <summary>Metadata name of the member marker attribute.</summary>
	public const string ElementAttributeName = AnnotationsNamespace + "." + nameof(UhtElementAttribute);

	/// <summary>Metadata name of the UhtEngineClass attribute.</summary>
	public const string EngineClassAttributeName = AnnotationsNamespace + "." + nameof(UhtEngineClassAttribute);

	/// <summary>Metadata name of the cache reader.</summary>
	public const string ReaderTypeName = "EpicGames.UHT.Utils.UhtInputCacheReader";

	/// <summary>Metadata name of the cache writer.</summary>
	public const string WriterTypeName = "EpicGames.UHT.Utils.UhtInputCacheWriter";

	/// <summary>Metadata name of the UHT type base class.</summary>
	public const string UhtTypeTypeName = "EpicGames.UHT.Types.UhtType";

	/// <summary>Metadata name of the UHT property base class.</summary>
	public const string UhtPropertyTypeName = "EpicGames.UHT.Types.UhtProperty";

	/// <summary>Optional hook invoked before the generated constructor reads any member.</summary>
	public const string ReadBeginHookName = "OnCacheReadBegin";

	/// <summary>Optional hook invoked after the generated constructor has read every member.</summary>
	public const string ReadEndHookName = "OnCacheReadEnd";

	/// <summary>Optional hook invoked before the generated Write method writes any member.</summary>
	public const string WriteBeginHookName = "OnCacheWriteBegin";

	/// <summary>Optional hook invoked after the generated Write method has written every member.</summary>
	public const string WriteEndHookName = "OnCacheWriteEnd";

	/// <summary>Optional hook invoked at the start of the clone constructor.</summary>
	public const string BeginCloneHookName = "OnCloneBegin";

	/// <summary>Optional hook invoked at the end of the clone constructor.</summary>
	public const string EndCloneHookName = "OnCloneEnd";

	/// <summary>Name of the Write method the generator implements.</summary>
	public const string WriteMethodName = "Write";

	/// <summary>Name of the Clone method the generator implements.</summary>
	public const string CloneMethodName = "Clone";

	/// <summary>
	/// Builds the read and write expressions for <paramref name="type"/>, or null when the type has no
	/// supported mapping.
	/// </summary>
	/// <param name="type">Declared type of the member, including its nullable annotation.</param>
	/// <param name="context">Resolved UHT symbols for the current compilation.</param>
	public static IUhtTypeMapping? Map(ITypeSymbol type, UhtSourceContext context)
	{
		// Nullable<T> has no optional encoding in the cache API.
		if (type is INamedTypeSymbol { OriginalDefinition.SpecialType: SpecialType.System_Nullable_T })
		{
			return null;
		}

		bool isOptional = type.NullableAnnotation == NullableAnnotation.Annotated;

		return UhtSimpleTypeMapping.Map(type, isOptional)
			?? UhtEnumTypeMapping.Map(type)
			?? UhtSequenceTypeMapping.Map(type, context, isOptional)
			?? UhtTypeTypeMapping.Map(type, context, isOptional)
			?? UhtInputCacheImplementedTypes.Map(type, context)
			?? UhtObjectTypeMapping.Map(type, context, isOptional)
			;
	}

	public static bool HasReadMethod(INamedTypeSymbol reader, string name, ITypeSymbol returnType)
	{
		foreach (IMethodSymbol method in reader.GetMembers(name).OfType<IMethodSymbol>())
		{
			if (!method.IsStatic && method.Parameters.Length == 0 && method.ReturnType.IsOriginalDefinitionOfType(returnType.OriginalDefinition))
			{
				return true;
			}
		}
		return false;
	}

	/// <summary>
	/// True when <paramref name="owner"/> (or a base) declares a void instance method of the given name
	/// taking a single <paramref name="parameterType"/>.
	/// </summary>
	public static bool HasWriteMethod(INamedTypeSymbol owner, string name, ITypeSymbol parameterType)
	{
		for (INamedTypeSymbol? current = owner; current != null && current.SpecialType != SpecialType.System_Object; current = current.BaseType)
		{
			foreach (IMethodSymbol method in current.GetMembers(name).OfType<IMethodSymbol>())
			{
				if (method is { IsStatic: false, ReturnsVoid: true, Parameters.Length: 1 }
					&& method.Parameters[0].Type.IsOriginalDefinitionOfType(parameterType.OriginalDefinition))
				{
					return true;
				}
			}
		}
		return false;
	}
}

/// <summary>
/// The UHT symbols the generator needs from the current compilation, resolved once per transform.
/// </summary>
internal sealed class UhtSourceContext(Compilation compilation)
{
	/// <summary>The <c>UhtType</c> base class, or null if the compilation does not reference UHT.</summary>
	public INamedTypeSymbol? UhtType { get; } = compilation.GetTypeByMetadataName(UhtSourceGeneratorMappings.UhtTypeTypeName);

	/// <summary>The <c>UhtProperty</c> property base class, or null if the compilation does not reference UHT.</summary>
	public INamedTypeSymbol? UhtProperty { get; } = compilation.GetTypeByMetadataName(UhtSourceGeneratorMappings.UhtPropertyTypeName);

	/// <summary>The cache reader.</summary>
	public INamedTypeSymbol? Reader { get; } = compilation.GetTypeByMetadataName(UhtSourceGeneratorMappings.ReaderTypeName);

	/// <summary>The cache writer.</summary>
	public INamedTypeSymbol? Writer { get; } = compilation.GetTypeByMetadataName(UhtSourceGeneratorMappings.WriterTypeName);

	public bool IsProperty(ITypeSymbol? symbolType) => symbolType != null && UhtProperty != null && (symbolType.IsOriginalDefinitionOfType(UhtProperty) || symbolType.DerivesFrom(UhtProperty));
}
