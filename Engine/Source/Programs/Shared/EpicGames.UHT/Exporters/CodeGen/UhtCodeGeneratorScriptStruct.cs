// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen;

static class UhtCodeGeneratorScriptStruct
{
	private const string RigVMExecuteContextParamName = "ExecuteContext";
	private const string RigVMExecuteContextDeclaration = "FRigVMExtendedExecuteContext& RigVMExecuteContext";

	extension(StringBuilder builder)
	{
		#region Script Struct Declaration
		public StringBuilder AppendScriptStructDecl(UhtPreprocessorDefineFactory defineFactory, UhtScriptStruct scriptStruct)
		{
			UhtModule module = scriptStruct.Module;
			UhtSession session = module.Session;

			builder.Append($"struct {scriptStruct.StaticsName};\r\n");
			builder.Append($"{module.Api}UScriptStruct* {scriptStruct.RegisteredSingletonName}(ETypeConstructPhase);\r\n");
			builder.Append("\r\n");

			builder.AppendRigVmStructInfoDefine(scriptStruct);

			if (scriptStruct.ScriptStructFlags.HasAnyFlags(EStructFlags.Native))
			{
				using (UhtPreprocessorDefine macro = defineFactory.Make(builder, scriptStruct, UhtSuffix.GeneratedBody))
				{
					builder.Append($"\tfriend struct ::{scriptStruct.StaticsName}; \\\r\n");
					builder.Append('\t');
					builder.Append("UE_NODEBUG ");
					builder.Append($"static UScriptStruct* StaticStruct() {{ return {scriptStruct.RegisteredSingletonName}(ETypeConstructPhase::Inner); }} \\\r\n");

					builder.AppendRigVmStructInfoMethods(scriptStruct);

					builder.Append("\ttypedef ").Append(scriptStruct.SourceName).Append(" ThisClass; \\\r\n");
					if (scriptStruct.SuperScriptStruct != null)
					{
						builder.Append("\ttypedef ").Append(scriptStruct.SuperScriptStruct.SourceName).Append(" Super; \\\r\n");
					}
					UhtProperty? fastArrayProperty = scriptStruct.FastArrayProperty;
					if (fastArrayProperty != null)
					{
						builder
							.Append("\tUE_NET_DECLARE_FASTARRAY(")
							.Append(scriptStruct.SourceName)
							.Append(", ")
							.Append(fastArrayProperty.SourceName)
							.Append(", ");
						if (!scriptStruct.ScriptStructFlags.HasAnyFlags(EStructFlags.RequiredAPI) &&
							(module.Module.AlwaysExportStructs || scriptStruct.ScriptStructExportFlags.HasAnyFlags(UhtScriptStructExportFlags.MinimalAPI)))
						{
							builder.Append(module.Api);
						}
						builder.Append("); \\\r\n");
					}

					if (scriptStruct.MetaData.ContainsKey(UhtNames.StateStreamStaticState) || scriptStruct.MetaData.ContainsKey(UhtNames.StateStreamDynamicState))
					{
						if (scriptStruct.Properties.Count > 64)
						{
							throw new UhtIceException("StateStream states cannot support more than 64 properties.");
						}

						string modifiedFlagsType = scriptStruct.Properties.Count > 32 ? "uint64" : "uint32";

						builder.Append("\tenum class Fields : ").Append(modifiedFlagsType).Append(" \\\r\n");
						builder.Append("\t{ \\\r\n");
						ulong enumValue = 1;
						foreach (UhtProperty property in scriptStruct.Properties)
						{
							builder.Append("\t\tField_").Append(property.SourceName).Append(" = ").Append(enumValue).Append(", \\\r\n");
							enumValue <<= 1;
						}
						builder.Append("\t}; \\\r\n");

						builder.Append('\t').Append(modifiedFlagsType).Append(" ModifiedFlags = 0; \\\r\n");

						builder.Append('\t').Append(scriptStruct.SourceName).Append("() = default; \\\r\n");

						builder.Append('\t').Append(scriptStruct.SourceName).Append("(FStateStreamCopyContext& Context, const ").Append(scriptStruct.SourceName).Append("& Other) \\\r\n");

						builder.Append("\t:\tModifiedFlags(Other.ModifiedFlags) \\\r\n");

						bool hasHandles = false;

						foreach (UhtProperty property in scriptStruct.Properties)
						{
							builder.Append($"\t,\t{property.SourceName}(");
							if (property is UhtStructProperty structProperty)
							{
								if (structProperty.ScriptStruct.MetaData.ContainsKey(UhtNames.StateStreamHandle))
								{
									hasHandles = true;
									builder.Append("Context, ");
								}
							}
							builder.Append($"Other.{property.SourceName}) \\\r\n");
						}

						builder.Append("\t{} \\\r\n");

						foreach (UhtProperty property in scriptStruct.Properties)
						{
							string propName = property.SourceName;
							bool isBoolWithB = (property is UhtBoolProperty && propName.StartsWith('b'));
							string cleanPropName = isBoolWithB ? propName[1..] : propName;
							builder.Append("\tinline bool ").Append(cleanPropName).Append("Modified() const { return !!(ModifiedFlags & (").Append(modifiedFlagsType).Append(")Fields::Field_").Append(propName).Append("); } \\\r\n");

							builder.Append("\tinline void Set").Append(cleanPropName).Append("(const ");
							property.AppendText(builder, UhtPropertyTextType.Generic);
							builder.Append("& In) { ").Append(propName).Append(" = In; ModifiedFlags |= (").Append(modifiedFlagsType).Append(")Fields::Field_").Append(propName).Append("; } \\\r\n");

							if (isBoolWithB)
							{
								builder.Append("\tinline bool Get").Append(cleanPropName).Append("() const { return ").Append(propName).Append("; } \\\r\n");
							}
							else
							{
								builder.Append("\tinline const ");
								property.AppendText(builder, UhtPropertyTextType.Generic);
								builder.Append("& Get").Append(propName).Append("() const { return ").Append(propName).Append("; } \\\r\n");
							}
						}

						int dependencyCount = 0;
						builder.Append("\tuint32 GetDependencies(FStateStreamHandle** OutHandles, uint32 Capacity) \\\r\n");
						builder.Append("\t{ \\\r\n");
						if (hasHandles)
						{
							foreach (UhtProperty property in scriptStruct.Properties)
							{
								if (property is UhtStructProperty structProperty)
								{
									if (structProperty.ScriptStruct.MetaData.ContainsKey(UhtNames.StateStreamHandle))
									{
										builder.Append("\t\tOutHandles[").Append(dependencyCount++).Append("] = &").Append(property.SourceName).Append("; \\\r\n");
									}
								}
							}
						}
						builder.Append("\t\treturn ").Append(dependencyCount).Append("; \\\r\n");
						builder.Append("\t} \\\r\n");

						builder.Append("\tvoid Apply(FStateStreamCopyContext& Context, const ").Append(scriptStruct.SourceName).Append("& Other) \\\r\n");
						builder.Append("\t{ \\\r\n");
						foreach (UhtProperty property in scriptStruct.Properties)
						{
							string propName = property.SourceName;
							bool isBoolWithB = (property is UhtBoolProperty && propName.StartsWith('b'));
							string cleanPropName = isBoolWithB ? propName[1..] : propName;

							builder.Append("\t\tif (Other.").Append(cleanPropName).Append("Modified()");
							builder.Append(" && !StateStreamEquals(").Append(propName).Append(", Other.").Append(propName);
							builder.Append(")) \\\r\n");
							builder.Append("\t\t{ \\\r\n");

							bool assignHandled = false;
							if (property is UhtStructProperty structProperty)
							{
								if (structProperty.ScriptStruct.MetaData.ContainsKey(UhtNames.StateStreamHandle))
								{
									builder.Append("\t\t\t").Append(propName).Append(".Apply(Context, Other.").Append(propName).Append("); \\\r\n");
									assignHandled = true;
								}
							}
							if (!assignHandled)
							{
								builder.Append("\t\t\t").Append(propName).Append(" = Other.").Append(propName).Append("; \\\r\n");
							}
							builder.Append("\t\t\tModifiedFlags |= (").Append(modifiedFlagsType).Append(")Fields::Field_").Append(propName).Append("; \\\r\n");
							builder.Append("\t\t} \\\r\n");
						}
						builder.Append("\t} \\\r\n");

						builder.Append("\tvoid Interpolate(FStateStreamInterpolateContext& Context, const ").Append(scriptStruct.SourceName).Append("& From, const ").Append(scriptStruct.SourceName).Append("& To) \\\r\n");
						builder.Append("\t{ \\\r\n");
						builder.Append("\t\tModifiedFlags = 0; \\\r\n");
						foreach (UhtProperty property in scriptStruct.Properties)
						{
							string propName = property.SourceName;
							bool isBool = property is UhtBoolProperty;
							bool isBoolWithB = isBool && propName.StartsWith('b');
							string cleanPropName = isBoolWithB ? propName[1..] : propName;

							builder.Append("\t\tif (To.").Append(cleanPropName).Append("Modified()) \\\r\n");
							builder.Append("\t\t{ \\\r\n");
							builder.Append("\t\t\tModifiedFlags |= (").Append(modifiedFlagsType).Append(")Fields::Field_").Append(propName).Append("; \\\r\n");

							bool assignHandled = false;
							if (property is UhtStructProperty structProperty)
							{
								if (structProperty.ScriptStruct.MetaData.ContainsKey(UhtNames.StateStreamHandle))
								{
									builder.Append("\t\t\t").Append(propName).Append(".Apply(Context, To.").Append(propName).Append("); \\\r\n");
									assignHandled = true;
								}
							}
							if (!assignHandled)
							{
								if (isBool)
								{
									builder.Append("\t\t\t").Append(propName).Append(" = To.").Append(propName).Append(";\\\r\n");
								}
								else
								{
									builder.Append("\t\t\tStateStreamInterpolate(Context, ").Append(propName).Append(", From.").Append(propName).Append(", To.").Append(propName).Append("); \\\r\n");
								}
							}
							builder.Append("\t\t} \\\r\n");
						}
						builder.Append("\t} \\\r\n");
					}
					else if (scriptStruct.MetaData.ContainsKey(UhtNames.StateStreamHandle))
					{
						ReadOnlySpan<char> shortName = scriptStruct.SourceName.AsSpan(1, scriptStruct.SourceName.Length - 7);
						builder.Append("\tDECLARE_STATESTREAM_HANDLE(").Append(shortName).Append(") \\\r\n");
					}

					session.Tables!.CodeGeneratorInjectorTable.Inject(builder, scriptStruct, UhtCodeGeneratorInjectionLocation.GeneratedMacro);
				}

				// For back compat we still need to forward declare the struct here
				builder.AppendForwardDeclarationWithNamespace(scriptStruct);

				// Verse declarations
				if (scriptStruct.IsVerseField)
				{
					if (!scriptStruct.FieldExportFlags.HasAnyFlags(UhtFieldExportFlags.NoVerseAlias) && scriptStruct.Namespace.FullSourceName != "verse::")
					{
						builder.Append($"namespace verse {{ using {scriptStruct.VerseName} = {scriptStruct.SourceName}; }}\r\n");
					}
					builder
						.Append($"V_DECLARE_STRUCT_RUNTIME_TRAITS({scriptStruct.Namespace.FullSourceNameWithoutTrailingColons}, {scriptStruct.SourceName}, \"")
						.AppendVerseUEPackageName(scriptStruct).Append("\", \"")
						.AppendVerseScopeAndName(scriptStruct, UhtVerseNameMode.UnqualifiedWithUnderscores).Append("\")\r\n");
				}

				session.Tables!.CodeGeneratorInjectorTable.Inject(builder, scriptStruct, UhtCodeGeneratorInjectionLocation.Header);
			}
			return builder;
		}

		private StringBuilder AppendRigVmStructInfoDefine(UhtScriptStruct scriptStruct)
		{
			if (scriptStruct.RigVMStructInfo != null)
			{
				builder.Append("\r\n");
				foreach (UhtRigVMMethodInfo methodInfo in scriptStruct.RigVMStructInfo.Methods)
				{
					if (methodInfo.IsPredicate)
					{
						continue;
					}

					builder.Append("#define ").Append(scriptStruct.SourceName).Append('_').Append(methodInfo.Name).Append("() \\\r\n");
					builder.Append('\t').Append(methodInfo.ReturnType).Append(' ').Append(scriptStruct.SourceName).Append("::Static").Append(methodInfo.Name).Append("( \\\r\n");
					builder.Append("\t\t");
					if (!scriptStruct.RigVMStructInfo.HasAnyExecuteContextMember || scriptStruct.RigVMStructInfo.IsPure)
					{
						builder.Append("const ");
					}
					builder.Append(scriptStruct.RigVMStructInfo.ExecuteContextType).Append("& ").Append(RigVMExecuteContextParamName);
					builder.AppendParameterDecls(scriptStruct.RigVMStructInfo.Members, true, ", \\\r\n\t\t", true, false);
					foreach (UhtRigVMMethodInfo predicateInfo in scriptStruct.RigVMStructInfo.Methods)
					{
						if (predicateInfo.IsPredicate)
						{
							builder.Append(", \\\r\n\t\t").Append(predicateInfo.Name).Append("Struct& ").Append(predicateInfo.Name);
						}
					}
					builder.Append(" \\\r\n");
					builder.Append("\t)\r\n");
				}
				builder.Append("\r\n");
			}

			return builder;
		}

		private StringBuilder AppendRigVmStructInfoMethods(UhtScriptStruct scriptStruct)
		{
			// if we have RigVM methods on this struct we need to 
			// declare the static method as well as the stub method
			if (scriptStruct.RigVMStructInfo != null)
			{
				string constPrefix = "";
				if (!scriptStruct.RigVMStructInfo.HasAnyExecuteContextMember || scriptStruct.RigVMStructInfo.IsPure)
				{
					constPrefix = "const ";
				}

				builder.Append("\tvirtual const UScriptStruct* GetExecuteContextStruct() const override { return ");
				builder.Append(scriptStruct.RigVMStructInfo.ExecuteContextType);
				builder.Append("::StaticStruct(); } \\\r\n");

				foreach (UhtRigVMMethodInfo methodInfo in scriptStruct.RigVMStructInfo.Methods)
				{
					if (methodInfo.IsPredicate)
					{
						builder.Append('\t').Append("struct ").Append(methodInfo.Name).Append("Struct \\\r\n");
						builder.Append("\t{ \\\r\n");
						builder.Append("\t\t").Append(methodInfo.Name).Append("Struct(){  } \\\r\n");
						builder.Append("\t\t").Append(methodInfo.Name).Append("Struct(FRigVMExtendedExecuteContext& InContext, FRigVMPredicateBranch InBranch){ Context = &InContext; Branch = InBranch; } \\\r\n");
						builder.Append("\t\t").Append(methodInfo.ReturnType).Append(" Execute(\\\r\n\t\t\t");
						builder.AppendParameterDecls(methodInfo.Parameters, false, ", \\\r\n\t\t\t", true, false);
						builder.Append("\t\t)  \\\r\n");
						builder.Append("\t\t{  \\\r\n");
						builder.Append("\t\t\tif (Branch.IsValid())  \\\r\n");
						builder.Append("\t\t\t{  \\\r\n");
						int parameterIndex = 0;
						foreach (UhtRigVMParameter parameter in methodInfo.Parameters)
						{
							string baseType = parameter.TypeOriginal().ToString();
							if (baseType.StartsWith("const", StringComparison.Ordinal))
							{
								baseType = baseType[5..].Trim();
							}

							if (baseType.EndsWith('&'))
							{
								baseType = baseType[..^1].Trim();
							}
							builder.Append("\t\t\t\t*(").Append(baseType).Append("*) Branch.MemoryHandles[")
								.Append(parameterIndex++).Append("].GetOutputData() = ")
								.Append(parameter.Name).Append(";  \\\r\n");

						}
						builder.Append("\t\t\t\tBranch.Execute(*Context);  \\\r\n");
						builder.Append("\t\t\t\treturn *(").Append(methodInfo.ReturnType).Append("*)Branch.MemoryHandles[").Append(methodInfo.Parameters.Count).Append("].GetInputData();  \\\r\n");
						builder.Append("\t\t\t}  \\\r\n");
						builder.Append("\t\t\treturn ").Append(methodInfo.Name).Append('(');
						builder.AppendParameterNames(methodInfo.Parameters, false, ", ", false, false);
						builder.Append("); \\\r\n");
						builder.Append("\t\t}  \\\r\n");
						builder.Append("\tprivate: \\\r\n");
						builder.Append("\t\tFRigVMExtendedExecuteContext* Context; \\\r\n");
						builder.Append("\t\tFRigVMPredicateBranch Branch; \\\r\n");
						builder.Append("\t};  \\\r\n");
					}
				}

				foreach (UhtRigVMMethodInfo methodInfo in scriptStruct.RigVMStructInfo.Methods)
				{
					if (methodInfo.IsPredicate)
					{
						continue;
					}

					builder.Append('\t').Append(methodInfo.DllStorage).Append(methodInfo.ReturnType).Append(' ').Append(methodInfo.Name).Append('(').Append(constPrefix).Append(scriptStruct.RigVMStructInfo.ExecuteContextType).Append("& InExecuteContext); \\\r\n");
					builder.Append("\tstatic ").Append(methodInfo.ReturnType).Append(' ').Append(methodInfo.DllStorage).Append("Static").Append(methodInfo.Name).Append("( \\\r\n");
					builder.Append("\t\t");
					if (!scriptStruct.RigVMStructInfo.HasAnyExecuteContextMember || scriptStruct.RigVMStructInfo.IsPure)
					{
						builder.Append("const ");
					}
					builder.Append(scriptStruct.RigVMStructInfo.ExecuteContextType).Append("& ").Append(RigVMExecuteContextParamName);
					builder.AppendParameterDecls(scriptStruct.RigVMStructInfo.Members, true, ", \\\r\n\t\t", true, false);

					foreach (UhtRigVMMethodInfo predicateInfo in scriptStruct.RigVMStructInfo.Methods)
					{
						if (predicateInfo.IsPredicate)
						{
							builder.Append(", \\\r\n\t\t").Append(predicateInfo.Name).Append("Struct& ").Append(predicateInfo.Name);
						}
					}

					builder.Append(" \\\r\n");
					builder.Append("\t); \\\r\n");

					builder.Append("\tFORCEINLINE_DEBUGGABLE static ").Append(methodInfo.ReturnType).Append(" RigVM").Append(methodInfo.Name).Append("( \\\r\n");
					builder.Append("\t\t");
					builder.Append(RigVMExecuteContextDeclaration).Append(", \\\r\n");
					builder.Append("\t\tFRigVMMemoryHandleArray RigVMMemoryHandles, \\\r\n");
					builder.Append("\t\tFRigVMPredicateBranchArray RigVMBranches \\\r\n");
					builder.Append("\t) \\\r\n");
					builder.Append("\t{ \\\r\n");

					if (scriptStruct.RigVMStructInfo.Members.Count > 0)
					{
						int operandIndex = 0;
						foreach (UhtRigVMParameter parameter in scriptStruct.RigVMStructInfo.Members)
						{
							string paramTypeOriginal = parameter.TypeOriginal(true);
							string paramNameOriginal = parameter.NameOriginal(false);
							string additionalParameters = String.Empty;
							if (parameter.IsLazy || (!parameter.Input && !parameter.Output && !parameter.Singleton))
							{
								additionalParameters = "RigVMExecuteContext.GetSlice().GetIndex()";
							}

							string getDataMethod = "GetInputData";
							if (parameter.IsLazy)
							{
								getDataMethod = $"GetDataLazily<{parameter.TypeOriginal(false, false)}>";
							}
							else if (parameter.Output)
							{
								getDataMethod = "GetOutputData";
							}
							else if (!parameter.Input && !parameter.Output && !parameter.Singleton)
							{
								getDataMethod = "GetPrivateData";
							}

							if (parameter.IsArray)
							{
								string extendedType = parameter.ExtendedType();

								if (!parameter.IsLazy)
								{
									builder
										.Append("\t\tTArray")
										.Append(extendedType)
										.Append("& ")
										.Append(paramNameOriginal)
										.Append(" = ")
										.Append("*(TArray")
										.Append(extendedType)
										.Append("*)");
								}
								else
								{
									builder
										.Append("\t\tconst ")
										.Append(paramTypeOriginal)
										.Append("& ")
										.Append(paramNameOriginal)
										.Append(" = ");
								}

								builder
									.Append("RigVMMemoryHandles[")
									.Append(operandIndex)
									.Append("].")
									.Append(getDataMethod)
									.Append('(')
									.Append(additionalParameters)
									.Append("); \\\r\n");
								operandIndex++;
							}
							else
							{
								string variableType = parameter.TypeVariableRef(true);
								string extractedType = parameter.TypeOriginal();

								if (parameter.IsEnumAsByte)
								{
									extractedType = parameter.TypeOriginal(true);
								}

								builder
									.Append("\t\t")
									.Append(variableType)
									.Append(' ')
									.Append(paramNameOriginal)
									.Append(" = ");

								if (!parameter.IsLazy)
								{
									builder
										.Append("*(")
										.Append(extractedType)
										.Append("*)");
								}

								builder
									.Append("RigVMMemoryHandles[")
									.Append(operandIndex)
									.Append("].")
									.Append(getDataMethod)
									.Append('(')
									.Append(additionalParameters)
									.Append("); \\\r\n");
								operandIndex++;
							}
						}
						builder.Append("\t\t \\\r\n");
					}

					int predicateId = 0;
					foreach (UhtRigVMMethodInfo predicateInfo in scriptStruct.RigVMStructInfo.Methods)
					{
						if (predicateInfo.IsPredicate)
						{
							builder.Append("\t\t").Append(predicateInfo.Name).Append("Struct ").Append(predicateInfo.Name).Append("Predicate(RigVMExecuteContext, RigVMBranches[").Append(predicateId++).Append("]); \\\r\n");
						}
					}

					builder.Append("\t\t").Append(methodInfo.ReturnPrefix()).Append("Static").Append(methodInfo.Name).Append("( \\\r\n");
					builder.Append("\t\t\tRigVMExecuteContext.GetPublicData<").Append(scriptStruct.RigVMStructInfo.ExecuteContextType).Append(">()");
					builder.AppendParameterNames(scriptStruct.RigVMStructInfo.Members, true, ", \\\r\n\t\t\t", false);
					foreach (UhtRigVMMethodInfo predicateInfo in scriptStruct.RigVMStructInfo.Methods)
					{
						if (predicateInfo.IsPredicate)
						{
							builder.Append(", \\\r\n\t\t\t").Append(predicateInfo.Name).Append("Predicate");
						}
					}
					builder.Append(" \\\r\n");
					builder.Append("\t\t); \\\r\n");
					builder.Append("\t} \\\r\n");
				}
			}

			return builder;
		}
		#endregion

		#region Script Struct Definition
		public StringBuilder AppendScriptStructDef(UhtObjectLinker linker, UhtScriptStruct scriptStruct)
		{
			UhtTypeInfo typeInfo = linker.TypeInfo;
			UhtModule module = linker.Module;
			UhtSession session = linker.Session;
			string registrationName = $"Z_Registration_Info_UScriptStruct_{scriptStruct.SourceName}";

			using UhtStaticsEmitter statics = new(builder, scriptStruct);

			// Everything from this point on will be part of the definition hash
			int hashCodeBlockStart = builder.Length;

			// Collect the properties
			using UhtDefineScopeAutoNexts<UhtProperty> propertyNexts = new(session, scriptStruct.Properties);
			UhtUsedDefineScopes<UhtProperty> properties = new(scriptStruct.Properties);
			UhtPropertyMemberContext context = new(linker, scriptStruct, propertyNexts.Nexts);

			// Declare the statics structure
			{
				builder.Append("struct UHT_STATICS\r\n");
				builder.Append("{\r\n");
				builder.AppendMirrorsForNoExportStructs(scriptStruct, 1, true);

				// Declare a function to access the size/alignment for NoExport cases as well, consteval should prevent this function having code in the binary
				builder.Append("\tstatic inline consteval int32 GetStructSize() { return DataSizeOf<").Append(scriptStruct.NamespaceExportName).Append(scriptStruct.SourceName).Append(">(); }\r\n");
				builder.Append("\tstatic inline consteval int16 GetStructAlignment() { return alignof(").Append(scriptStruct.NamespaceExportName).Append(scriptStruct.SourceName).Append("); }\r\n");

				// Meta data
				builder.AppendConditionalMetaData(scriptStruct, UhtNames.TypeId, context, properties, 1);

				// Properties
				builder.AppendPropertiesDecl(context, properties, propertyNexts.Nexts, 1);

				builder.AppendConstInitBlock(session, () =>
				{
					builder.Append("\tstatic UE_CONSTINIT_UOBJECT_DECL inline UE::CodeGen::ConstInit::TCompiledInObjectPtr<const FStructBaseChain> StructBases[] = {\r\n");
					if (scriptStruct.SuperScriptStruct is not null)
					{
						List<UhtScriptStruct> supers = [];
						for (UhtScriptStruct? super = scriptStruct.SuperScriptStruct; super is not null; super = super.SuperScriptStruct)
						{
							supers.Add(super);
						}
						foreach (UhtScriptStruct super in supers.AsEnumerable().Reverse())
						{
							builder.AppendLine($"\t\tUHT_STRUCT_BASE({linker.ConstInitSingletonRef(super)}), ");
						}
					}
					builder.AppendLine($"\t\tUHT_STRUCT_BASE({linker.ConstInitSingletonRef(scriptStruct)}), ");
					builder.Append("\t};\r\n");
				});

				if (scriptStruct.RigVMStructInfo != null && scriptStruct.RigVMStructInfo.Methods.Count > 0)
				{
					// Arrays of parameters per method - note that predicates and other functions read different lists
					foreach (UhtRigVMMethodInfo methodInfo in scriptStruct.RigVMStructInfo.Methods)
					{
						if (methodInfo.IsPredicate)
						{
							if (methodInfo.Parameters.Count == 0)
							{
								continue;
							}

							builder.Append($"\tstatic inline constexpr FRigVMCompiledInFunctionArgument RigVMFunctionParameters_{methodInfo.Name}[] = {{\r\n");
							foreach (UhtRigVMParameter parameter in methodInfo.Parameters)
							{
								builder.Append($"\t\t{{ .Name = TEXT(\"{parameter.NameOriginal()}\"), ")
									.Append($".Type = TEXT(\"{parameter.TypeOriginal()}\"), ")
									.Append($".Direction = ERigVMFunctionArgumentDirection::Input }},\r\n");
							}
							builder.Append($"\t\t{{ .Name = TEXT(\"Return\"),")
								.Append($".Type = TEXT(\"{methodInfo.ReturnType}\"),")
								.Append($".Direction = ERigVMFunctionArgumentDirection::Output, }}\r\n");
							builder.Append("\t};\r\n");
						}
						else
						{
							if (scriptStruct.RigVMStructInfo.Members.Count == 0)
							{
								continue;
							}

							builder.Append($"\tstatic inline constexpr FRigVMCompiledInFunctionArgument RigVMFunctionParameters_{methodInfo.Name}[] = {{\r\n");
							foreach (UhtRigVMParameter parameter in scriptStruct.RigVMStructInfo.Members)
							{
								builder.Append($"\t\t{{ .Name = TEXT(\"{parameter.NameOriginal()}\"), ")
									.Append($".Type = TEXT(\"{parameter.TypeOriginal()}\"), ")
									.Append($".Direction = ERigVMFunctionArgumentDirection::Input }},\r\n");
							}
							builder.Append("\t};\r\n");
						}
					}

					builder.Append("\tstatic inline constexpr FRigVMCompiledInFunction RigVMFunctions[] = {\r\n");
					foreach (UhtRigVMMethodInfo methodInfo in scriptStruct.RigVMStructInfo.Methods)
					{
						if (methodInfo.IsPredicate)
						{
							builder.Append($"\t\t{{ .MethodName = TEXT(\"{methodInfo.Name}\"), .Function = nullptr, \r\n");
						}
						else
						{
							builder.Append($"\t\t{{ .MethodName = TEXT(\"{scriptStruct::SourceName}::{methodInfo.Name}\"), \r\n")
								.Append($"\t\t\t.Function = &{scriptStruct.SourceName}::RigVM{methodInfo.Name}, \r\n");
						}

						if ((methodInfo.IsPredicate ? methodInfo.Parameters.Count : scriptStruct.RigVMStructInfo.Members.Count) > 0)
						{
							builder.Append($"\t\t\t.Parameters = MakeArrayView(RigVMFunctionParameters_{methodInfo.Name}),\r\n");
						}
						builder.Append("\t\t},\r\n");
					}
					builder.Append("\t};\r\n");
				}

				// New struct ops
				if (scriptStruct.ScriptStructFlags.HasAnyFlags(EStructFlags.Native))
				{
					builder.AppendConstInitBlock(session, () =>
					{
						builder.Append($"\tstatic inline UE_CONSTINIT_UOBJECT_DECL UScriptStruct::TCppStructOps<{scriptStruct.Namespace.FullSourceName}{scriptStruct.SourceName}> StructOps").Append("{};\r\n");
					});

					builder.AppendParamsBlock(session, () =>
					{
						builder.Append("\tstatic void* NewStructOps()\r\n");
						builder.Append("\t{\r\n");
						builder.Append($"\t\treturn (UScriptStruct::ICppStructOps*)new UScriptStruct::TCppStructOps<{scriptStruct.Namespace.FullSourceName}{scriptStruct.SourceName}>();\r\n");
						builder.Append("\t}\r\n");
					});
				}

				builder.AppendParamsBlock(session, () =>
				{
					builder.Append($"\tstatic const UECodeGen_Private::{scriptStruct.ParamsType} StructParams;\r\n");
				});

				if (scriptStruct.IsVerseField)
				{
					builder.AppendVniTypeDesc(scriptStruct);
				}
				builder.Append($"}}; // struct UHT_STATICS\r\n");
			}

			if (scriptStruct.ScriptStructFlags.HasAnyFlags(EStructFlags.Native))
			{
				// Inject static assert to verify that we do not add vtable
				if (scriptStruct.SuperScriptStruct != null)
				{
					builder
						.Append($"static_assert(std::is_polymorphic<{scriptStruct.FullyQualifiedSourceName}>() == std::is_polymorphic<{scriptStruct.SuperScriptStruct.FullyQualifiedSourceName}>()")
						.Append($", \"USTRUCT {scriptStruct.FullyQualifiedSourceName} cannot be polymorphic unless super {scriptStruct.SuperScriptStruct.FullyQualifiedSourceName} is polymorphic\");\r\n");
				}

				// Outer singleton
				builder.AppendConstInitBlock(session, () =>
				{
					builder.Append($"{module.Api}UScriptStruct* {scriptStruct.RegisteredSingletonName}(ETypeConstructPhase)\r\n");
					builder.Append("{\r\n");
					builder.Append($"\treturn &{scriptStruct.ConstInitSingletonName};\r\n");
					builder.Append("}\r\n");
				});

				// Inject implementation needed to support auto bindings of fast arrays
				if (scriptStruct.FastArrayProperty != null)
				{
					// The preprocessor conditional is written here instead of in FastArraySerializerImplementation.h
					// since it may evaluate differently in different modules, triggering warnings in IncludeTool.
					builder.Append("#if defined(UE_NET_HAS_IRIS_FASTARRAY_BINDING) && UE_NET_HAS_IRIS_FASTARRAY_BINDING\r\n");
					builder.Append("UE_NET_IMPLEMENT_FASTARRAY(").Append(scriptStruct.SourceName).Append(");\r\n");
					builder.Append("#else\r\n");
					builder.Append("UE_NET_IMPLEMENT_FASTARRAY_STUB(").Append(scriptStruct.SourceName).Append(");\r\n");
					builder.Append("#endif\r\n");
				}
			}

			// Populate the elements of the static structure
			{
				builder.AppendPropertiesDefs(context, properties, propertyNexts.Nexts, 0);

				// NOTE: This is temporary while the new VM doesn't match the value in the old VM
				string? verseDefaultName = scriptStruct.IsVerseField ? scriptStruct.GetVerseScopeAndName(UhtVerseNameMode.UnqualifiedWithSlashes) : null;
				string? verseQualifiedName = scriptStruct.IsVerseField ? scriptStruct.GetVerseScopeAndName(UhtVerseNameMode.QualifiedWithSlashes) : null;
				uint verseClassFlags = 0;
				if (scriptStruct.ScriptStructExportFlags.HasAnyFlags(UhtScriptStructExportFlags.VersePersonaConstructible))
				{
					verseClassFlags |= (uint)EVerseClassFlags.PersonaConstructible;
				}
				if (scriptStruct.ScriptStructExportFlags.HasAnyFlags(UhtScriptStructExportFlags.VerseTuple))
				{
					verseClassFlags |= (uint)EVerseClassFlags.Tuple;
				}

				builder.AppendConstInitBlock(session, () =>
				{
					builder.Append($"UE_CONSTINIT_UOBJECT_DECL TNoDestroy<U{scriptStruct.EngineClassName}> {scriptStruct.ConstInitSingletonName}{{NoDestroyConstEval,\r\n");
					builder.AppendConstInitObjectParams(scriptStruct, linker, 1);
					builder.Append("\tUE::CodeGen::ConstInit::FUFieldParams{},\r\n");
					builder.Append("\tUE::CodeGen::ConstInit::FStructParams{\r\n")
						.AppendLine($"\t\t.Super = {linker.ConstInitSingletonRef(scriptStruct.SuperScriptStruct)}, ")
						.Append("\t\t.BaseChain = MakeArrayView(UHT_STATICS::StructBases),\r\n")
						.Append("\t\t.ChildProperties =  UHT_STATICS::GetFirstProperty(),\r\n")
						.Append("\t\t.PropertiesSize = UHT_STATICS::GetStructSize(),\r\n")
						.Append("\t\t.MinAlignment = UHT_STATICS::GetStructAlignment(),\r\n")
						.Append("\t\tIF_WITH_METADATA(.MetaData = ").AppendMetaDataArrayView(scriptStruct.MetaData, UhtNames.StaticsTypeId, 0, ",)\r\n")
						.Append("\t},\r\n");
					builder.Append("\tUE::CodeGen::ConstInit::FScriptStructParams{\r\n")
						.Append($"\t\t.StructFlags = EStructFlags(0x{(uint)(scriptStruct.ScriptStructFlags & ~EStructFlags.ComputedFlags):X8}),\r\n")
						.Append(scriptStruct.ScriptStructFlags.HasAnyFlags(EStructFlags.Native)
							? "\t\t.StructOps = &UHT_STATICS::StructOps,\r\n"
							: null)
						.Append("\t},\r\n");
					if (scriptStruct.IsVerseField)
					{
						uint guidA = Crc.StriHash(scriptStruct.EngineName);
						uint guidB = Crc.StriHash(scriptStruct.Package.EngineName);
						builder.Append("\tUE::CodeGen::ConstInit::FVerseStructParams{\r\n")
							.Append($"\t\t.GuidA = {guidA},\r\n")
							.Append($"\t\t.GuidB = {guidB},\r\n")
							.Append("\t\t.QualifiedName = ");
						if (verseDefaultName!.Equals(verseQualifiedName, StringComparison.Ordinal))
						{
							builder.Append($"UTF8TEXT(\"{verseQualifiedName}\"),\r\n");
						}
						else
						{
							builder.Append($"IF_WITH_VERSE_VM(UTF8TEXT(\"{verseDefaultName}\"), UTF8TEXT(\"{verseQualifiedName}\")),\r\n");
						}
						builder.Append("\t\t.NativeTypeDesc = &UHT_STATICS::NativeTypeDesc,\r\n");
						builder.Append($"\t\t.VerseClassFlags = {verseClassFlags},\r\n");
						builder.Append("},\r\n");
					}
					builder.Append("};\r\n");
				});

				builder.AppendParamsBlock(session, () =>
				{
					builder.Append($"const UECodeGen_Private::{scriptStruct.ParamsType} UHT_STATICS::StructParams = {{\r\n");
					if (scriptStruct.IsVerseField)
					{
						builder.Append("\t{\r\n");
					}
					builder.Append($"\t(FTypeConstructFunc*){scriptStruct.Package.RegisteredSingletonName},\r\n");
					builder.Append($"\t{scriptStruct.SuperScriptStruct!.RegisteredSingletonName},\r\n");
					if (scriptStruct.ScriptStructFlags.HasAnyFlags(EStructFlags.Native))
					{
						builder.Append("\t&NewStructOps,\r\n");
					}
					else
					{
						builder.Append("\tnullptr,\r\n");
					}
					builder.Append($"\t{scriptStruct.EngineName.Utf8Literal},\r\n");
					builder.AppendArrayPtrLine(properties, UhtNames.StaticsPropPointersId, 1, ",\r\n");
					builder.AppendArrayCountLine(properties, UhtNames.StaticsPropPointersId, 1, ",\r\n");
					builder.Append("\tDataSizeOf<").Append(scriptStruct.NamespaceExportName).Append(scriptStruct.SourceName).Append(">(),\r\n");
					builder.Append("\talignof(").Append(scriptStruct.NamespaceExportName).Append(scriptStruct.SourceName).Append("),\r\n");
					builder.Append($"\t{scriptStruct.ObjectFlags},\r\n");
					builder.Append($"\tEStructFlags(0x{(uint)(scriptStruct.ScriptStructFlags & ~EStructFlags.ComputedFlags):X8}),\r\n");
					builder.Append('\t').AppendMetaDataParams(scriptStruct, UhtNames.StaticsTypeId).Append("\r\n");
					if (scriptStruct.IsVerseField)
					{
						builder.Append("\t},\r\n");

						if (verseDefaultName!.Equals(verseQualifiedName, StringComparison.Ordinal))
						{
							builder.Append($"\t\"{verseQualifiedName}\",\r\n");
						}
						else
						{
							builder.Append("\t#if WITH_VERSE_VM\r\n");
							builder.Append($"\t\"{verseDefaultName}\",\r\n");
							builder.Append("\t#else\r\n");
							builder.Append($"\t\"{verseQualifiedName}\",\r\n");
							builder.Append("\t#endif\r\n");
						}
						builder.Append("\t&UHT_STATICS::NativeTypeDesc,\r\n");
						builder.Append($"\t{verseClassFlags},\r\n");
					}
					builder.Append("};\r\n");
				});
			}

			// Generate the registration function
			builder.AppendParamsBlock(session, () =>
			{
				builder.Append("static FStructRegistrationInfo ").Append(registrationName).Append(";\r\n");
				builder.Append($"U{scriptStruct.EngineLinkClassName}* {scriptStruct.RegisteredSingletonName}(ETypeConstructPhase Phase)\r\n");
				builder.Append("{\r\n");
				string innerSingletonName;
				if (scriptStruct.ScriptStructFlags.HasAnyFlags(EStructFlags.Native))
				{
					builder.Append("\tif (Phase == ETypeConstructPhase::Outer)\r\n");
					builder.Append("\t{\r\n");
					builder.Append("\t\tif (!").Append(registrationName).Append(".OuterSingleton)\r\n");
					builder.Append("\t\t{\r\n");
					builder.Append($"\t\t\t{registrationName}.OuterSingleton = GetStaticStruct({scriptStruct.RegisteredSingletonName}, (UObject*){scriptStruct.Package.RegisteredSingletonName}(ETypeConstructPhase::Outer), TEXT(\"{scriptStruct.EngineName}\"));\r\n");

					// if this struct has RigVM methods - we need to register the method to our central
					// registry on construction of the static struct
					if (scriptStruct.RigVMStructInfo != null && scriptStruct.RigVMStructInfo.Methods.Count > 0)
					{
						builder.Append($"\t\t\tFRigVMRegistry::Get().RegisterCompiledInStruct({registrationName}.OuterSingleton, MakeArrayView(UHT_STATICS::RigVMFunctions));\r\n");
					}

					builder.Append("\t\t}\r\n");
					builder.Append("\t\treturn ").Append(registrationName).Append(".OuterSingleton;\r\n");
					builder.Append("\t}\r\n");
					innerSingletonName = $"{registrationName}.InnerSingleton";
				}
				else
				{
					builder.Append("\tstatic UScriptStruct* ReturnStruct = nullptr;\r\n");
					innerSingletonName = "ReturnStruct";
				}
				builder.Append("\tif (!").Append(innerSingletonName).Append(")\r\n");
				builder.Append("\t{\r\n");
				if (scriptStruct.IsVerseField)
				{
					builder.Append("\t\tVerse::CodeGen::Private::ConstructUVerseStruct(").Append(innerSingletonName).Append(", UHT_STATICS::StructParams);\r\n");
				}
				else
				{
					builder.Append("\t\tUECodeGen_Private::ConstructUScriptStruct(").Append(innerSingletonName).Append(", UHT_STATICS::StructParams);\r\n");
				}
				builder.Append("\t}\r\n");
				builder.Append($"\treturn CastChecked<U{scriptStruct.EngineClassName}>({innerSingletonName});\r\n");
				builder.Append("}\r\n");
			});

			using (UhtRentedPoolBuffer<char> borrowBuffer = builder.RentPoolBuffer(hashCodeBlockStart, builder.Length - hashCodeBlockStart))
			{
				typeInfo.Objects[scriptStruct.ObjectTypeIndex].Hash = IoHash.Compute<char>(borrowBuffer.Buffer.Memory.Span);
			}

			// if this struct has RigVM methods we need to implement both the 
			// virtual function as well as the stub method here.
			// The static method is implemented by the user using a macro.
			if (scriptStruct.RigVMStructInfo != null)
			{
				string constPrefix = "";
				if (!scriptStruct.RigVMStructInfo.HasAnyExecuteContextMember || scriptStruct.RigVMStructInfo.IsPure)
				{
					constPrefix = "const ";
				}

				foreach (UhtRigVMMethodInfo methodInfo in scriptStruct.RigVMStructInfo.Methods)
				{
					if (methodInfo.IsPredicate)
					{
						continue;
					}

					builder
						.Append(methodInfo.ReturnType)
						.Append(' ')
						.Append(scriptStruct.Namespace.FullSourceName)
						.Append(scriptStruct.SourceName)
						.Append("::")
						.Append(methodInfo.Name)
						.Append("()\r\n");
					builder.Append("{\r\n");
					if (String.IsNullOrEmpty(scriptStruct.RigVMStructInfo.ExecuteContextMember))
					{
						builder.Append('\t').Append(scriptStruct.RigVMStructInfo.ExecuteContextType).Append(" TemporaryExecuteContext;\r\n");
					}
					else
					{
						builder.Append('\t').Append(scriptStruct.RigVMStructInfo.ExecuteContextType).Append("& TemporaryExecuteContext = ").Append(scriptStruct.RigVMStructInfo.ExecuteContextMember).Append(";\r\n");
					}

					builder.Append("\tTemporaryExecuteContext.Initialize();\r\n");
					builder.Append('\t');
					if (methodInfo.ReturnType != "void")
					{
						builder.Append("return ");
					}
					builder
						.Append(methodInfo.Name)
						.Append("(TemporaryExecuteContext);\r\n")
						.Append("}\r\n");

					builder
						.Append(methodInfo.ReturnType)
						.Append(' ')
						.Append(scriptStruct.Namespace.FullSourceName)
						.Append(scriptStruct.SourceName)
						.Append("::")
						.Append(methodInfo.Name)
						.Append('(')
						.Append(constPrefix)
						.Append(scriptStruct.RigVMStructInfo.ExecuteContextType)
						.Append("& InExecuteContext)\r\n");
					builder.Append("{\r\n");

					foreach (UhtRigVMParameter parameter in scriptStruct.RigVMStructInfo.Members)
					{
						if (!parameter.RequiresCast())
						{
							continue;
						}
						builder.Append('\t').Append(parameter.CastType).Append(' ').Append(parameter.CastName).Append('(').Append(parameter.Name).Append(");\r\n");
					}

					foreach (UhtRigVMMethodInfo predicateInfo in scriptStruct.RigVMStructInfo.Methods)
					{
						if (predicateInfo.IsPredicate)
						{
							builder.Append('\t').Append(predicateInfo.Name).Append("Struct ").Append(predicateInfo.Name).Append("Predicate; \r\n");
						}
					}

					builder.Append('\t').Append(methodInfo.ReturnPrefix()).Append("Static").Append(methodInfo.Name).Append("(\r\n");
					builder.Append("\t\tInExecuteContext");
					builder.AppendParameterNames(scriptStruct.RigVMStructInfo.Members, true, ",\r\n\t\t", true);

					foreach (UhtRigVMMethodInfo predicateInfo in scriptStruct.RigVMStructInfo.Methods)
					{
						if (predicateInfo.IsPredicate)
						{
							builder.Append(", \r\n\t\t").Append(predicateInfo.Name).Append("Predicate");
						}
					}

					builder.Append("\r\n");
					builder.Append("\t);\r\n");
					builder.Append("}\r\n");
				}
			}
			return builder;
		}
		#endregion
	}
}
