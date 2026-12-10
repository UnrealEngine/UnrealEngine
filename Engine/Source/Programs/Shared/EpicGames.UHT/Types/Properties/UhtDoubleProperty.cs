// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics.CodeAnalysis;
using System.Globalization;
using System.Text;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Types
{

	/// <summary>
	/// FDoubleProperty
	/// </summary>
	[UnrealHeaderTool]
	[UhtEngineClass(Name = "DoubleProperty")]
	public partial class UhtDoubleProperty : UhtNumericProperty
	{
		/// <inheritdoc/>
		public override string EngineClassName => "DoubleProperty";

		/// <inheritdoc/>
		protected override string CppTypeText => "double";

		/// <inheritdoc/>
		protected override string CodeGenParamsStruct => "FDoublePropertyParams";

		/// <inheritdoc/>
		protected override string CodeGenParamsFlags => "UECodeGen_Private::EPropertyGenFlags::Double";

		/// <summary>
		/// Create new property
		/// </summary>
		/// <param name="propertySettings">Property settings</param>
		public UhtDoubleProperty(UhtPropertySettings propertySettings) : base(propertySettings)
		{
			PropertyCaps |= UhtPropertyCaps.IsParameterSupportedByBlueprint | UhtPropertyCaps.IsMemberSupportedByBlueprint | UhtPropertyCaps.SupportsRigVM | UhtPropertyCaps.SupportsVerse;
		}

		/// <inheritdoc/>
		public override bool TryFormatText(Span<char> destination, out int charsWritten, UhtPropertyTextType textType, bool isTemplateArgument = false)

		{
			return textType == UhtPropertyTextType.VerseMangledType
				? destination.TryWrite($"float", out charsWritten)
				: base.TryFormatText(destination, out charsWritten, textType, isTemplateArgument);
		}

		/// <inheritdoc/>
		public override bool SanitizeDefaultValue(IUhtTokenReader defaultValueReader, StringBuilder innerDefaultValue)
		{
			innerDefaultValue.AppendFormat(CultureInfo.InvariantCulture, "{0:F6}", defaultValueReader.GetConstFloatExpression());
			return true;
		}

		/// <inheritdoc/>
		public override bool IsSameType(UhtProperty other)
		{
			return other is UhtDoubleProperty;
		}

		#region Keyword
		[UhtPropertyType(Keyword = "double", Options = UhtPropertyTypeOptions.Simple | UhtPropertyTypeOptions.Immediate)]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtDoubleProperty? DoubleProperty(UhtPropertyResolveArgs args)
		{
			return new UhtDoubleProperty(args.PropertySettings);
		}
		#endregion
	}
}
