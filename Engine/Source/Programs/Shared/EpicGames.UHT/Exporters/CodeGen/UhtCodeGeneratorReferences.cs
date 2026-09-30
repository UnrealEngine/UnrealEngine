// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Linq;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen;

internal static class UhtCodeGeneratorReferences
{
	extension (StringBuilder builder)
	{
		private StringBuilder AppendHFileForwardDeclarations(UhtReferenceCollector references)
		{
			StringComparerUE compareUE = StringComparerUE.OrdinalIgnoreCase;
			if (references.ForwardDeclarations.Count > 0)
			{
				UhtField[] sorted = [.. references.ForwardDeclarations];
				Array.Sort(sorted, (x, y) =>
				{

					int compare;
					compare = compareUE.Compare(x.Namespace.FullSourceName, y.Namespace.FullSourceName);
					if (compare != 0)
					{
						return compare;
					}

					compare = compareUE.Compare(x.EngineClassName, y.EngineClassName);
					if (compare != 0)
					{
						return compare;
					}

					return compareUE.Compare(x.SourceName, y.SourceName);
				});

				for (int index = 0; index < sorted.Length;)
				{
					UhtNamespace namespaceObj = sorted[index].Namespace;
					namespaceObj.AppendMultipleLines(builder, (builder) =>
					{
						for (; index < sorted.Length && sorted[index].Namespace == namespaceObj; index++)
						{
							builder.AppendForwardDeclaration(sorted[index]).Append("\r\n");
						}
					});
				}
			}

			if (references.ForwardDeclarationStrings.Count > 0)
			{
				string[] sorted = [.. references.ForwardDeclarationStrings];
				Array.Sort(sorted, StringComparerUE.OrdinalIgnoreCase);
				builder.Append("\r\n");
				foreach (string forwardDeclaration in sorted)
				{
					builder.Append(forwardDeclaration).Append("\r\n");
				}
			}
			return builder;
		}

		public StringBuilder AppendHFileReferences(UhtReferenceCollector references)
		{
			return builder
				.AppendHFileForwardDeclarations(references);
		}

		private StringBuilder AppendCppFileForwardDeclarations(UhtSession session, UhtModule module, UhtReferenceCollector references)
		{

			if (!references.Declaration.IsEmpty)
			{
				using UhtCodeBlockComment blockComment = new(builder, "Forward Declarations");
				builder.AppendConstInitBlock(session, () =>
				{
					foreach (UhtPackage package in module.Packages.OrderBy(x => x.SourceName))
					{
						builder.Append($"{package.ConstInitExternalDecl}\r\n");
					}

					foreach (UhtObjectAndSingletonTypeFlag pair in references.Declaration.SortedReferences)
					{
						builder.Append($"{pair.Object.ConstInitExternalDecl}\r\n");
					}
				});
			}
			return builder;
		}

		private StringBuilder AppendCppFileExternalObjects(UhtSession session, UhtReferenceCollector references)
		{
			if (!references.ExternalObjects.IsEmpty)
			{
				using UhtCodeBlockComment blockComment = new(builder, "Cross Module References");
				builder.AppendConstInitBlock(session, () =>
				{
					builder.AppendLine("// Cross-module objects can only be linked directly in monolithic builds");
					builder.AppendLine("#if IS_MONOLITHIC");
					foreach (UhtObjectAndSingletonTypeFlag pair in references.ExternalObjects.SortedReferences)
					{
						builder.Append($"{pair.Object.ConstInitExternalDecl}\r\n");
					}
					builder.AppendLine("#endif // IS_MONOLITHIC");
				});

				builder.AppendParamsBlock(session, () =>
				{
					foreach (UhtObjectAndSingletonTypeFlag pair in references.ExternalObjects.GetFilteredReferences(UhtSingletonTypeFlag.Registered))
					{
						builder.Append($"{pair.Object.RegisteredExternalDecl}\r\n");
					}

					foreach (UhtObjectAndSingletonTypeFlag pair in references.ExternalObjects.GetFilteredReferences(UhtSingletonTypeFlag.Unregistered))
					{
						builder.Append($"{pair.Object.RegisteredExternalDecl}\r\n");
					}
				});
			}
			return builder;
		}

		private StringBuilder AppendCppFileInternalObjects(UhtSession session, UhtReferenceCollector references)
		{

			if (!references.InternalObjects.IsEmpty)
			{
				using UhtCodeBlockComment blockComment = new(builder, "Same Module References");
				builder.AppendConstInitBlock(session, () =>
				{
					foreach (UhtObjectAndSingletonTypeFlag pair in references.InternalObjects.SortedReferences)
					{
						if (pair.Object is UhtPartial)
						{
							continue;
						}
						builder.Append($"{pair.Object.ConstInitExternalDecl}\r\n");
					}
				});

				builder.AppendParamsBlock(session, () =>
				{
					foreach (UhtObjectAndSingletonTypeFlag pair in references.InternalObjects.GetFilteredReferences(UhtSingletonTypeFlag.Registered))
					{
						builder.Append($"{pair.Object.RegisteredExternalDecl}\r\n");
					}

					foreach (UhtObjectAndSingletonTypeFlag pair in references.InternalObjects.GetFilteredReferences(UhtSingletonTypeFlag.Unregistered))
					{
						builder.Append($"{pair.Object.RegisteredExternalDecl}\r\n");
					}
				});
			}
			return builder;
		}

		private StringBuilder AppendCppFileVersePackage(UhtModule module, UhtHeaders headers)
		{
			if (headers.VerseCodeGen && module.Module.HasVerse)
			{
				builder.AppendLine($$"""
						namespace {{module.VniModuleStatics}}
						{
							extern const FVniPackageDesc {{module.VniPackageDesc}};
						}
						""");
			}
			return builder;
		}

		public StringBuilder AppendCppFileReferences(UhtSession session, UhtModule module, UhtHeaders headers, UhtReferenceCollector references)
		{
			return builder
				.AppendCppFileForwardDeclarations(session, module, references)
				.AppendCppFileExternalObjects(session, references)
				.AppendCppFileInternalObjects(session, references)
				.AppendCppFileVersePackage(module, headers);
		}
	}
}
