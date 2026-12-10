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
	/// FVCellProperty
	/// </summary>
	[UnrealHeaderTool]
	[UhtEngineClass(Name = "VerseCellProperty")]
	public partial class UhtVerseCellProperty : UhtProperty
	{
		/// <inheritdoc/>
		public override string EngineClassName => "VCellProperty";

		/// <inheritdoc/>
		protected override string CppTypeText => "Verse::TWriteBarrier";

		/// <inheritdoc/>
		protected override string PGetMacroText => "PROPERTY";

		/// <inheritdoc/>
		protected override UhtPGetArgumentType PGetTypeArgument => UhtPGetArgumentType.EngineClass;

		/// <inheritdoc/>
		protected override string CodeGenParamsStruct => "FVerseValuePropertyParams";

		/// <inheritdoc/>
		protected override string CodeGenParamsFlags => "UECodeGen_Private::EPropertyGenFlags::VerseCell";

		/// <summary>
		/// Referenced VCell type
		/// </summary>
		[UhtElement]
		public string Cell { get; set; }

		/// <summary>
		/// Construct a new property
		/// </summary>
		/// <param name="propertySettings">Property settings</param>
		/// <param name="type">Referenced VCell type</param>
		public UhtVerseCellProperty(UhtPropertySettings propertySettings, string type) : base(propertySettings)
		{
			Cell = type;
		}

		/// <inheritdoc/>
		public override bool TryFormat(Span<char> destination, out int charsWritten, UhtPropertyTextType textType, bool isTemplateArgument = false)

		{
			return destination.TryWrite($"Verse::TWriteBarrier<{Cell}>", out charsWritten);
		}

		/// <inheritdoc/>
		public override StringBuilder AppendNullConstructorArg(StringBuilder builder, bool isInitializer)
		{
			return builder.Append($"{this.TypeText.Construction}()");
		}

		/// <inheritdoc/>
		public override bool SanitizeDefaultValue(IUhtTokenReader defaultValueReader, StringBuilder innerDefaultValue)
		{
			return false;
		}

		/// <inheritdoc/>
		public override bool IsSameType(UhtProperty other)
		{
			return other is UhtVerseCellProperty;
		}

		[UhtPropertyType(Keyword = "Verse::TWriteBarrier", Options = UhtPropertyTypeOptions.Immediate)]
		[UhtPropertyType(Keyword = "TWriteBarrier", Options = UhtPropertyTypeOptions.Immediate)]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtVerseCellProperty? VerseProperty(UhtPropertyResolveArgs args)
		{
			if (args.PropertySettings.PropertyCategory != UhtPropertyCategory.Member)
			{
				args.TokenReader.LogError("TWriteBarrier properties cannot be used as function parameters or returns");
			}

			if (!args.SkipExpectedType())
			{
				return null;
			}

			UhtToken identifier = new();
			args.TokenReader
				.Require("<")
				.OptionalNamespace("Verse")
				.RequireIdentifier((ref UhtToken token) => { identifier = token; })
				.Require(">");

			UhtVerseCellProperty property = new(args.PropertySettings, identifier.ToString());
			return property;
		}
	}
}
