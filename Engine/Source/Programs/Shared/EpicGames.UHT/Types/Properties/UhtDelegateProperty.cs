// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Text;
using System.Text.Json.Serialization;
using EpicGames.Core;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Types
{
	/// <summary>
	/// FDelegatePropertyDelegateProperty
	/// </summary>
	[UhtEngineClass(Name = "DelegateProperty")]
	public partial class UhtDelegateProperty : UhtProperty
	{
		/// <inheritdoc/>
		public override string EngineClassName => "DelegateProperty";

		/// <inheritdoc/>
		protected override string CppTypeText => "FScriptDelegate";

		/// <inheritdoc/>
		protected override string PGetMacroText => "PROPERTY";

		/// <inheritdoc/>
		protected override UhtPGetArgumentType PGetTypeArgument => UhtPGetArgumentType.EngineClass;

		/// <inheritdoc/>
		protected override string CodeGenParamsStruct => "FDelegatePropertyParams";

		/// <inheritdoc/>
		protected override string CodeGenParamsFlags => "UECodeGen_Private::EPropertyGenFlags::Delegate";

		/// <summary>
		/// Referenced function
		/// </summary>
		[JsonConverter(typeof(UhtTypeSourceNameJsonConverter<UhtFunction>))]
		[UhtElement]
		public UhtFunction Function { get; set; }

		/// <summary>
		/// Construct new property
		/// </summary>
		/// <param name="propertySettings">Property settings</param>
		/// <param name="function">Referenced function</param>
		public UhtDelegateProperty(UhtPropertySettings propertySettings, UhtFunction function) : base(propertySettings)
		{
			Function = function;
			HeaderFile.AddReferencedHeader(function);
			PropertyCaps |= UhtPropertyCaps.PassCppArgsByRef | UhtPropertyCaps.IsParameterSupportedByBlueprint |
				UhtPropertyCaps.IsMemberSupportedByBlueprint;
		}

		/// <inheritdoc/>
		protected override IEnumerable<UhtType> EnumerateReferencedTypesInternal()
		{
			yield return Function;
		}

		/// <inheritdoc/>
		protected override void ResolveSelf(UhtResolvePhase phase)
		{
			base.ResolveSelf(phase);
			switch (phase)
			{
				case UhtResolvePhase.Final:
					PropertyFlags |= EPropertyFlags.InstancedReference & ~DisallowPropertyFlags;
					break;
			}
		}

		/// <inheritdoc/>
		public override bool ScanForInstancedReferenced(bool deepScan)
		{
			return true;
		}

		/// <inheritdoc/>
		public override void CollectReferencesInternal(IUhtReferenceCollector collector, bool addForwardDeclarations, bool isTemplateProperty)
		{
			base.CollectReferencesInternal(collector, addForwardDeclarations, isTemplateProperty);
			collector.AddObjectReference(Function, UhtSingletonType.Registered);
		}

		/// <inheritdoc/>
		public override bool TryFormatText(Span<char> destination, out int charsWritten, UhtPropertyTextType textType, bool isTemplateArgument = false)

		{
			switch (textType)
			{
				case UhtPropertyTextType.ExportMember:
				case UhtPropertyTextType.RigVMType:
				case UhtPropertyTextType.EventParameterFunctionMember:
					return destination.TryWrite($"{CppTypeText}", out charsWritten);

				default:
					return destination.TryWrite($"{Function.SourceName}", out charsWritten);
			}
		}

		/// <inheritdoc/>
		protected override StringBuilder AppendParamsDefExtra(StringBuilder builder, IUhtPropertyMemberContext context, UhtCppIdentifier identifier)
		{
			return AppendParamsDefRef(builder, Function, UhtSingletonType.Registered);
		}

		/// <inheritdoc/>
		protected override StringBuilder AppendConstInitDefExtra(StringBuilder builder, IUhtPropertyMemberContext context, UhtCppIdentifier identifier)
		{
			return builder.Append($"{context.ConstInitSingletonRef(Function)}, ");
		}

		/// <inheritdoc/>
		public override StringBuilder AppendFunctionThunkParameterArg(StringBuilder builder)
		{
			return builder.Append($"{Function.SourceName}({this.FunctionThunkParameterName})");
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
			if (other is UhtDelegateProperty otherObject)
			{
				return Function == otherObject.Function;
			}
			return false;
		}

		/// <inheritdoc/>
		protected override void ValidateFunctionArgument(UhtFunction function, UhtValidationOptions options)
		{
			base.ValidateFunctionArgument(function, options);

			if (function.FunctionFlags.HasAnyFlags(EFunctionFlags.Net))
			{
				if (function.FunctionFlags.HasAnyFlags(EFunctionFlags.NetRequest))
				{
					if (!PropertyFlags.HasAnyFlags(EPropertyFlags.RepSkip))
					{
						this.LogError("Service request functions cannot contain delegate parameters, unless marked NotReplicated");
					}
				}
				else
				{
					this.LogError("Replicated functions cannot contain delegate parameters (this would be insecure)");
				}
			}
		}
	}
}
