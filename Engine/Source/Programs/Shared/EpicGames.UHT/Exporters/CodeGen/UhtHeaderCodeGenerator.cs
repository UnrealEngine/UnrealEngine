// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.UHT.Types;

namespace EpicGames.UHT.Exporters.CodeGen
{
	class UhtHeaderCodeGenerator(UhtObjectLinker linker) : UhtPackageCodeGenerator(linker)
	{

		public UhtHeaderFile HeaderFile => Linker.HeaderFile!;

		public UhtHeaderFileID FileID => DefineFactory.FileID;
	}
}
