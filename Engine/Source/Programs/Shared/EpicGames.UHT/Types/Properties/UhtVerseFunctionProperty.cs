// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Diagnostics.CodeAnalysis;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Parsers;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Types
{
	/// <summary>
	/// FVerseStringProperty
	/// </summary>
	[UnrealHeaderTool]
	[UhtEngineClass(Name = "VerseFunctionProperty", IsProperty = true)]
	public class UhtVerseFunctionProperty : UhtProperty
	{

		/// <summary>
		/// Delegate that represents the signature of the function
		/// </summary>
		public UhtFunction SignatureDelegate { get; internal set; }

		/// <inheritdoc/>
		public override string EngineClassName => "VerseFunctionProperty";

		/// <inheritdoc/>
		protected override string CppTypeText => "TVerseFunction";

		/// <inheritdoc/>
		protected override string PGetMacroText => "VERSEFUNCTION";

		/// <inheritdoc/>
		protected override UhtPGetArgumentType PGetTypeArgument => UhtPGetArgumentType.None;

		/// <inheritdoc/>
		protected override string CodeGenParamsStruct => "FVerseFunctionPropertyParams";

		/// <inheritdoc/>
		protected override string CodeGenParamsFlags => "UECodeGen_Private::EPropertyGenFlags::VerseFunction";

		/// <inheritdoc/>
		public override UhtVerseValueEmitMode VerseValueEmitMode => UhtVerseValueEmitMode.WithoutLegacy;

		/// <summary>
		/// Construct a new property
		/// </summary>
		/// <param name="propertySettings">Property settings</param>
		/// <param name="signatureDelegate">The delegate that represents the function signature</param>
		public UhtVerseFunctionProperty(UhtPropertySettings propertySettings, UhtFunction signatureDelegate) : base(propertySettings)
		{
			PropertyCaps |= UhtPropertyCaps.SupportsVerse;
			SignatureDelegate = signatureDelegate;
		}

		/// <summary>
		/// Construct a type from the cache
		/// </summary>
		/// <param name="reader">Reader</param>
		/// <param name="outer">Outer type</param>
		public UhtVerseFunctionProperty(UhtInputCacheReader reader, UhtType outer) : base(reader, outer)
		{
			SignatureDelegate = (reader.ReadType() as UhtFunction)!;
		}

		/// <summary>
		/// Write the output type
		/// </summary>
		/// <param name="writer"></param>
		public override void Write(UhtInputCacheWriter writer)
		{
			base.Write(writer);
			writer.WriteType(SignatureDelegate);
		}

		/// <inheritdoc/>
		protected override void ResolveChildren(UhtResolvePhase phase)
		{
			base.ResolveChildren(phase);
			SignatureDelegate.Resolve(phase);
		}

		/// <inheritdoc/>
		public override StringBuilder AppendText(StringBuilder builder, UhtPropertyTextType textType, bool isTemplateArgument)
		{
			switch (textType)
			{
				case UhtPropertyTextType.VerseMangledType:
					{
						builder.Append("tuple(");
						ReadOnlySpan<UhtType> parameterSpan = SignatureDelegate.ParameterProperties.Span;
						for (int index = 0; index < parameterSpan.Length; index++)
						{
							if (index != 0)
							{
								builder.Append(',');
							}
							UhtProperty argument = (UhtProperty)parameterSpan[index];
							builder.AppendPropertyText(argument, textType, false);
						}
						builder.Append(")->");
						UhtProperty? returnProperty = SignatureDelegate.ReturnProperty;
						if (returnProperty != null)
						{
							builder.AppendPropertyText(returnProperty, textType, false);
						}
						else
						{
							builder.Append("void");
						}
					}
					break;

				default:
					{
						builder.Append("TVerseFunction<");
						UhtProperty? returnProperty = SignatureDelegate.ReturnProperty;
						if (returnProperty != null)
						{
							builder.AppendPropertyText(returnProperty, textType, false);
						}
						else
						{
							builder.Append("void");
						}
						builder.Append('(');

						ReadOnlySpan<UhtType> parameterSpan = SignatureDelegate.ParameterProperties.Span;
						for (int index = 0; index < parameterSpan.Length; index++)
						{
							if (index != 0)
							{
								builder.Append(',');
							}
							UhtProperty argument = (UhtProperty)parameterSpan[index];
							builder.AppendPropertyText(argument, textType, false);
						}
						builder.Append(")>");
					}
					break;
			}
			return builder;
		}

		/// <inheritdoc/>
		protected override StringBuilder AppendParamsDefExtra(StringBuilder builder, IUhtPropertyMemberContext context, UhtCppIdentifier identifier)
		{
			return AppendParamsDefRef(builder, SignatureDelegate, UhtSingletonType.Registered);
		}

		/// <inheritdoc/>
		protected override StringBuilder AppendConstInitDefExtra(StringBuilder builder, IUhtPropertyMemberContext context, UhtCppIdentifier identifier)
		{
			return builder.Append($"{context.ConstInitSingletonRef(SignatureDelegate)}, ");
		}

		/// <inheritdoc/>
		public override bool ScanForInstancedReferenced(bool deepScan)
		{
			return true;
		}

		/// <inheritdoc/>
		public override void CollectReferencesInternal(IUhtReferenceCollector collector, bool addForwardDeclarations, bool isTemplateProperty)
		{
			base.CollectReferencesInternal(collector, addForwardDeclarations, isTemplateProperty);
			collector.AddObjectReference(SignatureDelegate, UhtSingletonType.Unregistered);
		}

		/// <inheritdoc/>
		public override StringBuilder AppendNullConstructorArg(StringBuilder builder, bool isInitializer)
		{
			builder.AppendPropertyText(this, UhtPropertyTextType.Construction).Append("()");
			return builder;
		}

		/// <inheritdoc/>
		public override void AppendObjectHashes(StringBuilder builder, int startingLength, IUhtPropertyMemberContext context)
		{
			// Disable for the immediate future since this causes an zero hash error
			//builder.AppendObjectHash(startingLength, this, context, SignatureDelegate);
		}

		/// <inheritdoc/>
		public override bool SanitizeDefaultValue(IUhtTokenReader defaultValueReader, StringBuilder innerDefaultValue)
		{
			return false;
		}

		/// <inheritdoc/>
		public override void UpdateAnonymousType(UhtType anonymousType)
		{
			UhtFunction? function = anonymousType as UhtFunction;
			if (function == null)
			{
				throw new UhtIceException("Attempt to update the signature delegate but the supplied type isn't a function");
			}
			SignatureDelegate = function;
		}

		/// <inheritdoc/>
		public override void CollectHeaders(UhtHeaders headers, UhtPropertyHeaderMode mode)
		{
			base.CollectHeaders(headers, mode);
			SignatureDelegate.CollectHeaders(headers, mode);
			headers.VerseFunctionProperty = true;
		}

		/// <inheritdoc/>
		public override bool IsSameType(UhtProperty other)
		{
			if (other is UhtVerseFunctionProperty otherFunction)
			{
				return SignatureDelegate == otherFunction.SignatureDelegate;
			}
			return false;
		}

		[UhtPropertyType(Keyword = "TVerseFunction", Options = UhtPropertyTypeOptions.Immediate)]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtVerseFunctionProperty? VerseFunctionProperty(UhtPropertyResolveArgs args)
		{
			if (!args.SkipExpectedType())
			{
				return null;
			}

			args.TokenReader.Require('<');
			UhtObject container = args.RootOuter;
			UhtPackage package = container.Package;
			UhtHeaderFile headerFile = container.HeaderFile;
			UhtFunction function = new(headerFile, headerFile.Session.GlobalNamespace, package, args.TokenReader.InputLine);
			//function.FunctionType = UhtFunctionType.Function;
			//function.FunctionFlags |= EFunctionFlags.Private;
			function.FunctionType = UhtFunctionType.Delegate;
			function.FunctionFlags |= EFunctionFlags.Private | EFunctionFlags.Delegate;
			function.VerseName = function.SourceName; // force IsVerseField to be true
			UhtFunctionParser.ParseAnonymousFunctionSignature(function, args.TokenReader);
			function.VerseName = function.SourceName; // update to include actual source name
			args.TokenReader.Require('>');

			UhtVerseFunctionProperty property = new(args.PropertySettings, function);
			container.HeaderFile.AnonymousTypes.Add(new(function, property));
			return property;
		}
	}
}
