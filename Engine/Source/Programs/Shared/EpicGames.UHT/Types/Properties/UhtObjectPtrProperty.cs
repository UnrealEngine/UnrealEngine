// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Diagnostics.CodeAnalysis;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Types
{
	/// <summary>
	/// FObjectPtrProperty
	/// </summary>
	[UnrealHeaderTool]
	[UhtEngineClass(Name = "ObjectPtrProperty", IsProperty = true)]
	public class UhtObjectPtrProperty : UhtObjectProperty
	{
		/// <inheritdoc/>
		public override string EngineClassName => "ObjectProperty";

		/// <inheritdoc/>
		protected override string CppTypeText => "ObjectPtr";

		/// <inheritdoc/>
		protected override string PGetMacroText => "OBJECTPTR";

		/// <inheritdoc/>
		protected override UhtPGetArgumentType PGetTypeArgument => UhtPGetArgumentType.TypeText;

		/// <summary>
		/// Construct a new property
		/// </summary>
		/// <param name="propertySettings">Property settings</param>
		/// <param name="classObj">Referenced class</param>
		/// <param name="extraFlags">Extra property flags to apply</param>
		public UhtObjectPtrProperty(UhtPropertySettings propertySettings, UhtClass classObj, EPropertyFlags extraFlags = EPropertyFlags.None)
			: base(propertySettings, classObj)
		{
			PropertyFlags |= extraFlags | EPropertyFlags.TObjectPtr | EPropertyFlags.UObjectWrapper;
			PropertyCaps |= UhtPropertyCaps.PassCppArgsByRef;
		}

		/// <inheritdoc/>
		public override StringBuilder AppendText(StringBuilder builder, UhtPropertyTextType textType, bool isTemplateArgument)
		{
			switch (textType)
			{
				case UhtPropertyTextType.GetterSetterArg:
					if (isTemplateArgument)
					{
						builder.Append("TObjectPtr<").Append(Class.SourceName).Append('>');
					}
					else
					{
						builder.Append(Class.SourceName).Append('*');
					}
					break;

				case UhtPropertyTextType.FunctionThunkRetVal:
					if (PropertyFlags.HasAnyFlags(EPropertyFlags.ConstParm))
					{
						builder.Append("const ");
					}
					builder.Append("TObjectPtr<").Append(Class.SourceName).Append('>');
					break;

				case UhtPropertyTextType.VerseMangledType:
					AppendVerseMangledType(builder, Class);
					break;

				default:
					builder.Append("TObjectPtr<").Append(Class.SourceName).Append('>');
					break;
			}
			return builder;
		}

		/// <inheritdoc/>
		public override StringBuilder AppendMemberDecl(StringBuilder builder, IUhtPropertyMemberContext context, string name, string nameSuffix, int tabs)
		{
			return AppendMemberDecl(builder, context, name, nameSuffix, tabs, "FObjectPropertyParams");
		}

		/// <inheritdoc/>
		public override StringBuilder AppendMemberDef(StringBuilder builder, IUhtPropertyMemberContext context, string name, string nameSuffix, string? offset, int tabs)
		{
			AppendMemberDefStart(builder, context, name, nameSuffix, offset, tabs, "FObjectPropertyParams", "UECodeGen_Private::EPropertyGenFlags::Object | UECodeGen_Private::EPropertyGenFlags::ObjectPtr");
			AppendMemberDefRef(builder, context, Class, false);
			AppendMemberDefEnd(builder, context, name, nameSuffix);
			return builder;
		}

		/// <inheritdoc/>
		public override void Validate(UhtStruct outerStruct, UhtProperty outermostProperty, UhtValidationOptions options)
		{
			base.Validate(outerStruct, outermostProperty, options);

			// UFunctions with a smart pointer as input parameter wont compile anyway, because of missing P_GET_... macro.
			// UFunctions with a smart pointer as return type will crash when called via blueprint, because they are not supported in VM.
			if (PropertyCategory != UhtPropertyCategory.Member)
			{
				// At this point, allow this to appear in TMap keys in the UPlayerMappableInputConfig class
				if (!options.HasAnyFlags(UhtValidationOptions.IsKey) ||
					!outerStruct.SourceName.Equals("GetMappingContexts", StringComparison.Ordinal) ||
					outerStruct.Outer == null ||
					!outerStruct.Outer.SourceName.Equals("UPlayerMappableInputConfig", StringComparison.Ordinal))
				{
					outerStruct.LogError("UFunctions cannot take a TObjectPtr as a function parameter or return value.");
				}
			}
		}

		/// <inheritdoc/>
		protected override void ValidateMember(UhtStruct structObj, UhtValidationOptions options)
		{
			base.ValidateMember(structObj, options);
			if(Class.NativeInterface != null)
			{
				this.LogError($"UPROPERTY pointers cannot be interfaces - did you mean TScriptInterface<{Class.SourceName}>?");
			}
		}

		#region Keyword
		[UhtPropertyType(Keyword = "TObjectPtr")]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtProperty? ObjectPtrProperty(UhtPropertyResolveArgs args)
		{
			return ObjectTypeProperty(args, UhtObjectCppForm.Native);
		}

		[UhtPropertyType(Keyword = "verse::subtype")]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtProperty? VerseSubTypeProperty(UhtPropertyResolveArgs args)
		{
			return ObjectTypeProperty(args, UhtObjectCppForm.VerseSubtype);
		}

		[UhtPropertyType(Keyword = "verse::castable_subtype")]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtProperty? VerseCastableSubtypeProperty(UhtPropertyResolveArgs args)
		{
			return ObjectTypeProperty(args, UhtObjectCppForm.VerseCastableSubtype);
		}

		[UhtPropertyType(Keyword = "verse::type", Options = UhtPropertyTypeOptions.Simple)]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtProperty? VerseTypeProperty(UhtPropertyResolveArgs args)
		{
			return SimpleObjectTypeProperty(args, UhtObjectCppForm.VerseType);
		}

		[UhtPropertyType(Keyword = "verse::castable_type", Options = UhtPropertyTypeOptions.Simple)]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtProperty? VerseCastableTypeProperty(UhtPropertyResolveArgs args)
		{
			return SimpleObjectTypeProperty(args, UhtObjectCppForm.VerseCastableType);
		}

		[UhtPropertyType(Keyword = "TInterfaceInstance")]
		[SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
		[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
		private static UhtProperty? TInterfaceInstanceProperty(UhtPropertyResolveArgs args)
		{
			return ObjectTypeProperty(args, UhtObjectCppForm.TInterfaceInstance);
		}

		private static UhtProperty? ObjectTypeProperty(UhtPropertyResolveArgs args, UhtObjectCppForm cppForm)
		{
			int typeStartPos = args.TokenReader.PeekToken().InputStartPos;

			UhtClass? propertyClass = args.ParseTemplateObject(cppForm == UhtObjectCppForm.TInterfaceInstance ? UhtTemplateObjectMode.NativeInterfaceProxy : UhtTemplateObjectMode.Normal);
			if (propertyClass == null)
			{
				return null;
			}

			args.ConditionalLogPointerUsage(args.Config.EngineObjectPtrMemberBehavior, args.Config.EnginePluginObjectPtrMemberBehavior,
				args.Config.NonEngineObjectPtrMemberBehavior, "ObjectPtr", typeStartPos, null);

			UhtObjectPropertyBase? property;
			if (propertyClass.IsChildOf(propertyClass.Session.UClass))
			{
				// UObject specifies that there is no limiter
				property = new UhtClassPtrProperty(args.PropertySettings, propertyClass, propertyClass.Session.UObject);
			}
			else
			{
				property = new UhtObjectPtrProperty(args.PropertySettings, propertyClass);
			}
			property.CppForm = cppForm;
			return property;
		}

		private static UhtProperty SimpleObjectTypeProperty(UhtPropertyResolveArgs args, UhtObjectCppForm cppForm)
		{
			UhtClassPtrProperty property = new UhtClassPtrProperty(args.PropertySettings, args.Session.UClass, args.Session.UObject);
			property.CppForm = cppForm;
			return property;
		}
		#endregion
	}
}
