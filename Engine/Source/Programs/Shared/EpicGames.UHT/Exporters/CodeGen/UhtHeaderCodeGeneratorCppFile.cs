// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen
{
	/// <summary>
	/// Construct an instance of this generator object
	/// </summary>
	/// <param name="linker">Linker object with information about code generation</param>
	internal sealed class UhtHeaderCodeGeneratorCppFile(UhtObjectLinker linker) : UhtHeaderCodeGenerator(linker)
	{
		public override UhtExportTypeMode ExportTypeMode => UhtExportTypeMode.Definitions;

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
				builder.Append(RequiredCPPIncludes);
				AppendIncludes(builder);
				builder.Append("\r\n");
				builder.Append($"{DisableDeprecationWarnings}\r\n");
				builder.AppendCompiledInObjectFormatGuard(Session);

				builder.Append("\r\n");
				builder.Append($"void EmptyLinkFunctionForGeneratedCode{HeaderFile.FileNameWithoutExtension.Replace('.', '_')}() {{}}\r\n");

				builder.AppendCppFileReferences(Session, Module, headerInfo.Headers, HeaderFile.References);

				int generatedBodyStart = builder.Length;

				builder.AppendLinkingMacros(Session, HeaderFile.References.SortedReferenceModules);
				builder.AppendLine($$"""
					#define UHT_STRUCT_BASE(INIT) UE::CodeGen::ConstInit::TCompiledInObjectPtr<const FStructBaseChain>(UE::Private::AsStructBaseChain(INIT))
					""");

				// Generate the code for all the exported types
				AppendExports(builder, HeaderFile.References);

				builder.AppendLinkingMacrosUndef(Session, HeaderFile.References.SortedReferenceModules);
				builder.AppendLine($$"""
					#undef UHT_STRUCT_BASE
					""");

				if (Session.IncludeDebugOutput)
				{
					builder.Append("#if 0\r\n");
					foreach (UhtObject obj in HeaderFile.References.SortedDeclarations)
					{
						builder.Append($"\t{obj.RegisteredExternalDecl}\r\n");
					}
					builder.Append("#endif\r\n");
				}

				int generatedBodyEnd = builder.Length;

				builder.Append("\r\n");
				builder.Append(EnableDeprecationWarnings).Append("\r\n");

				{
					using UhtRentedPoolBuffer<char> borrowBuffer = builder.RentPoolBuffer();
					string cppFilePath = factory.MakePath(HeaderFile, ".gen.cpp");
					StringView generatedBody = new(borrowBuffer.Buffer.Memory);
					if (SaveExportedHeaders)
					{
						factory.CommitOutput(cppFilePath, generatedBody);
					}

					// Save the hash of the generated body 
					TypeInfo.Headers[HeaderFile.HeaderFileTypeIndex].BodyHash = IoHash.Compute(generatedBody.Span[generatedBodyStart..generatedBodyEnd]);
				}
			}
		}

		private void AppendIncludes(StringBuilder builder)
		{
			ref UhtTypeInfo.HeaderInfo headerInfo = ref TypeInfo.Headers[HeaderFile.HeaderFileTypeIndex];

			builder.AppendInclude(headerInfo.IncludePath);

			List<string> includesToAdd = headerInfo.Headers.AddCppFileIncludes(TypeInfo, HeaderFile, []);
			builder.AppendIncludes(includesToAdd, null);
		}
	}
}
