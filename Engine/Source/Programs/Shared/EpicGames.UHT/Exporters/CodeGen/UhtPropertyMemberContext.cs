// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen
{
	sealed class UhtPropertyMemberContext : IUhtPropertyMemberContext
	{
		private readonly UhtObjectLinker _linker;
		private readonly UhtStruct _outerStruct;
		private readonly UhtCppIdentifier _outerIdentifier;
		private readonly UhtDefineScopeNexts<UhtProperty>? _nexts;

		public int PropertyIndex { get; set; } = 0;

		public UhtPropertyMemberContext(UhtObjectLinker linker, UhtStruct outerStruct, string outerStructNamespaceName, string outerStructSourceName, UhtDefineScopeNexts<UhtProperty>? nexts)
		{
			_linker = linker;
			_outerStruct = outerStruct;
			_outerIdentifier = new(outerStructNamespaceName, null, outerStructSourceName, null);
			_nexts = nexts;
		}

		public UhtPropertyMemberContext(UhtObjectLinker linker, UhtStruct outerStruct, UhtDefineScopeNexts<UhtProperty>? nexts)
		{
			_linker = linker;
			_outerStruct = outerStruct;
			string outerStructNamespaceName = _outerStruct is UhtScriptStruct scriptStruct ? scriptStruct.NamespaceExportName : (_outerStruct is UhtPartial partial ? partial.NamespaceExportName : _outerStruct.Namespace.FullSourceName);
			string outerStructSourceName = _outerStruct.SourceName;
			_outerIdentifier = new(outerStructNamespaceName, null, outerStructSourceName, null);
			_nexts = nexts;
		}

		public UhtStruct OuterStruct => _outerStruct;

		public UhtCppIdentifier OuterIdentifier => _outerIdentifier;

		public UhtLegacyMode LegacyMode { get; set; } = UhtLegacyMode.NotLegacyProperty;

		public bool IsCrossModuleRef(UhtObject obj) => _linker.IsCrossModuleRef(obj);

		public int GetModuleIndex(UhtModule obj) => _linker.GetModuleIndex(obj);

		public int GetObjectIndex(UhtObject obj) => _linker.GetObjectIndex(obj);

		public IoHash GetTypeHash(UhtObject obj) => _linker.TypeInfo.Objects[obj.ObjectTypeIndex].Hash;

		public ReadOnlySpan<UhtDefineScopeNext<UhtProperty>> GetNextProperties() => _nexts != null ? _nexts.GetNexts(PropertyIndex).Span : [];
	}
}
