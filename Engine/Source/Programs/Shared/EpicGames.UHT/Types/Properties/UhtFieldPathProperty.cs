// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics.CodeAnalysis;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Exporters.CodeGen;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Types
{
	/// <summary>
	/// FFieldPathProperty
	/// </summary>
	[UnrealHeaderTool]
	[UhtEngineClass(Name = "FieldPathProperty")]
	public partial class UhtFieldPathProperty : UhtProperty
	{
		/// <inheritdoc/>
		public override string EngineClassName => "FieldPathProperty";

		/// <inheritdoc/>
		protected override string CppTypeText => "TFieldPath";

		/// <inheritdoc/>
		protected override string PGetMacroText => "TFIELDPATH";

		/// <inheritdoc/>
		protected override UhtPGetArgumentType PGetTypeArgument => UhtPGetArgumentType.TypeText;

		/// <inheritdoc/>
		protected override string CodeGenParamsStruct => "FFieldPathPropertyParams";

		/// <inheritdoc/>
		protected override string CodeGenParamsFlags => "UECodeGen_Private::EPropertyGenFlags::FieldPath";

		/// <summary>
		/// Class name without the prefix
		/// </summary>
		[UhtElement]
		public string FieldClassName { get; set; }

		/// <summary>
		/// Construct new property
		/// </summary>
		/// <param name="propertySettings">Property settings</param>
		/// <param name="fieldClassName">Field class name</param>
		public UhtFieldPathProperty(UhtPropertySettings propertySettings, string fieldClassName) : base(propertySettings)
		{
			FieldClassName = fieldClassName;
			PropertyCaps |= UhtPropertyCaps.IsParameterSupportedByBlueprint | UhtPropertyCaps.IsMemberSupportedByBlueprint;
		}

		/// <inheritdoc/>
		public override void CollectReferencesInternal(IUhtReferenceCollector collector, bool addForwardDeclarations, bool isTemplateProperty)
		{
			base.CollectReferencesInternal(collector, addForwardDeclarations, isTemplateProperty);
			if (addForwardDeclarations)
			{
				collector.AddForwardDeclaration(null, $"class F{FieldClassName};");
			}
		}

		/// <inheritdoc/>
		public override bool TryFormatText(Span<char> destination, out int charsWritten, UhtPropertyTextType textType, bool isTemplateArgument = false)

		{
			return destination.TryWrite($"TFieldPath<F{FieldClassName}>", out charsWritten);
		}

		/// <inheritdoc/>
		protected override StringBuilder AppendParamsDefExtra(StringBuilder builder, IUhtPropertyMemberContext context, UhtCppIdentifier identifier)
		{
			return builder.Append($"&F{FieldClassName}::StaticClass, ");
		}

		/// <inheritdoc/>
		protected override StringBuilder AppendConstInitDefExtra(StringBuilder builder, IUhtPropertyMemberContext context, UhtCppIdentifier identifier)
		{
			return builder.Append($"UE_IF(IS_MONOLITHIC, &F{FieldClassName}::ConstInitClass, UTF8TEXT({FieldClassName.Utf8Literal})), ");
		}

		/// <inheritdoc/>
		public override StringBuilder AppendNullConstructorArg(StringBuilder builder, bool isInitializer)
		{
			builder.Append("nullptr");
			return builder;
		}

		/// <inheritdoc/>
		public override bool SanitizeDefaultValue(IUhtTokenReader defaultValueReader, StringBuilder innerDefaultValue)
		{
			return false;
		}

		/// <inheritdoc/>
		public override bool IsSameType(UhtProperty other)
		{
			if (other is UhtFieldPathProperty otherFieldPath)
			{
				return FieldClassName == otherFieldPath.FieldClassName;
			}
			return false;
		}

		#region Keyword
		[UhtPropertyType(Keyword = "TFieldPath", Options = UhtPropertyTypeOptions.Immediate)]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtFieldPathProperty? FieldPathProperty(UhtPropertyResolveArgs args)
		{
			using UhtMessageContext tokenContext = new("TFieldPath");
			UhtToken identifier = new();
			args.TokenReader
				.Require("TFieldPath")
				.Require('<')
				.RequireIdentifier((ref UhtToken token) => identifier = token)
				.Require('>');

			StringView fieldClassName = new(identifier.Value, 1);
			if (!args.Session.IsValidPropertyTypeName(fieldClassName))
			{
				throw new UhtException($"Undefined property type: {identifier.Value}");
			}
			return new UhtFieldPathProperty(args.PropertySettings, fieldClassName.ToString());
		}
		#endregion
	}
}
