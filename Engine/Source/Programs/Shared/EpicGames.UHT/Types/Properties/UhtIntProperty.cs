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
	/// FIntProperty
	/// </summary>
	[UnrealHeaderTool]
	[UhtEngineClass(Name = "IntProperty")]
	public partial class UhtIntProperty : UhtNumericProperty
	{
		/// <summary>
		/// The form that the integer was defined
		/// </summary>
		public enum UhtIntCppForm
		{

			/// <summary>
			/// int
			/// </summary>
			Int,

			/// <summary>
			/// UTF32CHAR
			/// </summary>
			Utf32Char,
		}

		/// <inheritdoc/>
		public override string EngineClassName => "IntProperty";

		/// <inheritdoc/>
		protected override string CppTypeText => CppForm == UhtIntCppForm.Utf32Char ? "UTF32CHAR" : "int32";

		/// <inheritdoc/>
		protected override string PGetMacroText => CppForm == UhtIntCppForm.Utf32Char ? "UTF32CHAR" : "PROPERTY";

		/// <inheritdoc/>
		protected override UhtPGetArgumentType PGetTypeArgument => CppForm == UhtIntCppForm.Utf32Char ? UhtPGetArgumentType.None : UhtPGetArgumentType.EngineClass;

		/// <inheritdoc/>
		protected override string CodeGenParamsStruct => "FIntPropertyParams";

		/// <inheritdoc/>
		protected override string CodeGenParamsFlags => "UECodeGen_Private::EPropertyGenFlags::Int";

		/// <summary>
		/// Form in which the int was specified
		/// </summary>
		[UhtElement]
		public UhtIntCppForm CppForm { get; init; } = UhtIntCppForm.Int;

		/// <summary>
		/// Construct new property
		/// </summary>
		/// <param name="propertySettings">Property settings</param>
		/// <param name="cppForm">Form the integer appears in code</param>
		public UhtIntProperty(UhtPropertySettings propertySettings, UhtIntCppForm cppForm = UhtIntCppForm.Int) : base(propertySettings)
		{
			CppForm = cppForm;
			PropertyCaps |= UhtPropertyCaps.CanExposeOnSpawn | UhtPropertyCaps.IsParameterSupportedByBlueprint | UhtPropertyCaps.IsMemberSupportedByBlueprint | UhtPropertyCaps.SupportsRigVM;
			if (cppForm == UhtIntCppForm.Utf32Char)
			{
				PropertyCaps |= UhtPropertyCaps.SupportsVerse;
			}
		}

		/// <inheritdoc/>
		public override bool TryFormatText(Span<char> destination, out int charsWritten, UhtPropertyTextType textType, bool isTemplateArgument = false)

		{
			return textType == UhtPropertyTextType.VerseMangledType && CppForm == UhtIntCppForm.Utf32Char
				? destination.TryWrite($"char32", out charsWritten)
				: base.TryFormatText(destination, out charsWritten, textType, isTemplateArgument);
		}

		/// <inheritdoc/>
		public override bool SanitizeDefaultValue(IUhtTokenReader defaultValueReader, StringBuilder innerDefaultValue)
		{
			innerDefaultValue.Append(defaultValueReader.GetConstIntExpression());
			return true;
		}

		/// <inheritdoc/>
		public override bool IsSameType(UhtProperty other)
		{
			return other is UhtIntProperty;
		}

		#region Keywords
		[UhtPropertyType(Keyword = "int32", Options = UhtPropertyTypeOptions.Simple | UhtPropertyTypeOptions.Immediate)]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtIntProperty? Int32Property(UhtPropertyResolveArgs args)
		{
			return new UhtIntProperty(args.PropertySettings);
		}

		[UhtPropertyType(Keyword = "int", Options = UhtPropertyTypeOptions.Simple | UhtPropertyTypeOptions.Immediate)]
		[UhtPropertyType(Keyword = "signed", Options = UhtPropertyTypeOptions.Simple | UhtPropertyTypeOptions.Immediate)]
		[UhtPropertyType(Keyword = "signed int", Options = UhtPropertyTypeOptions.Simple | UhtPropertyTypeOptions.Immediate)]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtIntProperty? IntProperty(UhtPropertyResolveArgs args)
		{
			return new UhtIntProperty(args.PropertySettings);
		}

		[UhtPropertyType(Keyword = "verse::char32", Options = UhtPropertyTypeOptions.Simple | UhtPropertyTypeOptions.Immediate)]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtIntProperty? VerseChar32Property(UhtPropertyResolveArgs args)
		{
			return new UhtIntProperty(args.PropertySettings, UhtIntCppForm.Utf32Char);
		}
		#endregion
	}
}
