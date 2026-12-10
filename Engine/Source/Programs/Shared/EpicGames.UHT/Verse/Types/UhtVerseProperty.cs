// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Types.Properties;
using EpicGames.UHT.Verse.Utils;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Specifies what type of text is being formatted
/// </summary>
public enum UhtVersePropertyTextType
{
	/// <summary>
	/// Format the C++ type of the property
	/// </summary>
	CppType,

	/// <summary>
	/// Same as CppType but wrapped by TVal or TPtr depending on the property flags.
	/// </summary>
	WrappedCppType,

	/// <summary>
	/// The full declaration including UE_VERSE_FIELD, TVal, and TPtr wrapping
	/// </summary>
	MemberDecl,
}

/// <summary>
/// Precedence of the enclosing type syntax (uLang ETypeSyntaxPrecedence)
/// </summary>
[System.Diagnostics.CodeAnalysis.SuppressMessage("Design", "CA1069:Enums values should not be duplicated", Justification = "Existing uLang code has the duplicate")]
public enum UhtVerseTypeSyntaxPrecedence
{
	/// <summary>
	/// Lowest precedence
	/// </summary>
	Min = 0,

	/// <summary>
	/// a,b or a;b
	/// </summary>
	List = 0,

	/// <summary>
	/// a:=b or a:b
	/// </summary>
	Definition = 1,

	/// <summary>
	/// a&lt;=b
	/// </summary>
	Comparison = 2,

	/// <summary>
	/// a->b
	/// </summary>
	To = 3,

	/// <summary>
	/// a()
	/// </summary>
	Call = 4,
}

/// <summary>
/// Minimal representation of a property created from a Verse type.
/// </summary>
/// <remarks>
/// Construct a new root property
/// </remarks>
/// <param name="outerType">Verse type containing the type expression the property was created from</param>
public abstract class UhtVerseProperty(UhtVerseType outerType) : UhtResolvable
{
	/// <summary>
	/// Verse type containing the type expression the property was created from
	/// </summary>
	public UhtVerseType OuterType { get; } = outerType;

	/// <summary>
	/// If this is a nested verse property, this is the outer property
	/// </summary>
	public UhtVerseProperty? OuterProperty { get; set; } = null;

	/// <summary>
	/// Return the collection of child properties
	/// </summary>
	public virtual IEnumerable<UhtVerseProperty> ChildProperties => [];

	/// <summary>
	/// Formatted the given text type into the destination span
	/// </summary>
	/// <param name="textType">Type of text to format</param>
	/// <param name="destination">Destination span</param>
	/// <param name="charsWritten">Number of characters written</param>
	/// <returns>True if the text was formatted, false if the destination is too small</returns>
	public abstract bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten);

	/// <summary>
	/// True if VNI passes a parameter of the given type by const reference (FNativeInterfaceWriter::WriteCppTypeStr
	/// with the Parameter context).  Primitives, enumerations, object references, types, and functions are passed by value.
	/// </summary>
	public virtual bool IsPassedByConstReference => false;

	/// <summary>
	/// True if a type is incomplete in the C++ declaration, requiring results to be returned in an argument.
	/// This mirrors IsIncompleteType in VerseNativeInterfaceGen: structures and containers of structures.
	/// </summary>
	public virtual bool IsIncompleteType => false;

	#region Property resolution support
	/// <inheritdoc/>
	protected override void ResolveChildren(UhtResolvePhase phase)
	{
		foreach (UhtVerseProperty verseProperty in ChildProperties)
		{
			verseProperty.Resolve(phase);
		}
	}

	/// <summary>
	/// Given a UE property, perform any binding needed by the property.  For tuples,
	/// this will create the tuple UE structure and update the ScriptStruct pointer in the property.
	/// </summary>
	/// <param name="destination"></param>
	public virtual void BindToUEProperty(UhtProperty destination)
	{
		return;
	}
	#endregion

	/// <summary>
	/// Append the cpp type that VNI generates for the property
	/// </summary>
	/// <param name="builder">Destination builder</param>
	/// <returns>Destination builder</returns>
	public StringBuilder AppendCppType(StringBuilder builder)
	{
		return builder.Append($"{this.CppType}");
	}

	/// <summary>
	/// Append the Verse code for the canonical form of the type (SemanticTypeUtils::Canonicalize followed by
	/// AsCodeRecursive), which is what the compiler uses to generate FName strings for types.  Like Canonicalize, type
	/// aliases are resolved, type variables are replaced by their upper bound, comparable is replaced by any, and the
	/// arguments of parametric classes are dropped.
	/// </summary>
	/// <param name="builder">Destination builder</param>
	/// <param name="outerPrecedence">Precedence of the enclosing syntax</param>
	/// <param name="qualified">If true, nominal types are qualified with their path (ETypeStringFlag::Qualified)</param>
	/// <returns>Builder</returns>
	public abstract StringBuilder AppendVerseTypeCode(StringBuilder builder, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified);

	/// <summary>
	/// Test to see if the given UHT property is the property UHT creates for the C++ type that VNI generates
	/// for this Verse property.
	/// </summary>
	/// <param name="property">UHT property being tested</param>
	/// <returns>True if the property is the expected type.  The default implementation returns false for Verse
	/// properties without a UHT equivalent.</returns>
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Naming", "CA1716:Identifiers should not match keywords", Justification = "property is the term used by UHT")]
	public virtual bool IsExpectedProperty(UhtProperty property)
	{
		if (OuterProperty == null)
		{
			UhtPropertyExportFlags verseExportFlags = this.GetPropertyExportFlags();
			UhtPropertyExportFlags exportFlags = property.PropertyExportFlags & (UhtPropertyExportFlags.TPtr | UhtPropertyExportFlags.TVal | UhtPropertyExportFlags.IsWrappedInRestValue);
			if (verseExportFlags != exportFlags)
			{
				return false;
			}
		}
		return IsExpectedPropertyInternal(property);
	}

	/// <summary>
	/// Test to see if the given UHT property is the property UHT creates for the C++ type that VNI generates
	/// for this Verse property.
	/// </summary>
	/// <param name="property">UHT property being tested</param>
	/// <returns>True if the property is the expected type.  The default implementation returns false for Verse
	/// properties without a UHT equivalent.</returns>
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Naming", "CA1716:Identifiers should not match keywords", Justification = "property is the term used by UHT")]
	protected abstract bool IsExpectedPropertyInternal(UhtProperty property);

	/// <summary>
	/// Create the UHT property for the C++ type that VNI generates for this Verse property.  The property is not
	/// added to the outer.  Like the header parser, the type tokens of the property are gathered from the C++ type of
	/// the declaration, including any TVal or TPtr wrapper (i.e. TVal&lt;verse::string&gt; for
	/// UE_VERSE_FIELD((TVal&lt;verse::string&gt;), __VerseOnly_X, ({}))).
	/// </summary>
	/// <param name="outer">Class, structure, or function that will contain the property</param>
	/// <param name="sourceName">Source name of the property</param>
	/// <returns>The new property or null for Verse properties without a UHT equivalent or when a referenced Verse type
	/// isn't bound to a UE type.</returns>
	public UhtProperty? CreateProperty(UhtType outer, string sourceName)
	{
		UhtProperty? property = CreateProperty(outer, sourceName, CreateTypeTokens(outer));

		// Like the header parser (UhtPropertyParser), set the Verse mangled engine name.  The engine name of the outer must
		// already be set.
		property?.OnOwnersVerseEngineNameChanged();
		return property;
	}

	/// <summary>
	/// Create the UHT property for the C++ type that VNI generates for this Verse property.  The property is not
	/// added to the outer.
	/// </summary>
	/// <param name="outer">Class, structure, or function that will contain the property</param>
	/// <param name="sourceName">Source name of the property</param>
	/// <param name="typeTokens">Type tokens where the declaration segment is the C++ type of this property</param>
	/// <returns>The new property.  The default implementation returns null for Verse properties without a UHT
	/// equivalent or when a referenced Verse type isn't bound to a UE type.</returns>
	protected internal abstract UhtProperty? CreateProperty(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens);

	/// <summary>
	/// Gather the type tokens for the C++ type of the declaration of this property the way the header parser does
	/// (UhtTypeTokens.Gather).  Like UhtPropertyResolveArgs.ParseWrappedType, a TVal or TPtr wrapper doesn't create a
	/// property, so the declaration segment is the wrapped type while the full declaration segment includes the wrapper.
	/// </summary>
	/// <param name="messageSite">Message site for errors</param>
	/// <returns>Type tokens of the declaration</returns>
	private UhtTypeTokensRef CreateTypeTokens(IUhtMessageSite messageSite)
	{
		UhtTypeTokensRef typeTokens = GatherTypeTokens(messageSite, $"{this.WrappedCppType}");
		return this.GetPropertyExportFlags().HasAnyFlags(UhtPropertyExportFlags.TVal | UhtPropertyExportFlags.TPtr) ? GetWrappedType(typeTokens) : typeTokens;
	}

	/// <summary>
	/// Gather the type tokens of a C++ type the way the header parser does (UhtTypeTokens.Gather)
	/// </summary>
	/// <param name="messageSite">Message site for errors</param>
	/// <param name="cppType">C++ type of the declaration</param>
	/// <returns>Type tokens where the declaration is the whole type</returns>
	internal static UhtTypeTokensRef GatherTypeTokens(IUhtMessageSite messageSite, string cppType)
	{
		// The terminator ends the type the same way the property name or ';' does in a header
		UhtTokenBufferReader tokenReader = new(messageSite, $"{cppType};".AsMemory());
		return new(UhtTypeTokens.Gather(tokenReader), 0);
	}

	/// <summary>
	/// Create the UHT property for a parameter or the return value of the C++ function VNI generates (see
	/// UhtVerseFunction.GetCppDeclaration).  Like the header parser, the property is a parameter (CPF_Parm), the return
	/// value is also an output (CPF_OutParm | CPF_ReturnParm), and parameters passed by const reference are const reference
	/// parameters (CPF_ConstParm | CPF_OutParm | CPF_ReferenceParm).  The property is not added to the function.
	/// </summary>
	/// <param name="function">Function that will contain the property</param>
	/// <param name="sourceName">Source name of the property</param>
	/// <param name="category">Parameter or return value</param>
	/// <param name="wrapper">Optional template wrapping the type that doesn't create a property, i.e. TVerseCall for the
	/// result of a coroutine</param>
	/// <param name="isReference">If true, the parameter is passed by non-const reference, i.e. the trailing result
	/// argument of a function returning EVerseNativeCallResult</param>
	/// <returns>The new property or null when a referenced Verse type isn't bound to a UE type</returns>
	public UhtProperty? CreateFunctionProperty(UhtFunction function, string sourceName, UhtPropertyCategory category, string? wrapper = null, bool isReference = false)
	{
		bool isConstReference = category != UhtPropertyCategory.Return && !isReference && wrapper == null && IsPassedByConstReference;
		string cppType = wrapper != null ? $"{wrapper}<{this.CppType}>" : $"{this.CppType}";
		string referenceSuffix = isConstReference ? " const&" : isReference ? "&" : String.Empty;
		UhtTypeTokensRef typeTokens = GatherTypeTokens(function, $"{cppType}{referenceSuffix}");
		if (wrapper != null)
		{
			typeTokens = GetWrappedType(typeTokens);
		}

		UhtProperty? property = CreateProperty(function, sourceName, typeTokens);
		if (property == null)
		{
			return null;
		}

		property.PropertyCategory = category;
		property.PropertyFlags &= ~EPropertyFlags.NativeAccessSpecifierPublic;
		property.PropertyFlags |= EPropertyFlags.Parm;

		// The member initializer created by CreatePropertySettings doesn't apply to parameters.  Like the header parser, a
		// parameter only has default value tokens when the declaration has an initializer (VNI doesn't write any).  Verse
		// default arguments are marked with UhtPropertyExportFlags.VerseDefaultValue (UPARAM(Verse = (hasdefault))).
		property.DefaultValueTokens = null;
		if (category == UhtPropertyCategory.Return)
		{
			property.PropertyFlags |= EPropertyFlags.OutParm | EPropertyFlags.ReturnParm;
		}
		else if (isConstReference)
		{
			property.PropertyFlags |= EPropertyFlags.ConstParm | EPropertyFlags.OutParm | EPropertyFlags.ReferenceParm;
			property.RefQualifier = UhtPropertyRefQualifier.ConstRef;
			property.MetaData.Add(UhtNames.NativeConst, "");
		}
		else if (isReference)
		{
			property.PropertyFlags |= EPropertyFlags.OutParm;
			property.RefQualifier = UhtPropertyRefQualifier.NonConstRef;
		}

		// Like the header parser (UhtPropertyParser), the engine name starts as the source name and is then replaced by the
		// Verse mangled engine name.  CreatePropertySettings has already mangled the name, so restore the source name first
		// since return values aren't mangled.  This must follow setting the flags.
		property.EngineName = sourceName;
		property.OnOwnersVerseEngineNameChanged();
		return property;
	}

	/// <summary>
	/// Return the type tokens of a template argument of the declaration (i.e. V in TArray&lt;V&gt;).  Like
	/// UhtPropertyResolveArgs.ParseTemplateParam, the argument is the declaration of the property created for it.
	/// </summary>
	/// <param name="typeTokens">Type tokens of the template</param>
	/// <param name="argumentIndex">Index of the template argument</param>
	/// <returns>Type tokens of the argument</returns>
	protected static UhtTypeTokensRef GetTemplateArgument(UhtTypeTokensRef typeTokens, int argumentIndex)
	{
		return new(typeTokens, GetTemplateArgumentSegmentIndex(typeTokens, argumentIndex));
	}

	/// <summary>
	/// Return the type tokens of the type wrapped by the declaration (i.e. C in TNonNullPtr&lt;C&gt;).  Like
	/// UhtPropertyResolveArgs.ParseWrappedType, the wrapper doesn't create a property, so the wrapped type becomes the
	/// declaration while the full declaration still includes the wrapper.
	/// </summary>
	/// <param name="typeTokens">Type tokens of the wrapper</param>
	/// <returns>Type tokens of the wrapped type</returns>
	protected static UhtTypeTokensRef GetWrappedType(UhtTypeTokensRef typeTokens)
	{
		return new(typeTokens, GetTemplateArgumentSegmentIndex(typeTokens, 0), typeTokens.FullDeclarationSegmentIndex);
	}

	/// <summary>
	/// Find the segment of a template argument of the declaration.  UhtTypeTokens.Gather adds the segments in the order the
	/// arguments appear, with the segments of an argument's own template arguments immediately following the argument.
	/// </summary>
	/// <param name="typeTokens">Type tokens of the template</param>
	/// <param name="argumentIndex">Index of the template argument</param>
	/// <returns>Index of the argument's segment</returns>
	/// <exception cref="UhtIceException">Thrown if the declaration doesn't have the argument</exception>
	private static int GetTemplateArgumentSegmentIndex(UhtTypeTokensRef typeTokens, int argumentIndex)
	{
		ReadOnlySpan<UhtTypeSegment> segments = typeTokens.Segments.Span;
		int templateEnd = segments[typeTokens.DeclarationSegmentIndex].End;
		int index = typeTokens.DeclarationSegmentIndex + 1;
		for (int argument = 0; index < segments.Length && segments[index].Start < templateEnd; ++argument)
		{
			if (argument == argumentIndex)
			{
				return index;
			}

			// Skip the segments of the argument's own template arguments
			int argumentEnd = segments[index].End;
			for (++index; index < segments.Length && segments[index].Start < argumentEnd; ++index)
			{
			}
		}
		throw new UhtIceException($"The type \"{typeTokens}\" doesn't have template argument {argumentIndex}");
	}

	/// <summary>
	/// Create the settings for a new public member property
	/// </summary>
	/// <param name="outer">Class, structure, or function that will contain the property</param>
	/// <param name="sourceName">Source name of the property</param>
	/// <param name="typeTokens">Type tokens where the declaration segment is the C++ type of the property</param>
	/// <param name="defaultValue">Default value</param>
	/// <returns>Property settings</returns>
	protected UhtPropertySettings CreatePropertySettings(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens, IEnumerable<string>? defaultValue)
	{

		// Strip the "__VerseOnly_" prefix off the name
		string strippedSourceName = sourceName.StartsWith(UhtNames.VerseNotNativePrefix, StringComparison.Ordinal) ?
			sourceName[(UhtNames.VerseNotNativePrefix.Length)..] : sourceName;
		(bool WasMangled, string Result) mangledName = VerseNameMangling.MangleCasedName(outer, strippedSourceName);

		UhtPropertySettings settings = new();
		settings.Reset(outer, outer.LineNumber, UhtPropertyCategory.Member, EPropertyFlags.None);
		settings.SourceName = sourceName;
		settings.EngineName = mangledName.Result;

		if (outer is UhtClass || outer is UhtScriptStruct)
		{
			if (mangledName.WasMangled && !settings.MetaData.ContainsKey(UhtNames.DisplayName))
			{
				settings.MetaData.Add(UhtNames.DisplayName, strippedSourceName);
			}
		}

		defaultValue ??= ["{", "}"];
		settings.DefaultValueTokens = [];
		foreach (string value in defaultValue)
		{
			if (value.Length == 0)
			{
				continue;
			}
			char c = value[0];
			UhtToken token = new(UhtFCString.IsAlpha(c) || c == '_' ? UhtTokenType.Identifier : UhtTokenType.Symbol);
			token.Value = value;
			settings.DefaultValueTokens.Add(token);
		}

		settings.TypeTokens = typeTokens;
		settings.PropertyFlags |= EPropertyFlags.NativeAccessSpecifierPublic;
		settings.PropertyExportFlags = this.GetPropertyExportFlags();
		if (settings.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.IsWrappedInRestValue))
		{
			settings.MacroType = UhtPropertyMacroType.VerseField;
			settings.PropertyFlags |= EPropertyFlags.VerseOnly;
		}
		return settings;
	}

	/// <inheritdoc/>
	public override string ToString()
	{
		return AppendCppType(new StringBuilder()).ToString();
	}
}

static class UhtVersePropertyExtensions
{
	extension(UhtVerseProperty property)
	{
		public UhtPropertyExportFlags GetPropertyExportFlags()
		{
			return property.OuterType is UhtVerseData verseData ? verseData.GetPropertyExportFlags(property) : UhtPropertyExportFlags.None;
		}

		/// <summary>
		/// True if the data uses a native representation.  This mirrors CDataDefinition::IsNativeRepresentation in the
		/// uLang compiler.  The data uses a native representation if any of the following are true:
		/// <list type="bullet">
		/// <item><description>The data is &lt;native&gt;</description></item>
		/// <item><description>The data is &lt;predicts&gt; and the type isn't a class</description></item>
		/// <item><description>The data has the @replicated attribute</description></item>
		/// <item><description>The data is contained in a class with the @replicatable attribute</description></item>
		/// </list>
		/// Testing the type requires the Verse symbol table, so this can only be used after the symbol table has been populated.
		/// </summary>
		public bool IsNativeRepresentation => property.OuterType is UhtVerseData verseData && verseData.IsNativeRepresentation(property);

		/// <summary>
		/// Return the brace initializer required for C++ types that are not default constructible.  This mirrors
		/// FNativeInterfaceWriter::WriteBraceInitializerStr in VerseNativeInterfaceGen.  The "var" pointer handled by
		/// VNI is not part of a Verse property, so the initializer is always that of the value type.
		/// </summary>
		/// <returns>The brace initializer or null if the type doesn't require one</returns>
		public string? GetDefaultMemberPropertyInitializer()
		{
			return property switch
			{
				UhtVerseVerseFunctionProperty => "{EDefaultConstructVerseFunction::UnsafeDoNotUse}",
				UhtVerseObjectProperty => "{EDefaultConstructNonNullPtr::UnsafeDoNotUse}", // Classes and interfaces, but not structs
				UhtVerseVerseClassProperty => "{EDefaultConstructNativeType::UnsafeDoNotUse}",
				UhtVerseVerseValueProperty => "{FVerseValue::EConstruct::UninitializedValue}", // any and comparable map to FVerseValue, which is not default constructible
				_ => null,
			};
		}

		/// <summary>
		/// Generate the FName string for the type using qualified type names (GenerateQualifiedFNameStringFromType)
		/// </summary>
		/// <returns>Mangled and length limited name</returns>
		public string GenerateQualifiedFNameString() => property.GenerateFNameString(true);

		/// <summary>
		/// Generate the FName string for the type using unqualified type names (GenerateValidFNameStringFromType)
		/// </summary>
		/// <returns>Mangled and length limited name</returns>
		public string GenerateValidFNameString() => property.GenerateFNameString(false);

		/// <summary>
		/// Generate the FName string for the type
		/// </summary>
		/// <param name="qualified">If true, nominal types are qualified with their path</param>
		/// <returns>Mangled and length limited name</returns>
		public string GenerateFNameString(bool qualified)
		{
			using BorrowStringBuilder borrowCode = new(StringBuilderCache.Small);
			StringBuilder code = borrowCode.StringBuilder;
			code.AppendVerseTypeCode(property, UhtVerseTypeSyntaxPrecedence.Min, qualified);
			return code.ToString().EncodeVerseName().MakeValidFNameString();
		}

		/// <summary>
		/// Return the Verse code for the canonical form of the type (SemanticTypeUtils::Canonicalize followed by AsCode)
		/// </summary>
		/// <param name="qualified">If true, nominal types are qualified with their path</param>
		/// <returns>Verse code</returns>
		public string GetVerseTypeCode(bool qualified)
		{
			using BorrowStringBuilder borrowBuilder = new(StringBuilderCache.Small);
			return borrowBuilder.StringBuilder.AppendVerseTypeCode(property, UhtVerseTypeSyntaxPrecedence.Min, qualified).ToString();
		}
	}

	extension(StringBuilder builder)
	{
		/// <summary>
		/// Append the Verse code for the type (AsCodeRecursive)
		/// </summary>
		/// <param name="property">Property being appended</param>
		/// <param name="outerPrecedence">Precedence of the enclosing syntax</param>
		/// <param name="qualified">If true, nominal types are qualified with their path (ETypeStringFlag::Qualified)</param>
		/// <returns>Builder</returns>
		public StringBuilder AppendVerseTypeCode(UhtVerseProperty property, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified)
		{
			return property.AppendVerseTypeCode(builder, outerPrecedence, qualified);
		}

		/// <summary>
		/// Append a comma separated list of types (CTupleType::AsParamsCode)
		/// </summary>
		/// <param name="properties">Properties to append</param>
		/// <param name="withColon">If true, each type is prefixed with a colon</param>
		/// <param name="precedence">Precedence of each element</param>
		/// <param name="qualified">If true, nominal types are qualified with their path</param>
		/// <returns>Builder</returns>
		public StringBuilder AppendVerseTypeCodeList(IEnumerable<UhtVerseProperty> properties, bool withColon, UhtVerseTypeSyntaxPrecedence precedence, bool qualified)
		{
			UhtFirstCheck firstCheck = new();
			foreach (UhtVerseProperty property in properties)
			{
				if (firstCheck.CheckNotFirst())
				{
					builder.Append(',');
				}
				if (withColon)
				{
					builder.Append(':');
				}
				builder.AppendVerseTypeCode(property, precedence, qualified);
			}
			return builder;
		}

		/// <summary>
		/// Append the return type of a function where null represents void
		/// </summary>
		/// <param name="property">Return property</param>
		/// <param name="outerPrecedence">Precedence of the enclosing syntax</param>
		/// <param name="qualified">If true, nominal types are qualified with their path</param>
		/// <returns>Builder</returns>
		public StringBuilder AppendVerseReturnType(UhtVerseProperty? property, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified)
		{
			return property != null ? builder.AppendVerseTypeCode(property, outerPrecedence, qualified) : builder.Append("void");
		}
	}
}
