// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Exporters.CodeGen;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Types
{
	/// <summary>
	/// FObjectProperty
	/// </summary>
	[UhtEngineClass(Name = "ObjectProperty")]
	public partial class UhtObjectProperty : UhtObjectPropertyBase
	{
		/// <inheritdoc/>
		public override string EngineClassName => "ObjectProperty";

		/// <summary>
		/// Construct a new property
		/// </summary>
		/// <param name="propertySettings">Property settings</param>
		/// <param name="cppForm">Source code form of the property</param>
		/// <param name="referencedClass">Referenced class</param>
		/// <param name="extraFlags">Extra flags to add to the property</param>
		public UhtObjectProperty(UhtPropertySettings propertySettings, UhtObjectCppForm cppForm, UhtClass referencedClass, EPropertyFlags extraFlags = EPropertyFlags.None)
			: this(new UhtNoValidateConstruct { }, propertySettings, cppForm, referencedClass, extraFlags)
		{
			if (!cppForm.IsValidForObjectProperty())
			{
				throw new UhtIceException($"Improper UhtObjectCppForm.{cppForm} for an UhtObjectProperty");
			}
		}

		/// <summary>
		/// Construct a new property
		/// </summary>
		/// <param name="_">Avoid validation</param>
		/// <param name="propertySettings">Property settings</param>
		/// <param name="cppForm">Source code form of the property</param>
		/// <param name="referencedClass">Referenced class</param>
		/// <param name="extraFlags">Extra flags to add to the property</param>
		protected UhtObjectProperty(UhtNoValidateConstruct _, UhtPropertySettings propertySettings, UhtObjectCppForm cppForm, UhtClass referencedClass, EPropertyFlags extraFlags)
			: base(_, propertySettings, cppForm, referencedClass, extraFlags)
		{
			PropertyCaps |= UhtPropertyCaps.RequiresNullConstructorArg | UhtPropertyCaps.CanBeInstanced | UhtPropertyCaps.CanExposeOnSpawn |
				UhtPropertyCaps.IsParameterSupportedByBlueprint | UhtPropertyCaps.IsMemberSupportedByBlueprint | UhtPropertyCaps.SupportsRigVM;
		}

		/// <inheritdoc/>
		protected override void ResolveSelf(UhtResolvePhase phase)
		{
			base.ResolveSelf(phase);
			switch (phase)
			{
				case UhtResolvePhase.Final:
					if (Class.HierarchyHasAnyClassFlags(EClassFlags.DefaultToInstanced))
					{
						PropertyFlags |= EPropertyFlags.InstancedReference;
						MetaData.Add(UhtNames.EditInline, true);
					}
					break;
			}
		}

		/// <inheritdoc/>
		public override bool ScanForInstancedReferenced(bool deepScan)
		{
			return Class.HierarchyHasAnyClassFlags(EClassFlags.DefaultToInstanced);
		}

		/// <inheritdoc/>
		public override bool TryFormatText(Span<char> destination, out int charsWritten, UhtPropertyTextType textType, bool isTemplateArgument = false)

		{
			switch (textType)
			{
				case UhtPropertyTextType.GetterSetterArg:
					return isTemplateArgument
						? TryFormatTemplateType(destination, out charsWritten)
						: destination.TryWrite($"{Class.Namespace.FullSourceName}{Class.SourceName}*", out charsWritten);

				case UhtPropertyTextType.FunctionThunkRetVal:
					return isTemplateArgument || !PropertyFlags.HasAnyFlags(EPropertyFlags.ConstParm)
						? TryFormatTemplateType(destination, out charsWritten)
						: destination.TryWrite($"const {TemplateTypeText}", out charsWritten);

				case UhtPropertyTextType.FunctionThunkParameterArrayType:
					return TryFormatTemplateType(destination, out charsWritten);

				case UhtPropertyTextType.FunctionThunkParameterArgType:
				case UhtPropertyTextType.VerseFunctionThunkParameterArgType:
					if (isTemplateArgument)
					{
						return TryFormatTemplateType(destination, out charsWritten);
					}
					return CppForm == UhtObjectCppForm.TInterfaceInstance
						? destination.TryWrite($"{Class.Namespace.FullSourceName}{ReferencedClass.VerseProxyName}", out charsWritten)
						: destination.TryWrite($"{Class.Namespace.FullSourceName}{Class.SourceName}", out charsWritten);

				case UhtPropertyTextType.VerseMangledType:
					return TryFormatVerseMangledType(destination, out charsWritten, ReferencedClass, isTemplateArgument);

				default:
					return TryFormatTemplateType(destination, out charsWritten);
			}
		}

		/// <inheritdoc/>
		protected override StringBuilder AppendParamsDefExtra(StringBuilder builder, IUhtPropertyMemberContext context, UhtCppIdentifier identifier)
		{
			return AppendParamsDefRef(builder, Class, UhtSingletonType.Unregistered);
		}

		/// <inheritdoc/>
		protected override StringBuilder AppendConstInitDefExtra(StringBuilder builder, IUhtPropertyMemberContext context, UhtCppIdentifier identifier)
		{
			return builder.Append($"{context.ConstInitSingletonRef(Class)}, ");
		}

		/// <inheritdoc/>
		public override StringBuilder AppendNullConstructorArg(StringBuilder builder, bool isInitializer)
		{
			builder.Append("NULL");
			return builder;
		}

		/// <inheritdoc/>
		public override bool IsSameType(UhtProperty other)
		{
			if (other is UhtObjectProperty otherObject)
			{
				return CppForm.GetSameTypeCppForm() == otherObject.CppForm.GetSameTypeCppForm() && Class == otherObject.Class && MetaClass == otherObject.MetaClass;
			}
			return false;
		}

		/// <inheritdoc/>
		public override void Validate(UhtStruct outerStruct, UhtProperty outermostProperty, UhtValidationOptions options)
		{
			base.Validate(outerStruct, outermostProperty, options);

			// UFunctions with a smart pointer as input parameter wont compile anyway, because of missing P_GET_... macro.
			// UFunctions with a smart pointer as return type will crash when called via blueprint, because they are not supported in VM.
			if (PropertyCategory != UhtPropertyCategory.Member && (CppForm == UhtObjectCppForm.TObjectPtrObject || CppForm == UhtObjectCppForm.TObjectPtrClass))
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
			if (Class.ClassType == UhtClassType.Interface && (CppForm == UhtObjectCppForm.TObjectPtrObject || CppForm == UhtObjectCppForm.TObjectPtrClass))
			{
				this.LogError($"UPROPERTY pointers cannot be interfaces - did you mean TScriptInterface<{Class.Namespace.FullSourceName}{Class.SourceName}>?");
			}
		}

		/// <inheritdoc/>
		protected override void CollectHeadersInternal(UhtHeaders headers, UhtPropertyHeaderMode mode)
		{
			if (mode.HasAnyFlags(UhtPropertyHeaderMode.ObjectPropertyClassGCArgReferences))
			{
				if (RootProperty == this &&
					(PropertyCategory == UhtPropertyCategory.ReplicatedParameter || PropertyCategory == UhtPropertyCategory.RegularParameter) &&
					NeedsGCBarrierWhenPassedToFunction())
				{
					headers.ReferencedHeaders.Add(Class.HeaderFile);
				}
			}
			base.CollectHeadersInternal(headers, mode);
		}

		/// <inheritdoc/>
		public override void CollectReferencesInternal(IUhtReferenceCollector collector, bool addForwardDeclarations, bool isTemplateProperty)
		{
			base.CollectReferencesInternal(collector, addForwardDeclarations, isTemplateProperty);

			bool needsVerseType = VerseType != null && PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.NeedsVerseType);
			if (addForwardDeclarations || needsVerseType)
			{
				if (needsVerseType)
				{
					collector.AddForwardDeclaration(Session.VerseNamespace, $"class {VerseType!.Name};");
				}
				else if (CppForm == UhtObjectCppForm.TInterfaceInstance)
				{
					collector.AddForwardDeclaration(ReferencedClass.Namespace, $"class {ReferencedClass.VerseProxyName};");
				}
			}
		}
	}
}
