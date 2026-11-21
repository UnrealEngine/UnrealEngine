// Copyright Epic Games, Inc. All Rights Reserved.

using System.Linq;
using System.Text;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen;

static class UhtCodeGeneratorVerse
{
	extension(StringBuilder builder)
	{
		#region Verse Interface Proxy Declaration
		public StringBuilder AppendNativeInterfaceVerseProxyDecl(UhtClass classObj)
		{
			// Proxy definition
			classObj.Namespace.AppendMultipleLines(builder, builder =>
			{
				builder.Append($"class {classObj.VerseProxyName}\r\n");
				builder.Append("{\r\n");
				builder.Append("public:\r\n");
				builder.Append($"\tusing StaticClassType = {classObj.FullyQualifiedSourceName};\r\n");
				foreach (UhtClass baseClass in classObj.UniqueVerseInterfaces)
				{
					builder.AppendNativeInterfaceVerseProxyFunctionDecls(baseClass.InterfaceClass);
				}
				builder.AppendNativeInterfaceVerseProxyFunctionDecls(classObj);
				builder.Append($"\t{classObj.VerseProxyName}(const TNonNullPtr<UObject>& InSelf) : Self(InSelf) {{}}\r\n");
				builder.Append("\t[[deprecated(\"Do not call _getUObject().\")]] UObject* _getUObject() const { return Self; }\r\n");
				builder.Append($"\t{classObj.VerseProxyName}* operator->() {{ return this; }}\r\n");
				builder.Append("private:\r\n");
				builder.Append("\tTNonNullPtr<UObject> Self;\r\n");
				builder.Append("};\r\n");
				builder.Append("\r\n");
			});

			// Relationship between this interface and base interfaces
			foreach (UhtClass baseClass in classObj.AllVerseInterfaces)
			{
				builder.Append($"template<> struct TIsSubinterfaceOf<{baseClass.InterfaceClass.Namespace.FullSourceName}{baseClass.InterfaceClass.VerseProxyName}, {classObj.Namespace.FullSourceName}{classObj.VerseProxyName}> {{ enum {{ Value = true }}; }};\r\n");
			}

			// Helper type definition
			if (!classObj.FieldExportFlags.HasAnyFlags(UhtFieldExportFlags.NoVerseAlias) && classObj.Namespace.FullSourceName != "verse::")
			{
				builder.Append($"namespace verse {{ using {classObj.VerseName} = {classObj.Namespace.FullSourceName}{classObj.VerseProxyName}; }}\r\n");
			}
			return builder;
		}

		private StringBuilder AppendNativeInterfaceVerseProxyFunctionDecls(UhtClass classObj)
		{
			UhtUsedDefineScopes<UhtFunction> verseNativeCallableFunctions = new(classObj.Functions.Where(x => x.FunctionExportFlags.HasAnyFlags(UhtFunctionExportFlags.VerseNativeCallable)));
			builder.Append("\t// Verse native callable thunks for ").Append(classObj.SourceName).Append("\r\n");
			builder.AppendVerseNativeCallableProxyFunctionDecls(classObj, verseNativeCallableFunctions);
			builder.Append("\r\n");
			return builder;
		}

		private StringBuilder AppendVerseNativeCallableProxyFunctionDecls(UhtClass classObj, UhtUsedDefineScopes<UhtFunction> functions)
		{
			if (classObj.SuperClass != null && classObj.SuperClass.IsVerseField && classObj.SuperClass.ClassType == UhtClassType.Interface)
			{
				AppendVerseNativeCallableProxyFunctionDecls(builder, classObj.SuperClass, new(classObj.SuperClass.Functions.Where(x => x.FunctionExportFlags.HasAnyFlags(UhtFunctionExportFlags.VerseNativeCallable))));
			}

			builder.AppendMultiScoped(functions,
				(builder, functions) =>
				{
					foreach (UhtFunction function in functions)
					{
						builder.Append('\t').AppendVerseNativeCallableSignature(classObj, function, classObj.GetFunctionImplementationName(function, false), true).Append(";\r\n");
					}
				});
			return builder;
		}

		#endregion

		#region Verse Interface Proxy Definition
		public StringBuilder AppendNativeInterfaceVerseProxyFunctionDefs(UhtClass classObj)
		{
			foreach (UhtClass baseClass in classObj.UniqueVerseInterfaces)
			{
				UhtUsedDefineScopes<UhtFunction> verseNativeCallableFunctions = new(baseClass.InterfaceClass.Functions.Where(x => x.FunctionExportFlags.HasAnyFlags(UhtFunctionExportFlags.VerseNativeCallable)));
				builder.Append("\r\n");
				builder.Append("// Verse native callable thunks for ").Append(classObj.SourceName).Append("\r\n");
				AppendVerseNativeCallableProxyFunctionDefs(builder, classObj, verseNativeCallableFunctions);
			}
			return builder;
		}

		private StringBuilder AppendVerseNativeCallableProxyFunctionDefs(UhtClass classObj, UhtUsedDefineScopes<UhtFunction> verseNativeCallableFunctions)
		{
			return builder.AppendInstances(verseNativeCallableFunctions,
				(builder, function, _) =>
				{
					builder.AppendVerseNativeCallableFunction(classObj, function, classObj.GetFunctionImplementationName(function, true));
				});
		}
		#endregion
	}
}
