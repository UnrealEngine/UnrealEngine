// Copyright Epic Games, Inc. All Rights Reserved.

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
	[UhtEngineClass(Name = "IntProperty", IsProperty = true)]
	public class UhtIntProperty : UhtNumericProperty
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

		/// <summary>
		/// Construct a type from the cache
		/// </summary>
		/// <param name="reader">Reader</param>
		/// <param name="outer">Outer type</param>
		public UhtIntProperty(UhtInputCacheReader reader, UhtType outer) : base(reader, outer)
		{
			CppForm = (UhtIntCppForm)reader.ReadUInt8();
		}

		/// <summary>
		/// Write the output type
		/// </summary>
		/// <param name="writer"></param>
		public override void Write(UhtInputCacheWriter writer)
		{
			base.Write(writer);
			writer.WriteUInt8((byte)CppForm);
		}

		/// <inheritdoc/>
		public override StringBuilder AppendText(StringBuilder builder, UhtPropertyTextType textType, bool isTemplateArgument)
		{
			switch (textType)
			{
				case UhtPropertyTextType.VerseMangledType:
					if (CppForm == UhtIntCppForm.Utf32Char)
					{
						return builder.Append("char32");
					}
					else
					{
						return base.AppendText(builder, textType, isTemplateArgument);
					}

				default:
					return base.AppendText(builder, textType, isTemplateArgument);
			}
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
