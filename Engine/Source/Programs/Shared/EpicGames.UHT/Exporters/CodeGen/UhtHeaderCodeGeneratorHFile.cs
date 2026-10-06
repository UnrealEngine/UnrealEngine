// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.IO;
using System.Text;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen
{
	/// <summary>
	/// Construct an instance of this generator object
	/// </summary>
	/// <param name="linker">Linker object with information about code generation</param>
	internal sealed class UhtHeaderCodeGeneratorHFile(UhtObjectLinker linker) : UhtHeaderCodeGenerator(linker)
	{
		public override UhtExportTypeMode ExportTypeMode => UhtExportTypeMode.Declarations;

		/// <summary>
		/// For a given UE header file, generated the generated H file
		/// </summary>
		/// <param name="factory">Requesting factory</param>
		public void Generate(IUhtExportFactory factory)
		{
			ref UhtTypeInfo.HeaderInfo headerInfo = ref TypeInfo.Headers[HeaderFile.HeaderFileTypeIndex];
			{
				using BorrowStringBuilder borrower = new(StringBuilderCache.Big);
				StringBuilder builder = borrower.StringBuilder;

				builder.Append(HeaderCopyright);
				builder.Append("// IWYU pragma: private, include \"").Append(HeaderFile.IncludeFilePath).Append("\"\r\n");

				string strippedName = Path.GetFileNameWithoutExtension(HeaderFile.FilePath);
				string defineName = $"{Module.ShortName.ToUpperInvariant()}_{strippedName}_generated_h".Replace('.', '_');

				builder.Append("\r\n");
				builder.Append("#ifdef ").Append(defineName).Append("\r\n");
				builder.Append("#error \"").Append(strippedName).Append(".generated.h already included, missing '#pragma once' in ").Append(strippedName).Append(".h\"\r\n");
				builder.Append("#endif\r\n");
				builder.Append("#define ").Append(defineName).Append("\r\n");
				builder.Append("\r\n");
				AppendIncludes(builder);
				builder.Append("\r\n");
				builder.Append(DisableDeprecationWarnings).Append("\r\n");

				builder.AppendHFileReferences(HeaderFile.References);
				AppendExports(builder, HeaderFile.References);

				builder.Append("\r\n");
				builder.Append("#undef CURRENT_FILE_ID\r\n");
				builder.Append($"#define CURRENT_FILE_ID {FileID}\r\n");

				builder.Append("\r\n");
				builder.Append(EnableDeprecationWarnings).Append("\r\n");

				if (SaveExportedHeaders)
				{
					string headerFilePath = factory.MakePath(HeaderFile, ".generated.h");
					factory.CommitOutput(headerFilePath, builder);
				}
			}
		}

		private void AppendIncludes(StringBuilder builder)
		{
			ref UhtTypeInfo.HeaderInfo headerInfo = ref TypeInfo.Headers[HeaderFile.HeaderFileTypeIndex];
			List<string> includesToAdd = headerInfo.Headers.AddHFileIncludes(Module, HeaderFile.References.ExportTypes, []);
			builder.AppendIncludes(includesToAdd, headerInfo.IncludePath);
		}
	}
}
