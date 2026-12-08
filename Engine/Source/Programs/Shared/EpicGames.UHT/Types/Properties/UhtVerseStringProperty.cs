// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.Text;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Types
{

	/// <summary>
	/// FVerseStringProperty
	/// </summary>
	[UnrealHeaderTool]
	[UhtEngineClass(Name = "VerseStringProperty")]
	public partial class UhtVerseStringProperty : UhtProperty
	{

		/// <summary>
		/// Defines the type of embedded character type.  Currently only u8 is used.
		/// </summary>
		[UhtElement]
		public UhtProperty CharTypeProperty { get; init; }

		/// <inheritdoc/>
		public override string EngineClassName => "VerseStringProperty";

		/// <inheritdoc/>
		protected override string CppTypeText => "FVerseString";

		/// <inheritdoc/>
		protected override string PGetMacroText => "PROPERTY";

		/// <inheritdoc/>
		protected override UhtPGetArgumentType PGetTypeArgument => UhtPGetArgumentType.EngineClass;

		/// <inheritdoc/>
		protected override string CodeGenParamsStruct => "FVerseStringPropertyParams";

		/// <inheritdoc/>
		protected override string CodeGenParamsFlags => "UECodeGen_Private::EPropertyGenFlags::VerseString";

		/// <summary>
		/// Construct a new property
		/// </summary>
		/// <param name="propertySettings">Property settings</param>
		public UhtVerseStringProperty(UhtPropertySettings propertySettings) : base(propertySettings)
		{
			PropertyCaps |= UhtPropertyCaps.SupportsVerse;
			UhtPropertySettings charTypePropertySettings = new();
			charTypePropertySettings.Reset(this, 0, PropertyCategory, 0);
			charTypePropertySettings.SourceName = propertySettings.SourceName;
			CharTypeProperty = new UhtByteProperty(charTypePropertySettings);
			CharTypeProperty.PropertyCaps |= UhtPropertyCaps.SupportsVerse; // needed so we don't generate errors
		}

		/// <inheritdoc/>
		public override bool TryFormat(Span<char> destination, out int charsWritten, UhtPropertyTextType textType, bool isTemplateArgument = false)

		{
			return textType == UhtPropertyTextType.VerseMangledType
				? destination.TryWrite($"[]char", out charsWritten)
				: base.TryFormat(destination, out charsWritten, textType, isTemplateArgument);
		}

		/// <inheritdoc/>
		protected override bool NeedsGCBarrierWhenPassedToFunctionInternal()
		{
			return CharTypeProperty.NeedsGCBarrierWhenPassedToFunction();
		}

		/// <inheritdoc/>
		public override void Validate(UhtStruct outerStruct, UhtProperty outermostProperty, UhtValidationOptions options)
		{
			base.Validate(outerStruct, outermostProperty, options);
			CharTypeProperty.Validate(outerStruct, outermostProperty, options);
		}

		/// <inheritdoc/>
		public override bool ScanForInstancedReferenced(bool deepScan)
		{
			return CharTypeProperty.ScanForInstancedReferenced(deepScan);
		}

		///<inheritdoc/>
		public override bool IsAllowedInOptionalClass([NotNullWhen(false)] out string? propPath)
		{
			return CharTypeProperty.IsAllowedInOptionalClass(out propPath);
		}

		/// <inheritdoc/>
		public override IEnumerable<UhtType> EnumerateReferencedTypes()
		{
			foreach (UhtType type in CharTypeProperty.EnumerateReferencedTypes())
			{
				yield return type;
			}
		}

		/// <inheritdoc/>
		public override StringBuilder AppendNullConstructorArg(StringBuilder builder, bool isInitializer)
		{
			builder.AppendPropertyText(this, UhtPropertyTextType.Construction).Append("()");
			return builder;
		}

		/// <inheritdoc/>
		public override IEnumerable<UhtChildProperty> EnumerateChildProperties(UhtCppIdentifier identifier, UhtChildPropertyOrder order)
		{
			yield return new(CharTypeProperty, identifier.AppendSuffix("_Inner"));
		}

		/// <inheritdoc/>
		public override void CollectHeaders(UhtHeaders headers, UhtPropertyHeaderMode mode)
		{
			base.CollectHeaders(headers, mode);
			CharTypeProperty.CollectHeaders(headers, mode);
			headers.VerseStringProperty = true;
		}

		/// <inheritdoc/>
		public override void AppendObjectHashes(StringBuilder builder, int startingLength, IUhtPropertyMemberContext context)
		{
			CharTypeProperty.AppendObjectHashes(builder, startingLength, context);
		}

		/// <inheritdoc/>
		public override bool SanitizeDefaultValue(IUhtTokenReader defaultValueReader, StringBuilder innerDefaultValue)
		{
			return false;
		}

		/// <inheritdoc/>
		public override bool IsSameType(UhtProperty other)
		{
			if (other is UhtVerseStringProperty otherString)
			{
				return CharTypeProperty.IsSameType(otherString.CharTypeProperty);
			}
			return false;
		}

		[UhtPropertyType(Keyword = "verse::string", Options = UhtPropertyTypeOptions.Simple | UhtPropertyTypeOptions.Immediate)]
		[UhtPropertyType(Keyword = "FVerseString", Options = UhtPropertyTypeOptions.Simple | UhtPropertyTypeOptions.Immediate)]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtVerseStringProperty? VerseStringProperty(UhtPropertyResolveArgs args)
		{
			return new UhtVerseStringProperty(args.PropertySettings);
		}
	}
}
