// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.Linq;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Tokenizer;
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
	/// Property associated with the return type.  If null, then either no return type was
	/// specified or it is null.
	/// </summary>
	public UhtVerseProperty? ReturnProperty { get; internal set; } = null;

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
	public string CppFunctionName => IsOperator ? OpName.EncodeVerseName() : Name;

	/// <summary>
	/// The parameters of the function including the receiver of an extension method, which is the first parameter
	/// </summary>
	public IReadOnlyList<UhtVerseParameter> AllParameters => Receiver != null ? [Receiver, .. Parameters] : Parameters;

	/// <summary>
	/// The parameters of the C++ function.  Like VNI, tuple patterns are flattened into their elements, so
	/// SumThree(U:int, (?X:int=1, ?Y:int=1)) has the C++ parameters U, X, and Y.
	/// </summary>
	public IReadOnlyList<UhtVerseParameter> CppParameters => [.. AllParameters.SelectMany(x => x.LeafParameters)];

	/// <summary>
	/// True if VNI exports the function to C++, so it needs properties that match the C++ declaration.  Like VNI, only
	/// &lt;native&gt; and &lt;native_callable&gt; functions are exported.  Other functions only exist in Verse.
	/// </summary>
	public bool IsExported => this.IsNative || this.IsNativeCallable;

	/// <summary>
	/// True if the function is both &lt;native&gt; and &lt;native_callable&gt;.  Like VNI (WriteFunctionHooks), the C++ function
	/// is the native implementation Verse calls (verse_callable), and UHT also generates the native_callable wrapper taking
	/// V_EXEC_CONTEXT_PARAM that C++ uses to call the function through Verse (see UhtFunction.VerseNativeCallableWrapper).
	/// </summary>
	public bool IsNativeAndNativeCallable => this.IsNative && this.IsNativeCallable;

	/// <summary>
	/// True if the C++ function is a native_callable function (C++ calling Verse).  A function that is also &lt;native&gt; is a
	/// verse_callable function with a separate native_callable wrapper (see IsNativeAndNativeCallable).
	/// </summary>
	public bool IsCppNativeCallable => this.IsNativeCallable && !this.IsNative;

	/// <inheritdoc/>
	public override UhtVerseTypeKind TypeKind => UhtVerseTypeKind.Function;

	/// <summary>
	/// Like the compiler (MaybeFunctionTypes), a &lt;closed&gt; function can be used as a type, so it can be found as a type
	/// </summary>
	public override UhtVerseTypeRef ToTypeRef() => new(this, TypeFlags.HasAnyFlags(UhtVerseTypeFlags.Closed) ? UhtVerseFindOptions.FunctionType : TypeKind.ToFindOptions);

	/// <summary>
	/// Return the overridden function
	/// </summary>
	public UhtVerseFunction OverriddenFunction => OverriddenDefinition as UhtVerseFunction ?? this;

	/// <summary>
	/// Return the base overridden function
	/// </summary>
	public UhtVerseFunction BaseOverriddenFunction => BaseOverriddenDefinition as UhtVerseFunction ?? this;

	#region Generate UhtFunction
	/// <summary>
	/// Create the UHT function for a native or native_callable function of the module.  This is the static function VNI
	/// generates (UhtVerseFunction.GetCppDeclaration) with the flags the header parser sets for it (UhtFunctionParser and
	/// UhtFunctionSpecifiers.VerseSpecifier):
	/// <list type="bullet">
	/// <item><description>&lt;suspends&gt; verse_callable functions return FVerseResult and the result is the TVerseCall&lt;R&gt;
	/// argument, which the header parser converts into the return value.  The result of &lt;suspends&gt; native_callable
	/// functions (TVerseTask&lt;R&gt;) is the unwrapped return value since the generated code adds the wrappers.</description></item>
	/// <item><description>The result of &lt;decides&gt; functions is an option, which is TOptional&lt;EVerseTrue&gt; for
	/// void</description></item>
	/// <item><description>Results that are incomplete types are returned in a trailing reference argument and the function
	/// returns EVerseNativeCallResult</description></item>
	/// <item><description>Tuple patterns are flattened into their elements</description></item>
	/// </list>
	/// </summary>
	/// <param name="classObj">Class containing the function</param>
	/// <param name="suffix">Suffix to be applied to the function source name</param>
	/// <param name="asNativeCallable">If true, create a native_callable function (C++ calling Verse), and if false, a
	/// verse_callable function (Verse calling the native implementation).  If null, the function is native_callable when
	/// the C++ function is (see IsCppNativeCallable).</param>
	/// <returns>The new function or null if a property couldn't be created</returns>
	/// <remarks>A function that is both &lt;native&gt; and &lt;native_callable&gt; is created as a verse_callable function by
	/// default.  Like VNI, its native_callable wrapper is created separately (see CreateNativeCallableWrapper).</remarks>
	public UhtFunction? CreateFunction(UhtClass classObj, string? suffix = null, bool? asNativeCallable = null)
	{
		bool isNativeCallable = asNativeCallable ?? IsCppNativeCallable;
		UhtFunction function = CreateFunctionWithoutProperties(classObj, suffix, isNativeCallable);
		UhtVerseFunction baseFunction = BaseOverriddenFunction;
		UhtVerseEffects effects = baseFunction.Effects;
		bool isSuspends = effects.HasAnyFlags(UhtVerseEffects.Suspends);
		bool isDecides = effects.HasAnyFlags(UhtVerseEffects.Decides);

		// Parameters
		IReadOnlyList<UhtVerseParameter> cppParameters = CppParameters;
		IReadOnlyList<UhtVerseParameter> declaredParameters = baseFunction.CppParameters;
		for (int index = 0; index < cppParameters.Count; index++)
		{
			UhtVerseParameter? declaredParameter = index < declaredParameters.Count ? declaredParameters[index] : null;
			UhtProperty? property = cppParameters[index].Property?.CreateFunctionProperty(function, declaredParameter?.Name ?? $"Param{index}", UhtPropertyCategory.RegularParameter);
			if (property == null)
			{
				return null;
			}

			// Like UPARAM(Verse = (named, hasdefault))
			if (declaredParameter != null && declaredParameter.IsNamed)
			{
				property.PropertyExportFlags |= UhtPropertyExportFlags.VerseNamed;
			}
			if (declaredParameter != null && declaredParameter.DefaultValue != null)
			{
				property.PropertyExportFlags |= UhtPropertyExportFlags.VerseDefaultValue;
			}
			function.AddChild(property);
		}

		// The result of failable functions is an option and the value of a void result is EVerseTrue
		UhtVerseProperty? result = ReturnProperty;
		if (isDecides)
		{
			result = new UhtVerseOptionalProperty(this, result ?? new UhtVerseBuiltInEnumProperty(this, true));
		}

		UhtProperty? returnProperty = null;
		if (isSuspends)
		{
			// The return value of a coroutine is its result (void coroutines don't have one).  A verse_callable coroutine takes
			// the result as a TVerseCall<R> argument, which the header parser converts into the return value.  The code generated
			// for native_callable coroutines adds the TVerseTask<R> and TVerseCall<R> wrappers itself, so the result isn't wrapped.
			if (result != null)
			{
				returnProperty = result.CreateFunctionProperty(function, "ReturnValue", UhtPropertyCategory.Return, isNativeCallable ? null : "TVerseCall");
				if (returnProperty == null)
				{
					return null;
				}
				if (!isNativeCallable)
				{
					returnProperty.PropertyExportFlags |= UhtPropertyExportFlags.TVerseCall;
				}
			}
		}
		else if (result != null && ReturnProperty != null && ReturnProperty.IsIncompleteType)
		{
			// Like VNI (FNativeInterfaceWriter::WriteFunctionReturn), incomplete results are returned in the trailing Result
			// argument.  native_callable functions return EVerseNativeCallResult since calling Verse can fail with a runtime
			// error, while verse_callable functions return void.
			UhtProperty? resultProperty = result.CreateFunctionProperty(function, "Result", UhtPropertyCategory.RegularParameter, isReference: true);
			if (resultProperty == null)
			{
				return null;
			}
			if (isNativeCallable)
			{
				returnProperty = CreateNativeCallResultProperty(function);
				if (returnProperty == null)
				{
					return null;
				}
			}
			function.AddChild(resultProperty);
		}
		else if (result != null)
		{
			returnProperty = result.CreateFunctionProperty(function, "ReturnValue", UhtPropertyCategory.Return);
			if (returnProperty == null)
			{
				return null;
			}
		}

		// Like the header parser, the return value is the last property
		if (returnProperty != null)
		{
			function.AddChild(returnProperty);
		}
		return function;
	}

	/// <summary>
	/// Create the UHT function for this Verse function without its parameters and return value (see CreateFunction)
	/// </summary>
	/// <param name="classObj">Class containing the function</param>
	/// <param name="suffix">Suffix to be applied to the function source name</param>
	/// <param name="isNativeCallable">If true, create a native_callable function, otherwise a verse_callable function</param>
	/// <returns>The new function</returns>
	private UhtFunction CreateFunctionWithoutProperties(UhtClass classObj, string? suffix, bool isNativeCallable)
	{
		UhtSession session = classObj.Session;
		UhtVerseFunction baseFunction = BaseOverriddenFunction;
		UhtVerseEffects effects = baseFunction.Effects;
		bool isSuspends = effects.HasAnyFlags(UhtVerseEffects.Suspends);
		bool isDecides = effects.HasAnyFlags(UhtVerseEffects.Decides);
		bool isNoRollback = effects.ToEffectSet(UhtVerseEffectSet.FunctionDefault)?.HasAnyFlags(UhtVerseEffectSet.NoRollback) ?? false;

		UhtFunction function = new(classObj.HeaderFile, session.GlobalNamespace, classObj, LineNumber)
		{
			SourceName = $"{baseFunction.CppFunctionName}{suffix}",
			FunctionType = UhtFunctionType.Function,
			FunctionFlags = EFunctionFlags.Native | EFunctionFlags.Public | EFunctionFlags.Static | EFunctionFlags.Final,
		};
		function.VerseName = baseFunction.OpName;
		function.FieldExportFlags |= UhtFieldExportFlags.VerseField;
		function.FunctionExportFlags |= UhtFunctionExportFlags.CppStatic | UhtFunctionExportFlags.Final | UhtFunctionExportFlags.AutoFinal |
			(isNativeCallable ? UhtFunctionExportFlags.VerseNativeCallable : UhtFunctionExportFlags.VerseCallable);
		if (isDecides)
		{
			function.FunctionExportFlags |= UhtFunctionExportFlags.VerseDecides;
		}
		if (isNoRollback)
		{
			function.FunctionExportFlags |= UhtFunctionExportFlags.VerseNoRollback;
		}
		if (isSuspends)
		{
			function.FunctionExportFlags |= UhtFunctionExportFlags.VerseSuspends;
		}
		if (!isNativeCallable)
		{
			// Like UFUNCTION(Verse = (rtfm_always_open, no_effect, read_only))
			(bool isAlwaysOpen, bool isNoEffect, bool isReadOnly) = GetVerseCallableEffectSpecifiers(baseFunction);
			if (isAlwaysOpen)
			{
				function.FunctionExportFlags |= UhtFunctionExportFlags.VerseRTFMAlwaysOpen;
			}
			if (isNoEffect)
			{
				function.FunctionExportFlags |= UhtFunctionExportFlags.VerseNoEffect;
			}
			if (isReadOnly)
			{
				function.FunctionExportFlags |= UhtFunctionExportFlags.VerseReadOnly;
			}
		}
		if (baseFunction.IsExtensionMethod)
		{
			function.FunctionExportFlags |= UhtFunctionExportFlags.VerseExtensionMethod;
		}
		else if (baseFunction.IsOperator)
		{
			function.FunctionExportFlags |= UhtFunctionExportFlags.VerseOperator;
		}
		if (HasIncompleteResultArgument)
		{
			function.FunctionExportFlags |= UhtFunctionExportFlags.VerseHasIncompleteResult;
		}

		// Like UhtFunctionParser.SetFunctionNames for a function that isn't an event, delegate, or network function
		function.UnMarshalAndCallName = $"exec{function.SourceName}";
		function.CppImplName = baseFunction.CppFunctionName;
		function.VerseArgumentShape = baseFunction.GetArgumentShape();
		return function;
	}

	/// <summary>
	/// Create the native_callable wrapper of a function that is both &lt;native&gt; and &lt;native_callable&gt; (see
	/// UhtFunction.VerseNativeCallableWrapper).  Like VNI (WriteFunctionHooks), the wrapper has the native_callable signature
	/// and the name of the native implementation, which it overloads.  It isn't added to the class.
	/// </summary>
	/// <param name="classObj">Class containing the native implementation</param>
	/// <param name="nativeFunction">The verse_callable function of the native implementation</param>
	/// <returns>The wrapper function, or null if it couldn't be created, in which case an error has been logged</returns>
	/// <remarks>The wrapper can be created after the types have been resolved (when a class function is bound during
	/// validation), so it must not create new types.  Creating its properties from the Verse types would create new tuple
	/// structures that are never resolved.  Instead, the properties are cloned from the native implementation, whose tuple
	/// structures and function signatures are shared.  The two signatures only differ by their results: a coroutine result
	/// isn't wrapped in TVerseCall since the generated code adds the TVerseTask and TVerseCall wrappers, and the wrapper of a
	/// function with an incomplete result returns EVerseNativeCallResult.</remarks>
	public UhtFunction? CreateNativeCallableWrapper(UhtClass classObj, UhtFunction nativeFunction)
	{
		UhtFunction wrapper = CreateFunctionWithoutProperties(classObj, null, true);

		// The parameters, including the incomplete result argument, are the same as the native implementation's
		UhtProperty? incompleteResultArgument = nativeFunction.VerseIncompleteResultArgument;
		foreach (UhtProperty parameter in nativeFunction.ParameterProperties.Span)
		{
			wrapper.AddChild((UhtProperty)parameter.Clone(wrapper));
		}

		// Like the header parser, the return value is the last property
		UhtProperty? returnProperty = nativeFunction.ReturnProperty;
		if (incompleteResultArgument != null)
		{
			UhtProperty? callResultProperty = CreateNativeCallResultProperty(wrapper);
			if (callResultProperty == null)
			{
				nativeFunction.LogError($"Unable to create the native_callable wrapper of '{nativeFunction.SourceName}' since its result is an incomplete type, so the wrapper returns EVerseNativeCallResult, but the EVerseNativeCallResult enumeration (VerseVM/VVMIfNoRuntimeError.h) wasn't found");
				return null;
			}
			wrapper.AddChild(callResultProperty);
		}
		else if (returnProperty != null)
		{
			UhtProperty clone = (UhtProperty)returnProperty.Clone(wrapper);
			if (clone.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.TVerseCall))
			{
				// Like UhtVerseProperty.CreateFunctionProperty without a wrapper, the type is the R of TVerseCall<R>, including any
				// other wrapper such as TNonNullPtr
				string declaration = clone.TypeTokens.GetFullDeclarationTokensWithoutWrapper("TVerseCall").CppText.ToString();
				clone.TypeTokens = UhtVerseProperty.GatherTypeTokens(wrapper, declaration);
				clone.PropertyExportFlags &= ~UhtPropertyExportFlags.TVerseCall;
			}
			wrapper.AddChild(clone);
		}

		// The wrapper has the name of the native implementation.  Like VNI (WriteFunctionHooks), it calls the base overridden
		// Verse function by its decorated name.  That function is resolved from the Verse definitions, which select between
		// overloads by their parameters, so the C++ BaseOverrideFunction (matched by name only) isn't used.  CreateFunction
		// creates the static functions of modules, so a member function wrapper isn't static.
		wrapper.SourceName = nativeFunction.SourceName;
		wrapper.CppImplName = nativeFunction.CppImplName;
		wrapper.VerseName = nativeFunction.VerseName;
		wrapper.VerseDecoratedName = GetDecoratedName();
		wrapper.DefineScope = nativeFunction.DefineScope;
		wrapper.TypeExportFlags |= nativeFunction.TypeExportFlags & UhtTypeExportFlags.AutoGenerated;
		if (!nativeFunction.FunctionFlags.HasAnyFlags(EFunctionFlags.Static))
		{
			wrapper.FunctionFlags &= ~EFunctionFlags.Static;
			wrapper.FunctionExportFlags &= ~UhtFunctionExportFlags.CppStatic;
		}
		return wrapper;
	}

	/// <summary>
	/// Return the effect related specifiers VNI adds to the UFUNCTION of verse_callable functions (see
	/// FNativeInterfaceWriter::WriteFunctionUhtDecl).  Like FDefinitionInfoCache::GetInfo, the effects come from the
	/// signature of the base overridden function while the attributes come from this function.
	/// </summary>
	/// <param name="baseFunction">Base overridden function</param>
	/// <returns>
	/// <list type="bullet">
	/// <item><description>IsAlwaysOpen: The function has the @rtfm_always_open attribute (rtfm_always_open)</description></item>
	/// <item><description>IsNoEffect: The function has no effects or the @vm_no_effect_token attribute (no_effect)</description></item>
	/// <item><description>IsReadOnly: The effects don't include writes (read_only)</description></item>
	/// </list>
	/// </returns>
	private (bool IsAlwaysOpen, bool IsNoEffect, bool IsReadOnly) GetVerseCallableEffectSpecifiers(UhtVerseFunction baseFunction)
	{
		bool isAlwaysOpen = HasAttribute(UhtVerseAttributeNames.RtfmAlwaysOpen);

		// An invalid effect set has already been reported, so assume the defaults
		UhtVerseEffectSet effectSet = baseFunction.Effects.ToEffectSet(UhtVerseEffectSet.FunctionDefault) ?? UhtVerseEffectSet.FunctionDefault;
		bool isEffectful = effectSet != UhtVerseEffectSet.None && !HasAttribute(UhtVerseAttributeNames.VmNoEffectToken);
		bool isReadOnly = !effectSet.HasAnyFlags(UhtVerseEffectSet.Writes);
		return (isAlwaysOpen, !isEffectful, isReadOnly);
	}

	/// <summary>
	/// Create the EVerseNativeCallResult return value of a function (or function type) returning an incomplete type
	/// </summary>
	/// <param name="outer">Function or function property that will contain the property</param>
	/// <returns>The return value or null if the EVerseNativeCallResult enumeration wasn't found</returns>
	internal static UhtProperty? CreateNativeCallResultProperty(UhtType outer)
	{
		UhtEnum? callResultEnum = outer.Session.EVerseNativeCallResult;
		if (callResultEnum == null)
		{
			return null;
		}

		UhtPropertySettings settings = new();
		settings.Reset(outer, outer.LineNumber, UhtPropertyCategory.Return, EPropertyFlags.None);
		settings.SourceName = "ReturnValue";
		settings.EngineName = "ReturnValue";
		settings.TypeTokens = UhtVerseProperty.GatherTypeTokens(outer, "EVerseNativeCallResult");
		settings.PropertyFlags |= EPropertyFlags.Parm | EPropertyFlags.OutParm | EPropertyFlags.ReturnParm;
		return new UhtEnumProperty(settings, callResultEnum);
	}
	#endregion	#endregion

	/// <inheritdoc/>
	protected override UhtVerseFindAliasResult FindAliasInternal(string name, int nameIndex)
	{
		// The receiver of an extension method can also declare type variables, i.e. (InInstance:t where t:castable_subtype(any)).F()
		// The elements of tuple patterns can also declare type variables
		IEnumerable<UhtVerseParameter> parameters = (Receiver != null ? Parameters.Prepend(Receiver) : Parameters).SelectMany(x => x.LeafParameters);
		foreach (UhtVerseParameter parameter in parameters)
		{
			if (parameter.Type == null)
			{
				continue;
			}
			UhtVerseExpression type = parameter.Type.Value;
			UhtVerseTypeParts typeParts = new(type.Text);

			// Explicit type parameter
			if (name.Equals(parameter.Name, StringComparison.Ordinal) && typeParts.Type.Span.IsVerseTypeType())
			{
				return new(parameter, new(new StringView(typeParts.Type), type.LineNumber, type.InputStartPos));
			}

			// Type variables declared by a where clause, each of the form name:bound
			if (typeParts.TypeVariables != null)
			{
				foreach (UhtVerseWhereTypeVariable whereParameter in typeParts.TypeVariables)
				{
					if (whereParameter.Name.Equals(name, StringComparison.Ordinal))
					{
						return new(parameter, new(whereParameter.Type, type.LineNumber, type.InputStartPos));
					}
				}
			}
		}
		return new();
	}

	#region Type resolving support
	/// <inheritdoc/>
	protected override void ResolveSelf(UhtResolvePhase phase)
	{
		base.ResolveSelf(phase);
		switch (phase)
		{
			case UhtResolvePhase.Bases:
				// Only functions exported to C++ need properties.  Functions that only exist in Verse can use types and
				// parameters that have no C++ representation.
				if (IsExported)
				{
					IUhtReadOnlyVerseSymbolTable verseSymbolTable = Session.VerseSymbolTable;
					if (ReturnType != null && !ReturnType.Value.Text.Equals("void", StringComparison.Ordinal))
					{
						ReturnProperty = UhtVersePropertyFactory.CreateProperty(verseSymbolTable, ReturnType.Value, this, this);
					}
					foreach (UhtVerseParameter parameter in AllParameters)
					{
						parameter.CreateProperty(verseSymbolTable, this);
					}
				}
				ResolveOverride();
				break;

			case UhtResolvePhase.Properties:
				break;

			case UhtResolvePhase.Final:
				break;
		}
		return;
	}

	/// <inheritdoc/>
	protected override void ResolveChildren(UhtResolvePhase phase)
	{
		base.ResolveChildren(phase);
		if (IsExported)
		{
			ReturnProperty?.Resolve(phase);
			foreach (UhtVerseParameter parameter in AllParameters)
			{
				parameter.Resolve(phase);
			}
		}
	}
	#endregion

	/// <summary>
	/// Return the C++ declaration VNI generates for a native function (see the UHT_Sample headers generated by VNI and
	/// FNativeInterfaceWriter::WriteFunctionReturn and WriteFunctionDeclNameAndArgs)
	/// </summary>
	/// <returns>Expected declaration</returns>
	public override string GetCppDeclaration()
	{
		using BorrowStringBuilder borrow = new(StringBuilderCache.Small);
		StringBuilder builder = borrow.StringBuilder;

		// Always use the base overridden function for the signature
		UhtVerseFunction baseFunction = BaseOverriddenDefinition as UhtVerseFunction ?? this;
		UhtVerseEffects effects = baseFunction.Effects;
		bool isSuspends = effects.HasAnyFlags(UhtVerseEffects.Suspends);
		bool isOverride = OverriddenDefinition != null || TypeFlags.HasAnyFlags(UhtVerseTypeFlags.Override);
		bool isNoRollback = effects.ToEffectSet(UhtVerseEffectSet.FunctionDefault)?.HasAnyFlags(UhtVerseEffectSet.NoRollback) ?? false;
		bool isInterface = Outer is UhtVerseClass { ClassKind: UhtVerseClassKind.Interface };
		bool isMember = Outer is UhtVerseClass;

		// A function that is both native and native_callable is declared as a verse_callable function, and UHT generates the
		// native_callable wrapper (see IsNativeAndNativeCallable)
		bool isNativeCallable = IsCppNativeCallable;

		// The result of failable functions is an option.  The value of a void result is EVerseTrue (?void is TOptional<EVerseTrue>).
		bool isDecides = effects.HasAnyFlags(UhtVerseEffects.Decides);
		string resultType = ReturnProperty != null ? $"{ReturnProperty.CppType}" : "void";
		if (isDecides)
		{
			resultType = ReturnProperty != null ? $"TOptional<{resultType}>" : "TOptional<EVerseTrue>";
		}
		bool isIncompleteResult = !isSuspends && ReturnProperty != null && ReturnProperty.IsIncompleteType;

		string functionName = baseFunction.CppFunctionName;
		bool needImplName = false; // baseFunction.Children.Count == 0; - disable for now
		if (needImplName)
		{
			functionName += "Impl";
		}

		builder.Append(Environment.NewLine);
		builder.Append($"\tUFUNCTION(Verse = ({(isNativeCallable ? "native_callable" : "verse_callable")}");
		if (isDecides)
		{
			builder.Append(", decides");
		}
		if (isOverride)
		{
			builder.Append(", override");
		}
		if (isNoRollback)
		{
			builder.Append(", no_rollback");
		}
		if (!isNativeCallable)
		{
			(bool isAlwaysOpen, bool isNoEffect, bool isReadOnly) = GetVerseCallableEffectSpecifiers(baseFunction);
			if (isAlwaysOpen)
			{
				builder.Append(", rtfm_always_open");
			}
			if (isNoEffect)
			{
				builder.Append(", no_effect");
			}
			if (isReadOnly)
			{
				builder.Append(", read_only");
			}
		}
		if (needImplName)
		{
			builder.Append($", name = \"{baseFunction.CppFunctionName}\"");
		}
		builder.Append($")){Environment.NewLine}\t");

		if (isInterface)
		{
			builder.Append("virtual ");
		}
		else if (!isMember || IsExtensionMethod)
		{
			builder.Append("static ");
		}

		// Like VNI (WriteFunctionReturn), only native_callable functions with an incomplete result return EVerseNativeCallResult
		// Like the header parser, verse_callable coroutines return FVerseResult and take the result as a TVerseCall<R> argument,
		// while native_callable coroutines return TVerseTask<R>
		builder.Append(isSuspends ? (isNativeCallable ? $"TVerseTask<{resultType}>" : "FVerseResult") :
			isIncompleteResult ? (isNativeCallable ? "EVerseNativeCallResult" : "void") : resultType);
		builder.Append($" {functionName}(");

		UhtFirstAppend firstAppend = new(builder);
		if (isSuspends && !isNativeCallable)
		{
			builder.Append($"TVerseCall<{resultType}> Call");
			firstAppend.AppendNotFirst(", ");
		}

		// Like VNI, tuple patterns are flattened into their elements
		IReadOnlyList<UhtVerseParameter> cppParameters = CppParameters;
		IReadOnlyList<UhtVerseParameter> declaredParameters = baseFunction.CppParameters;
		for (int index = 0; index < cppParameters.Count; index++)
		{
			UhtVerseProperty parameterProperty = cppParameters[index].Property!;
			UhtVerseParameter? declaredParameter = index < declaredParameters.Count ? declaredParameters[index] : null;
			string parameterName = declaredParameter?.Name ?? $"Param{index}";
			firstAppend.AppendNotFirst(", ");

			// Like VNI (WriteFunctionDeclNameAndArgs), named parameters and parameters with a default value are marked
			if (declaredParameter != null && (declaredParameter.IsNamed || declaredParameter.DefaultValue != null))
			{
				string specifiers = (declaredParameter.DefaultValue != null, declaredParameter.IsNamed) switch
				{
					(true, true) => "hasdefault, named",
					(true, false) => "hasdefault",
					_ => "named",
				};
				builder.Append($"UPARAM(Verse = ({specifiers})) ");
			}
			builder.Append($"{parameterProperty.CppType}");
			if (parameterProperty.IsPassedByConstReference)
			{
				builder.Append(" const&");
			}
			builder.Append($" {parameterName}");
		}
		if (isIncompleteResult)
		{
			firstAppend.AppendNotFirst(", ");
			builder.Append($"{resultType}& Result");
		}
		builder.Append(')');

		if (isInterface)
		{
			builder.Append(" = 0");
		}
		builder.Append(';');

		if (!isInterface && !isSuspends && isMember && !IsExtensionMethod)
		{
			builder.Append(" // const?");
		}
		if (IsNativeAndNativeCallable)
		{
			builder.Append($"{Environment.NewLine}\t// UHT generates the native_callable wrapper {functionName}(V_EXEC_CONTEXT_PARAM, ...) since the Verse function is also <native_callable>");
		}
		builder.Append($"{Environment.NewLine}");
		return builder.ToString();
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
	/// Attempt to locate a matching UE function for the given verse function
	/// </summary>
	/// <param name="resolvables">Collection of UE functions</param>
	/// <returns>The matching UE functions</returns>

	public UhtResolvedType<UhtFunction> FindBoundVerseFunction(UhtResolvableTypes<UhtFunction, UhtVerseFunction> resolvables)
	{
		UhtResolvedType<UhtFunction> resolved = new();

		// Get the list of functions in the C++ implementation.  If there are no possible matches, then just return
		UhtValueFastList<UhtFunction> matchingFunctions = resolvables.FindCppType(OpName);
		if (matchingFunctions.Count == 0)
		{
			return resolved;
		}

		// Loop through the candidates looking for a match
		foreach (UhtFunction function in matchingFunctions)
		{
			if (IsMatchingFunction(function, out string? mismatchReason))
			{
				resolved.AddMatch(function);
			}
			else
			{
				resolved.AddMismatch(function, mismatchReason);
			}
		}
		return resolved;
	}

	/// <summary>
	/// When applying Verse types, bind the structures of the tuples in the parameters and return value of a UHT function
	/// that matches this Verse function (see IsMatchingFunction) to structures created from the Verse tuples
	/// </summary>
	/// <param name="function">Matching UHT function</param>
	internal void BindUEProperties(UhtFunction function)
	{
		// Like functions created from Verse definitions, the thunk unmarshals the arguments in the shape Verse passes them
		function.VerseArgumentShape = BaseOverriddenFunction.GetArgumentShape();
		if (HasIncompleteResultArgument)
		{
			function.FunctionExportFlags |= UhtFunctionExportFlags.VerseHasIncompleteResult;
		}

		// Incomplete results are returned in the last argument (see IsMatchingFunction)
		ReadOnlySpan<UhtProperty> functionParameters = function.ParameterProperties.Span;
		UhtProperty? functionReturn = function.ReturnProperty;
		if (HasIncompleteResultArgument && function.VerseIncompleteResultArgument is UhtProperty incompleteResultArgument)
		{
			functionReturn = incompleteResultArgument;
			functionParameters = functionParameters[..^1];
		}

		IReadOnlyList<UhtVerseParameter> cppParameters = CppParameters;
		for (int index = 0; index < cppParameters.Count && index < functionParameters.Length; index++)
		{
			if (cppParameters[index].Property is UhtVerseProperty verseProperty)
			{
				verseProperty.BindToUEProperty(functionParameters[index]);
			}
		}

		// The result of failable functions is an option of the result
		if (ReturnProperty != null && functionReturn != null)
		{
			if (Effects.HasAnyFlags(UhtVerseEffects.Decides) && functionReturn is UhtOptionalProperty optionalReturn)
			{
				functionReturn = optionalReturn.ValueProperty;
			}
			ReturnProperty.BindToUEProperty(functionReturn);
		}
	}

	/// <summary>
	/// True if the C++ function takes the result as a last argument.  Like VNI (FFunctionInfo::bResultIsIncompleteType), this is
	/// the case when the result is an incomplete type (a structure or a container of structures) and the function isn't a
	/// coroutine.  Like the rest of the signature, the effects come from the base overridden function.  The result property
	/// of this function is used since properties are only created for exported functions (see ResolveSelf), so the base of an
	/// exported override might not have one.  An override has the same result type as the function it overrides.
	/// </summary>
	private bool HasIncompleteResultArgument
	{
		get
		{
			UhtVerseFunction baseFunction = BaseOverriddenFunction;
			UhtVerseProperty? resultProperty = ReturnProperty ?? baseFunction.ReturnProperty;
			return !baseFunction.Effects.HasAnyFlags(UhtVerseEffects.Suspends) && resultProperty != null && resultProperty.IsIncompleteType;
		}
	}

	/// <summary>
	/// Return the shape of the arguments Verse passes to the function (see UhtFunction.VerseArgumentShape), i.e. "(p(pp))" for
	/// F(U:int, (X:int, Y:int)).  Like VNI (FNativeInterfaceWriter::WriteParamMarshallingMacros), which follows the parameter
	/// expression of the definition, tuple patterns are tuples and a single element pattern only groups its element.  The
	/// compiler rewrites an extension method (lhs).Name(rhs) as operator'.Name'(lhs, (...rhs)), so the receiver is followed by
	/// the group of the other parameters.  A function with one parameter is passed that parameter rather than a tuple.
	/// </summary>
	/// <returns>The argument shape</returns>
	internal string GetArgumentShape()
	{
		IReadOnlyList<UhtVerseParameter> parameters = Receiver != null ?
			[Receiver, new UhtVerseParameter { Elements = [.. Parameters] }] :
			Parameters;

		StringBuilder builder = new();
		if (parameters.Count == 1)
		{
			AppendShape(builder, parameters[0]);
		}
		else
		{
			builder.Append('(');
			foreach (UhtVerseParameter parameter in parameters)
			{
				AppendShape(builder, parameter);
			}
			builder.Append(')');
		}
		return builder.ToString();

		static void AppendShape(StringBuilder builder, UhtVerseParameter parameter)
		{
			UhtVerseParameter ungrouped = parameter.Ungrouped;
			if (ungrouped.Elements == null)
			{
				builder.Append('p');
				return;
			}
			builder.Append('(');
			foreach (UhtVerseParameter element in ungrouped.Elements)
			{
				AppendShape(builder, element);
			}
			builder.Append(')');
		}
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
	/// <param name="mismatchReason">If the declarations don't match, the reason why</param>
	/// <returns>True if the declarations match</returns>
	private bool IsMatchingFunction(UhtFunction function, [NotNullWhen(false)] out string? mismatchReason)
	{
		// Like VNI, the C++ function of a function that is both <native> and <native_callable> is the native implementation.
		// UHT generates the native_callable wrapper.
		if (IsNativeAndNativeCallable && function.FunctionExportFlags.HasAnyFlags(UhtFunctionExportFlags.VerseNativeCallable))
		{
			mismatchReason = "the Verse function is both <native> and <native_callable>, so the C++ function is the native implementation and must be verse_callable (UHT generates the native_callable wrapper)";
			return false;
		}

		// Coroutines
		bool isSuspends = Effects.HasAnyFlags(UhtVerseEffects.Suspends);
		if (isSuspends != function.FunctionExportFlags.HasAnyFlags(UhtFunctionExportFlags.VerseSuspends))
		{
			mismatchReason = isSuspends ?
				"the Verse function is <suspends> but the C++ function isn't a coroutine (FVerseResult or TVerseTask<>)" :
				"the C++ function is a coroutine (FVerseResult or TVerseTask<>) but the Verse function isn't <suspends>";
			return false;
		}

		// Like VNI (FFunctionInfo::bResultIsIncompleteType), only results that are incomplete types are returned in the last
		// argument.  A verse_callable function returns void and a native_callable function returns EVerseNativeCallResult (see
		// UhtFunction.VerseIncompleteResultArgument).  A complete result is the return value, so a trailing reference argument
		// of a function with a complete result is a parameter and doesn't match.
		ReadOnlySpan<UhtProperty> functionParameters = function.ParameterProperties.Span;
		UhtProperty? functionReturn = function.ReturnProperty;
		if (HasIncompleteResultArgument)
		{
			// The function either returns EVerseNativeCallResult or, for verse_callable functions, void.  This mirrors
			// UhtFunction.VerseIncompleteResultArgument, which can't be used since the function hasn't been bound yet.
			bool isNativeCallResult = function.Session.IsIncompleteReturn(functionReturn);
			bool isVoidResult = functionReturn == null && function.FunctionExportFlags.HasAnyFlags(UhtFunctionExportFlags.VerseCallable);
			if (functionParameters.IsEmpty || !(isNativeCallResult || (isVoidResult && functionParameters[^1].RefQualifier == UhtPropertyRefQualifier.NonConstRef)))
			{
				mismatchReason = isNativeCallResult ?
					"the C++ function returns EVerseNativeCallResult but doesn't have an argument for the result" :
					$"the result of the Verse function is an incomplete type ({ReturnProperty}), so the C++ function must take the result as a last argument passed by non-const reference";
				return false;
			}
			functionReturn = functionParameters[^1];
			functionParameters = functionParameters[..^1];

			// The result must be writable by the function
			if (functionReturn.RefQualifier != UhtPropertyRefQualifier.NonConstRef)
			{
				mismatchReason = $"the C++ function returns EVerseNativeCallResult but the result argument ('{functionReturn.SourceName}') isn't passed by non-const reference";
				return false;
			}
		}

		// Parameters, where tuple patterns are flattened into their elements
		IReadOnlyList<UhtVerseParameter> cppParameters = CppParameters;
		if (functionParameters.Length != cppParameters.Count)
		{
			mismatchReason = $"the Verse function has {cppParameters.Count} parameter(s) but the C++ function has {functionParameters.Length}";
			return false;
		}
		for (int index = 0; index < cppParameters.Count; index++)
		{
			UhtVerseProperty? verseProperty = cppParameters[index].Property;
			if (verseProperty == null || !verseProperty.IsExpectedProperty(functionParameters[index]))
			{
				mismatchReason = $"parameter {index + 1} ('{functionParameters[index].SourceName}') of the C++ function doesn't match the Verse type {verseProperty}";
				return false;
			}

			// Like VNI (FNativeInterfaceWriter::WriteParamStr), Verse parameters are passed by value or by const reference.  Only
			// the result of an incomplete type is passed by non-const reference.
			if (functionParameters[index].RefQualifier == UhtPropertyRefQualifier.NonConstRef)
			{
				mismatchReason = $"parameter {index + 1} ('{functionParameters[index].SourceName}') of the C++ function is passed by non-const reference, which a Verse parameter can't be";
				return false;
			}
		}

		// Return value, which is an option for failable functions
		bool isDecides = Effects.HasAnyFlags(UhtVerseEffects.Decides);
		if (ReturnProperty == null && !isDecides)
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
			UhtVerseProperty expectedReturn = ReturnProperty == null ?
				new UhtVerseOptionalProperty(this, new UhtVerseBuiltInEnumProperty(this, true)) :
				isDecides ? new UhtVerseOptionalProperty(ReturnProperty.OuterType, ReturnProperty) : ReturnProperty;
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

		// The compiler rewrites an extension method (lhs).Name(rhs) as operator'.Name'(lhs, (...rhs)), so it has two parameters:
		// the receiver and a pattern grouping the other parameters.  Like any pattern, an empty group is the empty tuple and a
		// group of one parameter is that parameter, i.e. operator'.GetAngle'(:rotation,:tuple()),
		// operator'.ApplyPitch'(:rotation,:float), and operator'.F'(:rotation,:tuple(int,float)).
		IReadOnlyList<UhtVerseParameter> decoratedParameters = baseFunction.Receiver != null ?
			[baseFunction.Receiver, new UhtVerseParameter { Elements = [.. baseFunction.Parameters] }] :
			baseFunction.Parameters;

		// The parameters of a function are a tuple, so if the only parameter is a tuple pattern, the elements of the pattern
		// are the parameters, i.e. F((A:int, B:int)) is F(:int,:int)
		if (decoratedParameters.Count == 1 && decoratedParameters[0].Ungrouped.Elements is { } onlyParameterElements)
		{
			decoratedParameters = onlyParameterElements;
		}

		// Only decorate the name with the parameters if it has any
		if (decoratedParameters.Count > 0)
		{
			bool qualifyParams = flags.HasAnyFlags(UhtVerseFunctionStringFlags.QualifiedParams);

			// Like CTupleType::AsParamsCode with WithColon set, each parameter is printed as ":type".  An explicit type
			// parameter (i.e. base_type:type) has the type variable as its type.  Type variables declared by where clauses
			// in a parameter (i.e. Result:t where t:type) are removed from the parameter and listed after the parameters.
			List<string> typeVariables = [];
			List<(string? NamedName, string Type, bool HasDefault, UhtVerseParameter? Pattern)> parameterTypes = [];
			int unnamedParameterIndex = 0;

			// Names of the explicit type parameters in tuple patterns, which are printed as their type variable
			Dictionary<UhtVerseParameter, string> patternTypeParameterNames = [];

			// Like the compiler (GenerateUnnamedParamName), unnamed parameters are named __dupe___unnamed_parameter_N where
			// N counts the unnamed parameters in declaration order, including the elements of tuple patterns.  The name is
			// only visible for explicit type parameters.
			string GetParameterName(UhtVerseParameter parameter) => parameter.Name ?? $"__dupe___unnamed_parameter_{unnamedParameterIndex++}";

			// The where clause of a parameter is analyzed before the parameter, so its type variables precede the type
			// variable of an explicit type parameter, i.e. (:subtype(t) where t:type) lists t before the parameter.
			// Returns true if the parameter is an explicit type parameter.
			bool CollectTypeVariables(UhtVerseTypeParts typeParts, string parameterName)
			{
				if (typeParts.TypeVariables != null)
				{
					foreach (UhtVerseWhereTypeVariable whereTypeVariable in typeParts.TypeVariables)
					{
						typeVariables.AddUnique(whereTypeVariable.Name.ToString(), StringComparer.Ordinal);
					}
				}
				if (typeParts.Type.Span.IsVerseTypeType())
				{
					typeVariables.AddUnique(parameterName, StringComparer.Ordinal);
					return true;
				}
				return false;
			}

			foreach (UhtVerseParameter groupedParameter in decoratedParameters)
			{
				// A single element pattern only groups the element, so (T:type) is the parameter T:type
				UhtVerseParameter leaf = groupedParameter.Ungrouped;

				// Tuple patterns are printed as a tuple of their elements, i.e. (?X:int=1, ?Y:int=1) is tuple(?X:int = ...,?Y:int = ...).
				// A pattern isn't a parameter itself, but its elements are analyzed as parameters in declaration order.
				if (leaf.Elements != null)
				{
					foreach (UhtVerseParameter element in leaf.LeafParameters)
					{
						string elementName = GetParameterName(element);
						if (CollectTypeVariables(new UhtVerseTypeParts(element.Type?.Text.ToString() ?? String.Empty), elementName))
						{
							patternTypeParameterNames[element] = elementName;
						}
					}
					parameterTypes.Add((null, String.Empty, false, leaf));
					continue;
				}

				string parameterName = GetParameterName(leaf);
				string typeText = leaf.Type?.Text.ToString() ?? String.Empty;
				UhtVerseTypeParts typeParts = new(typeText);
				if (CollectTypeVariables(typeParts, parameterName))
				{
					parameterTypes.Add((null, parameterName, false, null));
				}
				else if (decoratedParameters.Count == 1 && !leaf.IsNamed && TryGetTupleElements(typeParts.Type.ToString(), out List<string>? tupleElements))
				{
					// The parameters of a function are a tuple, so if the only parameter has a tuple type, the elements of the tuple
					// are the parameters, i.e. SumTwoTuple(X:tuple(int, int)) is SumTwoTuple(:int,:int)
					foreach (string tupleElement in tupleElements)
					{
						parameterTypes.Add((null, tupleElement, false, null));
					}
				}
				else
				{
					// Named parameters keep their name and note if they have a default (CNamedType::AsCodeRecursive)
					parameterTypes.Add((leaf.IsNamed ? leaf.Name : null, typeParts.Type.ToString(), leaf.DefaultValue != null, null));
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
				(string? namedName, string type, bool hasDefault, UhtVerseParameter? pattern) = parameterTypes[index];
				if (pattern != null)
				{
					AppendPatternTypeCode(builder, pattern, qualifyParams ? baseFunction : null, typeVariableNames, patternTypeParameterNames);
				}
				else if (namedName != null)
				{
					// Like CNamedType::AsCodeRecursive, i.e. ?Duration:float = ...  The elements of the parameter list have a
					// list precedence, so the named type isn't parenthesized.
					builder.Append($"?{namedName}:");
					AppendTypeCode(builder, CanonicalizeTypeText(type, DefinitionPrecedence), qualifyParams ? baseFunction : null, typeVariableNames);
					if (hasDefault)
					{
						builder.Append(" = ...");
					}
				}
				else
				{
					AppendTypeCode(builder, CanonicalizeTypeText(type, ListPrecedence), qualifyParams ? baseFunction : null, typeVariableNames);
				}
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
	/// Append the type of a tuple pattern parameter, which is a tuple of the types of its elements, i.e. (X:int, (Y:int,
	/// ?Z:int=0)) is tuple(int,tuple(int,?Z:int = ...)).  Like CTupleType::AsCodeRecursive, the elements have a list
	/// precedence, so named elements (CNamedType) aren't parenthesized.
	/// </summary>
	private void AppendPatternTypeCode(StringBuilder builder, UhtVerseParameter pattern, UhtVerseType? qualifyingScope, IReadOnlyDictionary<string, string> typeVariableNames,
		IReadOnlyDictionary<UhtVerseParameter, string> typeParameterNames)
	{
		builder.Append("tuple(");
		UhtFirstAppend firstAppend = new(builder);
		foreach (UhtVerseParameter groupedElement in pattern.Elements!)
		{
			firstAppend.AppendNotFirst(",");
			UhtVerseParameter element = groupedElement.Ungrouped;
			if (element.Elements != null)
			{
				AppendPatternTypeCode(builder, element, qualifyingScope, typeVariableNames, typeParameterNames);
				continue;
			}

			// Like a parameter, an explicit type parameter in a pattern has its type variable as its type
			if (typeParameterNames.TryGetValue(element, out string? typeParameterName))
			{
				builder.Append(typeParameterName);
				continue;
			}

			string type = new UhtVerseTypeParts(element.Type?.Text.ToString() ?? String.Empty).Type.ToString();
			if (element.IsNamed && element.Name != null)
			{
				builder.Append($"?{element.Name}:");
				AppendTypeCode(builder, CanonicalizeTypeText(type, DefinitionPrecedence), qualifyingScope, typeVariableNames);
				if (element.DefaultValue != null)
				{
					builder.Append(" = ...");
				}
			}
			else
			{
				AppendTypeCode(builder, CanonicalizeTypeText(type, ListPrecedence), qualifyingScope, typeVariableNames);
			}
		}
		builder.Append(')');
	}

	/// <summary>
	/// Get the element types of a tuple type, i.e. "int" and "float" for "tuple(int, float)"
	/// </summary>
	/// <param name="typeText">Source text of the type</param>
	/// <param name="elements">Source text of the element types</param>
	/// <returns>True if the type is a tuple with at least one element</returns>
	private static bool TryGetTupleElements(string typeText, [NotNullWhen(true)] out List<string>? elements)
	{
		elements = null;
		ReadOnlySpan<char> text = typeText.AsSpan().Trim();
		if (!text.StartsWith("tuple", StringComparison.Ordinal))
		{
			return false;
		}
		ReadOnlySpan<char> arguments = text[5..].TrimStart();
		if (arguments.Length < 2 || arguments[0] != '(' || FindClosingBracket(arguments.ToString(), 0) != arguments.Length - 1)
		{
			return false;
		}

		List<string> found = [];
		SplitTopLevel(arguments[1..^1], ',', element =>
		{
			if (!element.Trim().IsEmpty)
			{
				found.Add(element.Trim().ToString());
			}
		});
		if (found.Count == 0)
		{
			return false;
		}
		elements = found;
		return true;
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
	/// Named parameters keep their name since it is callback of the type, and a default value is printed as "..."
	/// (?Name:type = ...).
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
		if (!parameter.StartsWith('?'))
		{
			return type.ToString();
		}
		return defaultIndex >= 0 ? $"{parameter[..colonIndex].Trim()}:{type} = ..." : $"{parameter[..colonIndex].Trim()}:{type}";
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
			builder.Append($" receiver=({Receiver})");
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
				builder.Append($" effect{specifier}");
			}
		}
		if (ReturnType != null)
		{
			builder.Append($" returns={ReturnType.Value.Text}");
		}
		if (Body == null)
		{
			builder.Append(" nobody");
		}
	}
}
