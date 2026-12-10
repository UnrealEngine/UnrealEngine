// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics.CodeAnalysis;
using System.Text;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Types
{

	/// <summary>
	/// FVerseValueProperty
	/// </summary>
	[UnrealHeaderTool]
	[UhtEngineClass(Name = "VerseValueProperty")]
	public partial class UhtVerseValueProperty : UhtProperty
	{
		/// <inheritdoc/>
		// Note that this is a type alias which resolves differently depending on which VM is being used for Verse
		public override string EngineClassName => "VerseValueProperty";

		/// <inheritdoc/>
		protected override string CppTypeText => "FVerseValue";

		/// <inheritdoc/>
		protected override string PGetMacroText => "VERSEVALUE";

		/// <inheritdoc/>
		protected override UhtPGetArgumentType PGetTypeArgument => UhtPGetArgumentType.None;

		/// <inheritdoc/>
		protected override string CodeGenParamsStruct => "FVerseValuePropertyParams";

		/// <inheritdoc/>
		protected override string CodeGenParamsFlags => "UECodeGen_Private::EPropertyGenFlags::VerseValue";

		/// <summary>
		/// Construct a new property
		/// </summary>
		/// <param name="propertySettings">Property settings</param>
		public UhtVerseValueProperty(UhtPropertySettings propertySettings) : base(propertySettings)
		{
			PropertyCaps |= UhtPropertyCaps.SupportsVerse;
		}

		/// <inheritdoc/>
		public override bool TryFormatText(Span<char> destination, out int charsWritten, UhtPropertyTextType textType, bool isTemplateArgument = false)

		{
			return textType == UhtPropertyTextType.VerseMangledType
				? destination.TryWrite($"any", out charsWritten)
				: base.TryFormatText(destination, out charsWritten, textType, isTemplateArgument);
		}

		/// <inheritdoc/>
		public override StringBuilder AppendNullConstructorArg(StringBuilder builder, bool isInitializer)
		{
			return builder.Append($"{TypeText.Construction}()");
		}

		/// <inheritdoc/>
		public override bool SanitizeDefaultValue(IUhtTokenReader defaultValueReader, StringBuilder innerDefaultValue)
		{
			return false;
		}

		/// <inheritdoc/>
		public override bool IsSameType(UhtProperty other)
		{
			return other is UhtVerseValueProperty;
		}

		/// <inheritdoc/>
		protected override void CollectHeadersInternal(UhtHeaders headers, UhtPropertyHeaderMode mode)
		{
			base.CollectHeadersInternal(headers, mode);
			headers.VerseValueProperty = true;
		}

		[UhtPropertyType(Keyword = "FVerseValue", Options = UhtPropertyTypeOptions.Simple | UhtPropertyTypeOptions.Immediate)]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtVerseValueProperty? VerseProperty(UhtPropertyResolveArgs args)
		{
			UhtVerseValueProperty property = new(args.PropertySettings);
			return property;
		}
	}
}
