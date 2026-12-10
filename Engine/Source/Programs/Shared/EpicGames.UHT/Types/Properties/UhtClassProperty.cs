// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Types
{
	/// <summary>
	/// FClassProperty
	/// </summary>
	[UnrealHeaderTool]
	[UhtEngineClass(Name = "ClassProperty")]
	public partial class UhtClassProperty : UhtObjectProperty
	{
		/// <inheritdoc/>
		public override string EngineClassName => "ClassProperty";

		/// <summary>
		/// Construct a new property
		/// </summary>
		/// <param name="propertySettings">Property settings</param>
		/// <param name="cppForm">Source code form of the property</param>
		/// <param name="referencedClass">Referenced class</param>
		/// <param name="extraFlags">Extra flags to apply to the property.</param>
		public UhtClassProperty(UhtPropertySettings propertySettings, UhtObjectCppForm cppForm, UhtClass referencedClass, EPropertyFlags extraFlags = EPropertyFlags.None)
			: this(new UhtNoValidateConstruct { }, propertySettings, cppForm, referencedClass, extraFlags)
		{
			if (!cppForm.IsValidForClassProperty())
			{
				throw new UhtIceException($"Improper UhtObjectCppForm.{cppForm} for an UhtClassProperty");
			}
		}

		/// <summary>
		/// Construct a new property
		/// </summary>
		/// <param name="_">Avoid validation</param>
		/// <param name="propertySettings">Property settings</param>
		/// <param name="cppForm">Source code form of the property</param>
		/// <param name="referencedClass">Referenced class</param>
		/// <param name="extraFlags">Extra flags to apply to the property.</param>
		protected UhtClassProperty(UhtNoValidateConstruct _, UhtPropertySettings propertySettings, UhtObjectCppForm cppForm, UhtClass referencedClass, EPropertyFlags extraFlags)
			: base(_, propertySettings, cppForm, referencedClass, extraFlags)
		{
			PropertyCaps |= UhtPropertyCaps.CanHaveConfig;
			PropertyCaps &= ~(UhtPropertyCaps.CanBeInstanced);
		}

		/// <inheritdoc/>
		public override void CollectReferencesInternal(IUhtReferenceCollector collector, bool addForwardDeclarations, bool isTemplateProperty)
		{
			base.CollectReferencesInternal(collector, addForwardDeclarations, isTemplateProperty);
			if (addForwardDeclarations && MetaClass != null)
			{
				collector.AddForwardDeclaration(MetaClass);
			}
		}

		/// <inheritdoc/>
		protected override void CollectHeadersInternal(UhtHeaders headers, UhtPropertyHeaderMode mode)
		{
			if (mode.HasAnyFlags(UhtPropertyHeaderMode.ClassPropertyClassReferences) && RootProperty == this)
			{
				headers.ReferencedHeaders.Add(Class.HeaderFile);
			}
			base.CollectHeadersInternal(headers, mode);
		}

		/// <inheritdoc/>
		public override bool TryFormatText(Span<char> destination, out int charsWritten, UhtPropertyTextType textType, bool isTemplateArgument = false)
		{
			switch (textType)
			{
				case UhtPropertyTextType.EventParameterMember:
				case UhtPropertyTextType.EventParameterFunctionMember:
					return CppForm != UhtObjectCppForm.NativeClass
						? TryFormatTemplateType(destination, out charsWritten)
						: destination.TryWrite($"UClass*", out charsWritten);

				case UhtPropertyTextType.FunctionThunkRetVal:
					{
						string constPrefix = PropertyFlags.HasAnyFlags(EPropertyFlags.ConstParm) ? "const " : "";
						return CppForm != UhtObjectCppForm.NativeClass
							? destination.TryWrite($"{constPrefix}{TemplateTypeText}", out charsWritten)
							: destination.TryWrite($"{constPrefix}UClass*", out charsWritten);
					}

				case UhtPropertyTextType.FunctionThunkParameterArgType:
				case UhtPropertyTextType.VerseFunctionThunkParameterArgType:
					return (PropertyFlags.HasAnyFlags(EPropertyFlags.OutParm) && CppForm != UhtObjectCppForm.NativeClass) || isTemplateArgument
						? TryFormatTemplateType(destination, out charsWritten)
						: destination.TryWrite($"{Class.Namespace.FullSourceName}{Class.SourceName}", out charsWritten);

				case UhtPropertyTextType.FunctionThunkParameterArrayType:
					return TryFormatTemplateType(destination, out charsWritten);

				case UhtPropertyTextType.VerseMangledType:
					return TryFormatVerseMangledType(destination, out charsWritten, ReferencedClass, isTemplateArgument);

				default:
					return TryFormatTemplateType(destination, out charsWritten);
			}
		}

		/// <inheritdoc/>
		protected override StringBuilder AppendParamsDefExtra(StringBuilder builder, IUhtPropertyMemberContext context, UhtCppIdentifier identifier)
		{
			AppendParamsDefRef(builder, Class, UhtSingletonType.Unregistered);
			AppendParamsDefRef(builder, MetaClass, UhtSingletonType.Unregistered);
			return builder;
		}

		/// <inheritdoc/>
		protected override StringBuilder AppendConstInitDefExtra(StringBuilder builder, IUhtPropertyMemberContext context, UhtCppIdentifier identifier)
		{
			return builder.Append($"{context.ConstInitSingletonRef(Class)}, {context.ConstInitSingletonRef(MetaClass)}, ");
		}

		/// <inheritdoc/>
		public override void Validate(UhtStruct outerStruct, UhtProperty outermostProperty, UhtValidationOptions options)
		{
			base.Validate(outerStruct, outermostProperty, options);

			// UFunctions with a smart pointer as input parameter wont compile anyway, because of missing P_GET_... macro.
			// UFunctions with a smart pointer as return type will crash when called via blueprint, because they are not supported in VM.
			if (!options.HasAnyFlags(UhtValidationOptions.IsKey) && PropertyCategory != UhtPropertyCategory.Member && CppForm == UhtObjectCppForm.TObjectPtrClass)
			{
				outerStruct.LogError("UFunctions cannot take a TObjectPtr as a function parameter or return value.");
			}
		}
	}
}
