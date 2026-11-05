// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.Linq;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Types.Properties;
using EpicGames.UHT.Verse.Utils;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Options controlling the decorated name of a function.  Mirrors EFunctionStringFlag in the uLang compiler.
/// </summary>
[Flags]
[EpicFlags]
[SuppressMessage("Design", "CA1008:Enums should have zero value", Justification = "uLang uses simple as a default")]
public enum UhtVerseFunctionStringFlags
{
	/// <summary>
	/// function(Type1,Type2)
	/// </summary>
	Simple = 0,

	/// <summary>
	/// Prepends the scope (/MyModule:) (unless async) and then the name of the function
	/// </summary>
	Qualified = 1 << 1,

	/// <summary>
	/// Perform similar qualification of parameters
	/// </summary>
	QualifiedParams = 1 << 2,

	/// <summary>
	/// Version 1 of the qualified name
	/// </summary>
	QualifiedVersion1 = Qualified,

	/// <summary>
	/// Version 2 of the qualified name
	/// </summary>
	QualifiedVersion2 = Qualified | QualifiedParams,
}

/// <summary>
/// Verse function definition or declaration
/// </summary>
/// <remarks>
/// Construct a new function
/// </remarks>
/// <param name="outer">Containing type</param>
/// <param name="name">Name of the function</param>
/// <param name="lineNumber">Line number</param>
public sealed class UhtVerseFunction(UhtVerseType outer, string name, int lineNumber) : UhtVerseType(outer, name, lineNumber)
{

	/// <summary>
	/// Parameters of the function
	/// </summary>
	public List<UhtVerseParameter> Parameters { get; } = [];

	/// <summary>
	/// For extension methods ((Self:type).Name()), the receiver parameter
	/// </summary>
	public UhtVerseParameter? Receiver { get; set; } = null;

	/// <summary>
	/// Effect specifiers following the parameter list
	/// </summary>
	public List<UhtVerseSpecifier> EffectSpecifiers { get; } = [];

	/// <summary>
	/// Effects set by the effect specifiers
	/// </summary>
	public UhtVerseEffects Effects { get; set; } = UhtVerseEffects.None;

	/// <summary>
	/// Return type, if specified
	/// </summary>
	public UhtVerseExpression? ReturnType { get; set; } = null;

	/// <summary>
	/// Body of the function.  Null for declarations without a body.
	/// </summary>
	public UhtVerseExpression? Body { get; set; } = null;

	/// <summary>
	/// The definition operator ("=" or ":=") used before the body
	/// </summary>
	public string? DefineOperator { get; set; } = null;

	/// <summary>
	/// True if the function is an extension method, (Receiver:t).Name(...)
	/// </summary>
	public bool IsExtensionMethod => Receiver != null;

	/// <summary>
	/// The name of the function used by the compiler.  Extension methods are named operator'.Name'
	/// (CIntrinsicSymbols::MakeExtensionFieldOpName).
	/// </summary>
	public string OpName => IsExtensionMethod ? $"operator'.{Name}'" : Name;

	/// <summary>
	/// True if the function is an operator overload (operator'+', prefix'-') or an extension method, which the compiler
	/// names operator'.Name' (CIntrinsicSymbols::IsOperatorOpName and IsPrefixOpName)
	/// </summary>
	public bool IsOperator => IsExtensionMethod ||
		Name.StartsWith("operator'", System.StringComparison.Ordinal) ||
		Name.StartsWith("prefix'", System.StringComparison.Ordinal);

	/// <summary>
	/// The name of the C++ function.  Like VNI (FDefinitionInfoCache::GetInfo), the names of operators and extension methods
	/// can't be used in C++ and are encoded, i.e. operator'.IsOfType' is operator_U_2eIsOfType_U.
	/// </summary>
	public string CppFunctionName => IsOperator ? new StringBuilder().AppendEncodedVerseName(OpName).ToString() : Name;

	/// <summary>
	/// The parameters of the function including the receiver of an extension method, which is the first parameter
	/// </summary>
	public IReadOnlyList<UhtVerseParameter> AllParameters => Receiver != null ? [Receiver, .. Parameters] : Parameters;

	/// <inheritdoc/>
	public override UhtVerseTypeKind TypeKind => UhtVerseTypeKind.Function;

	/// <summary>
	/// Return the overridden function
	/// </summary>
	public UhtVerseFunction OverriddenFunction => OverriddenDefinition as UhtVerseFunction ?? this;

	/// <summary>
	/// Return the base overridden function
	/// </summary>
	public UhtVerseFunction BaseOverriddenFunction => BaseOverriddenDefinition as UhtVerseFunction ?? this;

	/// <inheritdoc/>
	protected override void ResolveSelf(UhtResolvePhase phase)
	{
		base.ResolveSelf(phase);
		switch (phase)
		{
			case UhtResolvePhase.Bases:
				ResolveOverride();
				break;

			case UhtResolvePhase.Properties:
				break;

			case UhtResolvePhase.Final:
				break;
		}
		return;
	}

	/// <summary>
	/// Check to see if this function overrides a base function</summary>
	/// <remarks>
	/// This mirrors LinkFunctionOverride in the uLang compiler:
	/// <list type="bullet">
	/// <item><description>A function qualified with its own class, (this_class:)F, is explicitly new and doesn't override anything.</description></item>
	/// <item><description>Functions in interfaces don't override.</description></item>
	/// <item><description>A function qualified with a base, (base:)F, only overrides functions originally defined in that base.</description></item>
	/// <item><description>The compiler selects between inherited overloads by testing if the signature is a subtype.  Without
	/// types, the overloads are selected by the number of parameters and then by the text of the parameter types.</description></item>
	/// </list>
	/// </remarks>
	private void ResolveOverride()
	{
		if (Outer is not UhtVerseClass outerClass || outerClass.ClassKind == UhtVerseClassKind.Interface)
		{
			return;
		}

		// Resolve the qualifier.  The qualifier is resolved from within the class.
		UhtVerseClass? qualifierClass = null;
		if (Qualifier != null)
		{
			const UhtVerseFindOptions FindOptions = UhtVerseFindOptions.Class | UhtVerseFindOptions.Struct | UhtVerseFindOptions.Interface;
			qualifierClass = (UhtVerseClass?)Session.VerseSymbolTable.FindType(this, FindOptions, Qualifier, this);
			if (qualifierClass == outerClass)
			{
				return;
			}
		}

		List<UhtVerseFunction> candidates = outerClass.FindInheritedMembers<UhtVerseFunction>(NameIndex);
		if (qualifierClass != null)
		{
			candidates.RemoveAll(x => x.BaseOverriddenDefinition.Outer != qualifierClass);
		}

		// Select between overloads.
		if (candidates.Count > 1)
		{
			candidates.RemoveAll(x => Parameters.Count != x.Parameters.Count);
		}
		if (candidates.Count > 1)
		{
			candidates.RemoveAll(x => !HasSameParameterTypes(x));
		}
		OverriddenDefinition = candidates.Count == 1 ? candidates[0] : null;
	}

	/// <summary>
	/// Test to see if a UHT function declaration matches this Verse function.  The UHT function is expected to match the
	/// declaration VNI generates (FNativeInterfaceWriter::WriteFunctionReturn and WriteFunctionDeclNameAndArgs):
	/// <list type="bullet">
	/// <item><description>&lt;suspends&gt; functions return FVerseResult and take TVerseCall&lt;R&gt; as the first argument.  UHT
	/// marks these functions as VerseSuspends and converts the TVerseCall argument into the return value.</description></item>
	/// <item><description>The result of &lt;decides&gt; functions is an option (TOptional&lt;R&gt;).</description></item>
	/// <item><description>Results that are incomplete types (i.e. structures) are returned in a trailing reference argument
	/// and the function returns EVerseNativeCallResult.</description></item>
	/// </list>
	/// </summary>
	/// <param name="function">UHT function being tested</param>
	/// <param name="returnProperty">Return type of this Verse function, or null if the function returns void</param>
	/// <param name="parameters">Parameters of this Verse function</param>
	/// <param name="mismatchReason">If the declarations don't match, the reason why</param>
	/// <returns>True if the declarations match</returns>
	public bool IsMatchingFunction(UhtFunction function, UhtVerseProperty? returnProperty, IReadOnlyList<UhtVerseProperty> parameters, [NotNullWhen(false)] out string? mismatchReason)
	{
		// Coroutines
		bool isSuspends = Effects.HasAnyFlags(UhtVerseEffects.Suspends);
		if (isSuspends != function.FunctionExportFlags.HasAnyFlags(UhtFunctionExportFlags.VerseSuspends))
		{
			mismatchReason = isSuspends ?
				"the Verse function is <suspends> but the C++ function isn't a coroutine (FVerseResult or TVerseTask<>)" :
				"the C++ function is a coroutine (FVerseResult or TVerseTask<>) but the Verse function isn't <suspends>";
			return false;
		}

		// Incomplete results are returned in the last argument
		ReadOnlySpan<UhtProperty> functionParameters = function.ParameterProperties.Span;
		UhtProperty? functionReturn = function.ReturnProperty;
		if (!isSuspends && function.Session.IsIncompleteReturn(functionReturn))
		{
			if (functionParameters.IsEmpty)
			{
				mismatchReason = "the C++ function returns EVerseNativeCallResult but doesn't have an argument for the result";
				return false;
			}
			functionReturn = functionParameters[^1];
			functionParameters = functionParameters[..^1];
		}

		// Parameters
		if (functionParameters.Length != parameters.Count)
		{
			mismatchReason = $"the Verse function has {parameters.Count} parameter(s) but the C++ function has {functionParameters.Length}";
			return false;
		}
		for (int index = 0; index < parameters.Count; index++)
		{
			if (!parameters[index].IsExpectedProperty(functionParameters[index]))
			{
				mismatchReason = $"parameter {index + 1} ('{functionParameters[index].SourceName}') of the C++ function doesn't match the Verse type {parameters[index]}";
				return false;
			}
		}

		// Return value, which is an option for failable functions
		bool isDecides = Effects.HasAnyFlags(UhtVerseEffects.Decides);
		if (returnProperty == null && !isDecides)
		{
			if (functionReturn != null)
			{
				mismatchReason = "the Verse function returns void but the C++ function returns a value";
				return false;
			}
		}
		else
		{
			// A failable void function returns an option of a unit type (?void), which VNI generates as TOptional<EVerseTrue>
			UhtVerseProperty expectedReturn = returnProperty == null ?
				new UhtVerseOptionalProperty(this, new UhtVerseBuiltInEnumProperty(this, true)) :
				isDecides ? new UhtVerseOptionalProperty(returnProperty.OuterType, returnProperty) : returnProperty;
			if (functionReturn == null || !expectedReturn.IsExpectedProperty(functionReturn))
			{
				mismatchReason = functionReturn == null ?
					$"the Verse function returns {expectedReturn} but the C++ function returns void" :
					$"the C++ function's return value doesn't match the Verse type {expectedReturn}";
				return false;
			}
		}

		mismatchReason = null;
		return true;
	}

	/// <summary>
	/// Convert the return type and parameters of a Verse function to Verse properties
	/// </summary>
	/// <param name="verseSymbolTable">Verse symbol table</param>
	/// <param name="returnProperty">Return property or null if the function returns void</param>
	/// <param name="parameterProperties">Parameter properties</param>
	/// <returns>True if all the types could be converted.  Errors have been logged if not.</returns>
	public bool TryCreateFunctionProperties(IUhtReadOnlyVerseSymbolTable verseSymbolTable, 
		out UhtVerseProperty? returnProperty, out List<UhtVerseProperty> parameterProperties)
	{
		parameterProperties = [];

		// Convert the return property
		returnProperty = null;
		if (ReturnType != null && !ReturnType.Value.Text.Equals("void", StringComparison.Ordinal))
		{
			returnProperty = this.CreateProperty(verseSymbolTable, ReturnType.Value);
			if (returnProperty == null)
			{
				return false;
			}
		}

		// Create the parameter properties.  The receiver of an extension method is the first parameter.
		foreach (UhtVerseParameter parameter in AllParameters)
		{
			UhtVerseProperty? property = this.CreateProperty(verseSymbolTable, parameter);
			if (property == null)
			{
				return false;
			}
			parameterProperties.Add(property);
		}
		return true;
	}

	/// <summary>
	/// Return the decorated name of the function, i.e. (/Verse.org/Verse/result:)GetSuccess or F(int,float).  This mirrors
	/// CFunction::GetDecoratedName in the uLang compiler:
	/// <list type="bullet">
	/// <item><description>The name is the name of the base overridden function, so overrides share a name with the function they override.</description></item>
	/// <item><description>If qualified, the name is prefixed with the scope of the base overridden function unless the function is &lt;suspends&gt;.</description></item>
	/// <item><description>The parameter types are appended if the function has any parameters.</description></item>
	/// </list>
	/// Since UHT doesn't have semantic types, the parameter types are generated from the source text of the base overridden
	/// function's parameters with the white space removed the way the compiler prints types.  When qualifying the parameters,
	/// names that resolve to Verse types are qualified with their scope.  Like the compiler, type variables (explicit type
	/// parameters and names declared by where clauses) are never qualified.  Coercions are not modeled, so the additional
	/// decoration the compiler adds to coerced overrides is never generated.
	/// </summary>
	/// <param name="flags">Options controlling the name</param>
	/// <returns>The decorated name</returns>
	public string GetDecoratedName(UhtVerseFunctionStringFlags flags = UhtVerseFunctionStringFlags.QualifiedVersion2)
	{
		using BorrowStringBuilder borrowStringBuilder = new(StringBuilderCache.Small);
		StringBuilder builder = borrowStringBuilder.StringBuilder;

		UhtVerseFunction baseFunction = BaseOverriddenFunction;

		// The full qualifier is omitted for async functions since it is included in the name of structures and gets overly verbose
		bool isAsync = Effects.HasAnyFlags(UhtVerseEffects.Suspends);
		if (flags.HasAnyFlags(UhtVerseFunctionStringFlags.Qualified) && !isAsync)
		{
			builder.Append("(/");
			if (baseFunction.Outer != null)
			{
				builder.Append(baseFunction.Outer.GetPath(UhtVersePathSettings.WithAllModulesAndSlashes));
			}
			builder.Append(":)");
		}

		builder.Append(baseFunction.OpName);
		AppendDecoratedParameters(builder, flags);
		return builder.ToString();
	}

	/// <summary>
	/// Append the parameter list callback of the decorated name to the string builder
	/// </summary>
	/// <param name="builder">Destination builder</param>
	/// <param name="flags">Formatting flags</param>
	/// <returns>Destination builder</returns>
	public StringBuilder AppendDecoratedParameters(StringBuilder builder, UhtVerseFunctionStringFlags flags = UhtVerseFunctionStringFlags.QualifiedVersion2)
	{
		UhtVerseFunction baseFunction = BaseOverriddenFunction;

		// The receiver of an extension method is the first parameter, i.e. operator'.IsOfType'(:t,:query_type where t,query_type)
		IReadOnlyList<UhtVerseParameter> decoratedParameters = baseFunction.AllParameters;

		// Only decorate the name with the parameters if it has any
		if (decoratedParameters.Count > 0)
		{
			bool qualifyParams = flags.HasAnyFlags(UhtVerseFunctionStringFlags.QualifiedParams);

			// Like CTupleType::AsParamsCode with WithColon set, each parameter is printed as ":type".  An explicit type
			// parameter (i.e. base_type:type) has the type variable as its type.  Type variables declared by where clauses
			// in a parameter (i.e. Result:t where t:type) are removed from the parameter and listed after the parameters.
			List<string> typeVariables = [];
			List<string> parameterTypes = [];
			int unnamedParameterIndex = 0;
			foreach (UhtVerseParameter parameter in decoratedParameters)
			{
				// Like the compiler (GenerateUnnamedParamName), unnamed parameters are named __dupe___unnamed_parameter_N where
				// N counts the unnamed parameters in declaration order.  The name is only visible for explicit type parameters.
				string parameterName = parameter.Name ?? $"__dupe___unnamed_parameter_{unnamedParameterIndex++}";

				string typeText = parameter.Type?.Text.ToString() ?? String.Empty;
				UhtVerseTypeParts typeParts = new(typeText);
				if (typeParts.Type.Span.IsVerseTypeType())
				{
					typeVariables.AddUnique(parameterName, StringComparer.Ordinal);
					parameterTypes.Add(parameterName);
				}
				else
				{
					parameterTypes.Add(typeParts.Type.ToString());
				}
				if (typeParts.TypeVariables != null)
				{
					foreach (UhtVerseWhereTypeVariable whereTypeVariable in typeParts.TypeVariables)
					{
						typeVariables.AddUnique(whereTypeVariable.Name.ToString(), StringComparer.Ordinal);
					}
				}
			}

			// Type variables are never qualified (CTypeVariable::AsCodeRecursive ignores the string flags).  The names are
			// still tracked so references to them aren't resolved and qualified as types.
			Dictionary<string, string> typeVariableNames = new(StringComparer.Ordinal);
			foreach (string typeVariable in typeVariables)
			{
				typeVariableNames[typeVariable] = typeVariable;
			}

			builder.Append('(');
			for (int index = 0; index < parameterTypes.Count; index++)
			{
				builder.Append(index > 0 ? ",:" : ":");
				AppendTypeCode(builder, CanonicalizeTypeText(parameterTypes[index], ListPrecedence), qualifyParams ? baseFunction : null, typeVariableNames);
			}

			// Like CFunctionType::BuildTypeVariableCode, the type variables are listed by name
			string separator = " where ";
			foreach (string typeVariable in typeVariables)
			{
				builder.Append(separator).Append(typeVariableNames[typeVariable]);
				separator = ",";
			}
			builder.Append(')');
		}
		return builder;
	}

	/// <summary>
	/// Find a keyword that isn't nested in brackets or callback of another identifier
	/// </summary>
	// Type syntax precedences matching ETypeSyntaxPrecedence in the uLang compiler
	private const int ListPrecedence = 0;
	private const int DefinitionPrecedence = 1;
	private const int ToPrecedence = 3;

	/// <summary>
	/// Rewrite the function types in the source text of a type into the form printed by the compiler
	/// (CFunctionType::AsCodeRecursive).  A function type with the default effects and no type variables is printed as
	/// "params->return", where the parameters are a single type or a tuple.  Otherwise it is printed as
	/// type{_(:p1,:p2 where t,u)&lt;effects&gt;:return} without parameter names.
	/// </summary>
	/// <param name="text">Source text of the type</param>
	/// <param name="outerPrecedence">Precedence of the context containing the type</param>
	/// <returns>Rewritten text</returns>
	private string CanonicalizeTypeText(string text, int outerPrecedence)
	{
		text = ExpandStringAlias(text.Trim());

		// The whole type is a type macro
		if (text.StartsWith("type", StringComparison.Ordinal) && text.AsSpan(4).TrimStart().StartsWith("{"))
		{
			int braceIndex = text.IndexOf('{', StringComparison.Ordinal);
			if (FindClosingBracket(text, braceIndex) == text.Length - 1)
			{
				string? functionType = CanonicalizeFunctionTypeMacro(text[(braceIndex + 1)..^1], outerPrecedence);
				if (functionType != null)
				{
					return functionType;
				}

				// Constrained ints and floats are printed with their bounds (CIntType::AsCodeRecursive and
				// CFloatType::AsCodeRecursive), i.e. type{X:int where 0 <= X, X < 256} is type{_X:int where 0 <= _X, _X <= 255}
				string? numberType = UhtVersePropertyFactory.GetConstrainedNumberTypeCode(this, text, (UhtVerseTypeSyntaxPrecedence)outerPrecedence);
				if (numberType != null)
				{
					return numberType;
				}
			}
		}

		// Rewrite any type macros nested in the type
		StringBuilder builder = new();
		int index = 0;
		while (index < text.Length)
		{
			int macroIndex = FindNestedTypeMacro(text, index);
			if (macroIndex < 0)
			{
				builder.Append(text, index, text.Length - index);
				break;
			}

			int braceIndex = text.IndexOf('{', macroIndex);
			int closeIndex = FindClosingBracket(text, braceIndex);

			// Stop if the brackets don't close or the macro is the whole type, which isn't a function declaration
			// since those were handled above (i.e. type{X:int where X > 0})
			if (closeIndex < 0 || (macroIndex == 0 && closeIndex == text.Length - 1))
			{
				builder.Append(text, index, text.Length - index);
				break;
			}

			// Within argument lists (tuple(a, b)) the precedence is a list.  Within prefix operators (?t, []t, [k]v) a
			// function type must be parenthesized.
			char previous = PreviousNonWhiteSpace(text, macroIndex);
			int nestedPrecedence = previous == '(' || previous == ',' ? ListPrecedence : ToPrecedence;
			builder.Append(text, index, macroIndex - index);
			builder.Append(CanonicalizeTypeText(text[macroIndex..(closeIndex + 1)], nestedPrecedence));
			index = closeIndex + 1;
		}
		return builder.ToString();
	}

	/// <summary>
	/// Replace the "string" type alias with the type it names.  The compiler prints the type behind an alias, and string
	/// is a global alias for []char (CSemanticProgram::PopulateCoreAPI), so a string parameter is printed as []char.
	/// Members, qualified names, and declaration names (string:) are not replaced.
	/// </summary>
	private static string ExpandStringAlias(string text)
	{
		const string StringAlias = "string";
		int index = text.IndexOf(StringAlias, StringComparison.Ordinal);
		if (index < 0)
		{
			return text;
		}

		StringBuilder builder = new();
		int copied = 0;
		for (; index >= 0; index = text.IndexOf(StringAlias, index + StringAlias.Length, StringComparison.Ordinal))
		{
			int end = index + StringAlias.Length;
			bool isWord = (index == 0 || !text[index - 1].IsVerseIdentifierChar()) && (end == text.Length || !text[end].IsVerseIdentifierChar());
			char previous = PreviousNonWhiteSpace(text, index);
			char next = NextNonWhiteSpace(text, end);
			if (isWord && previous != '.' && previous != ')' && previous != '/' && next != ':')
			{
				builder.Append(text, copied, index - copied).Append("[]char");
				copied = end;
			}
		}
		builder.Append(text, copied, text.Length - copied);
		return builder.ToString();
	}

	/// <summary>
	/// Rewrite the body of a type macro if it is a function declaration, i.e. "_(:t)&lt;transacts&gt;:void"
	/// </summary>
	/// <returns>The rewritten function type or null if the macro isn't a function declaration</returns>
	private string? CanonicalizeFunctionTypeMacro(string body, int outerPrecedence)
	{
		body = body.Trim();
		if (!body.StartsWith('_'))
		{
			return null;
		}
		int parenIndex = 1;
		while (parenIndex < body.Length && Char.IsWhiteSpace(body[parenIndex]))
		{
			++parenIndex;
		}
		if (parenIndex >= body.Length || body[parenIndex] != '(')
		{
			return null;
		}
		int closeIndex = FindClosingBracket(body, parenIndex);
		if (closeIndex < 0)
		{
			return null;
		}

		// Effect specifiers between the parameters and the return type
		int index = closeIndex + 1;
		List<string> effects = [];
		while (true)
		{
			while (index < body.Length && Char.IsWhiteSpace(body[index]))
			{
				++index;
			}
			if (index >= body.Length || body[index] != '<')
			{
				break;
			}
			int effectEnd = body.IndexOf('>', index);
			if (effectEnd < 0)
			{
				return null;
			}
			effects.Add(body[index..(effectEnd + 1)]);
			index = effectEnd + 1;
		}
		if (index >= body.Length || body[index] != ':')
		{
			return null;
		}
		string returnType = body[(index + 1)..];

		// Split the parameters from any where clause and get the type of each parameter
		UhtVerseTypeParts typeParts = new(body[(parenIndex + 1)..closeIndex]);
		
		List<string> parameterTypes = [];
		SplitTopLevel(typeParts.Type.Span, ',', parameter =>
		{
			if (parameter.Length > 0)
			{
				parameterTypes.Add(GetParameterTypeText(parameter));
			}
		});

		// Like CFunctionType, the effect specifiers are converted to an effect set so equivalent specifiers print the same
		UhtVerseEffects effectSpecifiers = UhtVerseEffects.None;
		bool hasUnknownEffect = false;
		foreach (string effect in effects)
		{
			UhtVerseEffects effectSpecifier = effect.AsSpan(1, effect.Length - 2).Trim().ToEffectSpecifier();
			hasUnknownEffect |= effectSpecifier == UhtVerseEffects.None;
			effectSpecifiers |= effectSpecifier;
		}
		bool isDefaultEffects = !hasUnknownEffect && !effectSpecifiers.IsNonDefaultFunctionEffects();

		StringBuilder builder = new();
		if (isDefaultEffects && typeParts.TypeVariables == null)
		{
			// params->return
			bool needsParentheses = outerPrecedence >= ToPrecedence;
			if (needsParentheses)
			{
				builder.Append('(');
			}
			if (parameterTypes.Count == 1)
			{
				builder.Append(CanonicalizeTypeText(parameterTypes[0], ToPrecedence));
			}
			else
			{
				builder.Append("tuple(");
				builder.AppendJoin(',', parameterTypes.ConvertAll(x => CanonicalizeTypeText(x, ListPrecedence)));
				builder.Append(')');
			}
			builder.Append("->");
			builder.Append(CanonicalizeTypeText(returnType, ToPrecedence));
			if (needsParentheses)
			{
				builder.Append(')');
			}
		}
		else
		{
			// type{_(:p1,:p2 where t,u)<effects>:return}
			builder.Append("type{_(");
			builder.AppendJoin(',', parameterTypes.ConvertAll(x => $":{CanonicalizeTypeText(x, DefinitionPrecedence)}"));
			if (typeParts.TypeVariables != null)
			{
				// Like CFunctionType::BuildTypeVariableCode, only the names of the type variables are printed
				builder.Append(" where ").AppendJoin(',', typeParts.TypeVariables.Select(x => x.Name));
			}
			builder.Append(')');
			if (hasUnknownEffect)
			{
				foreach (string effect in effects)
				{
					builder.Append(effect);
				}
			}
			else
			{
				builder.AppendFunctionEffectSpecifiers(effectSpecifiers);
			}
			builder.Append(':');
			builder.Append(CanonicalizeTypeText(returnType, DefinitionPrecedence));
			builder.Append('}');
		}
		return builder.ToString();
	}

	/// <summary>
	/// Return the type of a parameter in a function type, i.e. "D:data_type" or ":data_type" results in "data_type".
	/// Named parameters keep their name since it is callback of the type (?Name:type).
	/// </summary>
	private static string GetParameterTypeText(ReadOnlySpan<char> parameter)
	{
		parameter = parameter.Trim();
		int colonIndex = parameter.FindVerseTopLevelChar(':');
		if (colonIndex < 0)
		{
			return parameter.ToString();
		}
		ReadOnlySpan<char> type = parameter[(colonIndex + 1)..];
		int defaultIndex = type.FindVerseTopLevelChar('=');
		if (defaultIndex >= 0)
		{
			type = type[..defaultIndex];
		}
		type = type.Trim();
		ReadOnlySpan<char> results = parameter.StartsWith('?') ? $"{parameter[..colonIndex].Trim()}:{type}" : type;
		return results.ToString();
	}

	/// <summary>
	/// Find the next type macro (type{...}) that is nested in a type
	/// </summary>
	private static int FindNestedTypeMacro(string text, int startIndex)
	{
		for (int index = startIndex; (index = text.IndexOf("type", index, StringComparison.Ordinal)) >= 0; index += 4)
		{
			bool isWordStart = index == 0 || !text[index - 1].IsVerseIdentifierChar();
			bool isWordEnd = index + 4 >= text.Length || !text[index + 4].IsVerseIdentifierChar();
			if (isWordStart && isWordEnd && NextNonWhiteSpace(text, index + 4) == '{')
			{
				return index;
			}
		}
		return -1;
	}

	/// <summary>
	/// Return the index of the bracket closing the bracket at the given index, or -1 if not found
	/// </summary>
	private static int FindClosingBracket(string text, int openIndex)
	{
		int depth = 0;
		for (int index = openIndex; index < text.Length; index++)
		{
			char ch = text[index];
			if (ch == '(' || ch == '[' || ch == '{')
			{
				++depth;
			}
			else if ((ch == ')' || ch == ']' || ch == '}') && --depth == 0)
			{
				return index;
			}
		}
		return -1;
	}

	/// <summary>
	/// Split text on a separator that isn't nested in brackets
	/// </summary>
	internal static void SplitTopLevel(ReadOnlySpan<char> text, char separator, Action<ReadOnlySpan<char>> callback)
	{
		int depth = 0;
		int start = 0;
		for (int index = 0; index < text.Length; index++)
		{
			char ch = text[index];
			if (ch == '(' || ch == '[' || ch == '{')
			{
				++depth;
			}
			else if (ch == ')' || ch == ']' || ch == '}')
			{
				--depth;
			}
			else if (ch == separator && depth == 0)
			{
				callback(text[start..index].Trim());
				start = index + 1;
			}
		}
		callback(text[start..].Trim());
	}

	/// <summary>
	/// Append the source text of a type the way the compiler prints types.  White space is removed except between two
	/// identifiers (i.e. "t where t:type").
	/// </summary>
	/// <param name="builder">Destination builder</param>
	/// <param name="text">Source text of the type</param>
	/// <param name="qualifyingScope">If not null, names that resolve to Verse types from this scope are qualified</param>
	/// <param name="typeVariableNames">Printed names of the type variables of the function</param>
	private static void AppendTypeCode(StringBuilder builder, string text, UhtVerseType? qualifyingScope, IReadOnlyDictionary<string, string> typeVariableNames)
	{
		text = text.Trim();
		for (int index = 0; index < text.Length;)
		{
			char ch = text[index];
			if (Char.IsWhiteSpace(ch))
			{
				int end = index;
				while (end < text.Length && Char.IsWhiteSpace(text[end]))
				{
					++end;
				}
				if (index > 0 && end < text.Length && text[index - 1].IsVerseIdentifierChar() && text[end].IsVerseIdentifierChar())
				{
					builder.Append(' ');
				}
				index = end;
			}
			else if (ch.IsVerseIdentifierStart() && (index == 0 || !text[index - 1].IsVerseIdentifierChar()))
			{
				int end = index;
				while (end < text.Length && text[end].IsVerseIdentifierChar())
				{
					++end;
				}
				string identifier = text[index..end];
				builder.Append(GetQualifiedTypeName(text, index, end, identifier, qualifyingScope, typeVariableNames) ?? identifier);
				index = end;
			}
			else
			{
				builder.Append(ch);
				++index;
			}
		}
	}

	/// <summary>
	/// Return the qualified name of an identifier in a type if it names a Verse type, i.e. (/Fortnite.com/Foo:)bar
	/// </summary>
	private static string? GetQualifiedTypeName(string text, int start, int end, string identifier, UhtVerseType? qualifyingScope, IReadOnlyDictionary<string, string> typeVariableNames)
	{
		if (qualifyingScope == null || identifier == "where")
		{
			return null;
		}

		// References to the type variables of the function
		if (typeVariableNames.TryGetValue(identifier, out string? typeVariableName))
		{
			return typeVariableName;
		}

		// Skip names that are already qualified, callback of a path, members, or type variable declarations (t:type)
		char previous = PreviousNonWhiteSpace(text, start);
		char next = NextNonWhiteSpace(text, end);
		if (previous == ')' || previous == '/' || previous == '.' || next == ':' || next == '.')
		{
			return null;
		}

		UhtVerseType? type = qualifyingScope.Module.Session.VerseSymbolTable.FindType(qualifyingScope, UhtVerseFindOptions.TypesMask, identifier);
		if (type == null || type.Outer == null)
		{
			return null;
		}
		return $"(/{type.Outer.GetPath(UhtVersePathSettings.WithAllModulesAndSlashes)}:){type.Name}";
	}

	private static char PreviousNonWhiteSpace(string text, int index)
	{
		for (int i = index - 1; i >= 0; i--)
		{
			if (!Char.IsWhiteSpace(text[i]))
			{
				return text[i];
			}
		}
		return '\0';
	}

	private static char NextNonWhiteSpace(string text, int index)
	{
		for (int i = index; i < text.Length; i++)
		{
			if (!Char.IsWhiteSpace(text[i]))
			{
				return text[i];
			}
		}
		return '\0';
	}

	private bool HasSameParameterTypes(UhtVerseFunction other)
	{
		if (Parameters.Count != other.Parameters.Count)
		{
			return false;
		}
		for (int index = 0; index < Parameters.Count; index++)
		{
			string? type = Parameters[index].Type?.Text.ToString().Trim();
			string? otherType = other.Parameters[index].Type?.Text.ToString().Trim();
			if (!System.String.Equals(type, otherType, System.StringComparison.Ordinal))
			{
				return false;
			}
		}
		return true;
	}

	/// <inheritdoc/>
	protected override void AppendDetails(StringBuilder builder)
	{
		base.AppendDetails(builder);
		if (Receiver != null)
		{
			builder.Append(" receiver=(").Append(Receiver).Append(')');
		}
		builder.Append(" params=(").AppendJoin(", ", Parameters).Append(')');
		if (Effects != UhtVerseEffects.None)
		{
			builder.Append(" effects=").Append(Effects.ToString().Replace(" ", "", System.StringComparison.Ordinal));
		}
		foreach (UhtVerseSpecifier specifier in EffectSpecifiers)
		{
			if (!specifier.IsKnown)
			{
				builder.Append(" effect").Append(specifier);
			}
		}
		if (ReturnType != null)
		{
			builder.Append(" returns=").Append(ReturnType.Value.Text);
		}
		if (Body == null)
		{
			builder.Append(" nobody");
		}
	}
}
