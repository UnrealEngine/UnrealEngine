// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Exporters.CodeGen
{
	class UhtStaticsEmitter : IDisposable
	{
		private readonly StringBuilder _builder;

		public UhtStaticsEmitter(StringBuilder builder, UhtObject obj)
		{
			_builder = builder;
			EmitMacro(obj.StaticsName.ToString());
		}

		public UhtStaticsEmitter(StringBuilder builder, string definition)
		{
			_builder = builder;
			EmitMacro(definition);
		}

		public void Dispose()
		{
			_builder.AppendLine("#undef UHT_STATICS");
		}

		private void EmitMacro(string definition)
		{
			_builder.AppendLine($$"""
				#ifdef UHT_STATICS
				#error UHT_STATICS already defined
				#endif
				#define UHT_STATICS {{definition}}
				""");
		}
	}
}
