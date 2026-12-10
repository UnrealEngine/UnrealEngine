// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Types
{
	/// <summary>
	/// FMulticastInlineDelegateProperty
	/// </summary>
	[UhtEngineClass(Name = "MulticastInlineDelegateProperty")]
	public partial class UhtMulticastInlineDelegateProperty : UhtMulticastDelegateProperty
	{
		/// <inheritdoc/>
		public override string EngineClassName => "MulticastInlineDelegateProperty";

		/// <inheritdoc/>
		protected override string CodeGenParamsStruct => "FMulticastDelegatePropertyParams";

		/// <inheritdoc/>
		protected override string CodeGenParamsFlags => "UECodeGen_Private::EPropertyGenFlags::InlineMulticastDelegate";

		/// <summary>
		/// Construct new property
		/// </summary>
		/// <param name="propertySettings">Property settings</param>
		/// <param name="function">Referenced function</param>
		public UhtMulticastInlineDelegateProperty(UhtPropertySettings propertySettings, UhtFunction function) : base(propertySettings, function)
		{
		}

		/// <inheritdoc/>
		public override bool TryFormatText(Span<char> destination, out int charsWritten, UhtPropertyTextType textType, bool isTemplateArgument = false)

		{
			return textType == UhtPropertyTextType.FunctionThunkParameterArgType
				? destination.TryWrite($"FMulticastInlineDelegateProperty", out charsWritten)
				: base.TryFormatText(destination, out charsWritten, textType, isTemplateArgument);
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
	}
}
