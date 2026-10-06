// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen
{
	/// <summary>
	/// Represents what parts of an export will be generated
	/// </summary>
	[Flags]
	public enum UhtExportTypeMode
	{
		/// <summary>
		/// Nothing will be generated
		/// </summary>
		None = 0,

		/// <summary>
		/// Any declarations that need to included in the header file
		/// </summary>
		Declarations = 0x1,

		/// <summary>
		/// Any definitions that need to be included in the cpp file
		/// </summary>
		Definitions = 0x2,

		/// <summary>
		/// Declarations and definitions are to be exported (used for anonymous types exported to the package file)
		/// </summary>
		All = Declarations | Definitions,
	}

	/// <summary>
	/// Helper methods for testing flags.  These methods perform better than the generic HasFlag which hits
	/// the GC and stalls.
	/// </summary>
	public static class UhtExportTypeModeExtensions
	{

		/// <summary>
		/// Test to see if any of the specified flags are set
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <returns>True if any of the flags are set</returns>
		public static bool HasAnyFlags(this UhtExportTypeMode inFlags, UhtExportTypeMode testFlags)
		{
			return (inFlags & testFlags) != 0;
		}

		/// <summary>
		/// Test to see if all of the specified flags are set
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <returns>True if all the flags are set</returns>
		public static bool HasAllFlags(this UhtExportTypeMode inFlags, UhtExportTypeMode testFlags)
		{
			return (inFlags & testFlags) == testFlags;
		}

		/// <summary>
		/// Test to see if a specific set of flags have a specific value.
		/// </summary>
		/// <param name="inFlags">Current flags</param>
		/// <param name="testFlags">Flags to test for</param>
		/// <param name="matchFlags">Expected value of the tested flags</param>
		/// <returns>True if the given flags have a specific value.</returns>
		public static bool HasExactFlags(this UhtExportTypeMode inFlags, UhtExportTypeMode testFlags, UhtExportTypeMode matchFlags)
		{
			return (inFlags & testFlags) == matchFlags;
		}
	}

	/// <summary>
	/// Type of constructor on the class regardless of explicit or generated.
	/// </summary>
	internal enum UhtConstructorType
	{
		ObjectInitializer,
		Default,
		ForbiddenDefault,
	}

	/// <summary>
	/// Collection of all registrations for a specific package
	/// </summary>
	internal sealed class UhtPackageRegistrations
	{
		public List<UhtEnum> Enumerations { get; } = [];
		public List<UhtScriptStruct> ScriptStructs { get; } = [];
		public List<UhtScriptStruct> RigVMStructs { get; } = [];
		public List<UhtClass> Classes { get; } = [];
		public List<UhtPartial> Partials { get; } = [];
	}

	internal sealed class UhtRegistrations
	{
		private readonly Dictionary<UhtPackage, UhtPackageRegistrations> _packageRegistrations = [];

		public UhtPackageRegistrations GetOrAdd(UhtField fieldObj)
		{
			UhtPackage package = fieldObj.Package;
			if (_packageRegistrations.TryGetValue(package, out UhtPackageRegistrations? registrations))
			{
				return registrations;
			}
			registrations = new();
			_packageRegistrations.Add(package, registrations);
			return registrations;
		}

		public UhtPackageRegistrations? TryGet(UhtPackage package)
		{
			return _packageRegistrations.TryGetValue(package, out UhtPackageRegistrations? registrations) ? registrations : null;
		}
	}

	class UhtPackageCodeGenerator(UhtObjectLinker linker)
	{
		public static string HeaderCopyright =
			"// Copyright Epic Games, Inc. All Rights Reserved.\r\n" +
			"/*===========================================================================\r\n" +
			$"\tGenerated code exported from {Assembly.GetExecutingAssembly().GetName().Name} v{Assembly.GetExecutingAssembly().GetName().Version}.\r\n" +
			"\tDO NOT modify this manually! Edit the corresponding .h files instead!\r\n" +
			"===========================================================================*/\r\n" +
			"\r\n";

		public static string RequiredCPPIncludes = "#include \"UObject/GeneratedCppIncludes.h\"\r\n";

		public static string EnableDeprecationWarnings = "PRAGMA_ENABLE_DEPRECATION_WARNINGS";
		public static string DisableDeprecationWarnings = "PRAGMA_DISABLE_DEPRECATION_WARNINGS";

		public bool SaveExportedHeaders => Module.Module.SaveExportedHeaders;

		public UhtObjectLinker Linker { get; } = linker;
		public UhtSession Session => Linker.Session;
		public UhtTypeInfo TypeInfo => Linker.TypeInfo;
		public UhtModule Module => Linker.Module;
		public virtual UhtExportTypeMode ExportTypeMode => UhtExportTypeMode.None;
		protected readonly UhtPreprocessorDefineFactory DefineFactory = new(new(linker.Module, linker.HeaderFile));

		protected StringBuilder AppendExports(StringBuilder builder, UhtReferenceCollector references)
		{

			// We only generate package registrations for anything generating definitions
			UhtRegistrations? registrations = null;
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Definitions))
			{
				registrations = new();
			}

			// Export all the export types in the collector
			foreach (UhtField field in references.ExportTypes)
			{
				if (field is UhtEnum enumObj)
				{
					ExportEnum(builder, enumObj);
					registrations?.GetOrAdd(enumObj).Enumerations.Add(enumObj);
				}
				else if (field is UhtScriptStruct scriptStructObj)
				{
					ExportScriptStruct(builder, scriptStructObj);
					if (registrations != null && scriptStructObj.ScriptStructFlags.HasAnyFlags(EStructFlags.Native))
					{
						registrations.GetOrAdd(scriptStructObj).ScriptStructs.Add(scriptStructObj);
						if (scriptStructObj.RigVMStructInfo != null && scriptStructObj.RigVMStructInfo.Methods.Count > 0)
						{
							registrations.GetOrAdd(scriptStructObj).RigVMStructs.Add(scriptStructObj);
						}
					}
				}
				else if (field is UhtPartial partialObj)
				{
					ExportPartial(builder, partialObj);
					registrations?.GetOrAdd(partialObj).Partials.Add(partialObj);
				}
				else if (field is UhtFunction functionObj)
				{
					ExportFunction(builder, functionObj);
				}
				else if (field is UhtClass classObj)
				{
					if (!classObj.ClassFlags.HasAnyFlags(EClassFlags.Intrinsic))
					{
						ExportClass(builder, classObj);
						if (classObj.ClassType == UhtClassType.Interface && classObj.IsVerseField)
						{
							ExportVerseInterfaceProxy(builder, classObj);
						}
						registrations?.GetOrAdd(classObj).Classes.Add(classObj);
					}
				}
			}

			// Append the package registrations
			if (registrations != null)
			{
				foreach (UhtPackage package in Module.Packages)
				{
					builder.AppendPackageRegistration(Linker, package, registrations);
				}
			}
			return builder;
		}

		private void ExportEnum(StringBuilder builder, UhtEnum enumObj)
		{
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Declarations))
			{
				using UhtCodeBlockComment blockComment = new(builder, enumObj);
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, enumObj.DefineScope);
				builder.AppendEnumDecl(Module, enumObj);
			}
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Definitions))
			{
				using UhtCodeBlockComment blockComment = new(builder, enumObj);
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, enumObj.DefineScope);
				builder.AppendEnumDef(Linker, enumObj);
			}
		}

		private void ExportScriptStruct(StringBuilder builder, UhtScriptStruct scriptStructObj)
		{
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Declarations))
			{
				if (scriptStructObj.ScriptStructFlags.HasAnyFlags(EStructFlags.Native))
				{
					using UhtCodeBlockComment blockComment = new(builder, scriptStructObj);
					using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, scriptStructObj.DefineScope);
					builder.AppendScriptStructDecl(DefineFactory, scriptStructObj);
				}
			}
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Definitions))
			{
				using UhtCodeBlockComment blockComment = new(builder, scriptStructObj);
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, scriptStructObj.DefineScope);
				builder.AppendScriptStructDef(Linker, scriptStructObj);
				Session.Tables!.CodeGeneratorInjectorTable.Inject(builder, scriptStructObj, UhtCodeGeneratorInjectionLocation.Source);
			}
		}

		private void ExportPartial(StringBuilder builder, UhtPartial partialObj)
		{
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Declarations))
			{
				using UhtCodeBlockComment blockComment = new(builder, partialObj);
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, partialObj.DefineScope);
				builder.AppendPartialDecl(DefineFactory, partialObj);
			}
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Definitions))
			{
				using UhtCodeBlockComment blockComment = new(builder, partialObj);
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, partialObj.DefineScope);
				builder.AppendPartialDef(Linker, partialObj);
			}
		}

		protected virtual void ExportFunction(StringBuilder builder, UhtFunction functionObj)
		{
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Definitions))
			{
				// The functions contained in the export types includes the delegates defined at the
				// package level AND any delegates defined inside a struct.
				using UhtCodeBlockComment blockComment = new(builder, functionObj);
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, functionObj.DefineScope);
				builder.AppendFunction(Linker, functionObj, ReadOnlyMemory<UhtDefineScopeNext<UhtFunction>>.Empty, false, false);
			}
		}

		private void ExportClass(StringBuilder builder, UhtClass classObj)
		{
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Declarations))
			{
				using UhtCodeBlockComment blockComment = new(builder, classObj);
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, classObj.DefineScope);
				builder.AppendClassDecl(DefineFactory, classObj);
			}
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Definitions))
			{
				// Collect the functions to be exported
				List<UhtFunction> sortedFunctions = [.. classObj.Functions];
				sortedFunctions.Sort((x, y) => StringComparerUE.OrdinalIgnoreCase.Compare(x.EngineName, y.EngineName));
				UhtUsedDefineScopes<UhtFunction> functions = new(sortedFunctions);
				using UhtDefineScopeAutoNexts<UhtFunction> functionNexts = new(Session, functions.Instances);

				// Output any functions
				for (int index = 0; index < functions.Instances.Count; index++)
				{
					builder.AppendClassFunction(Linker, classObj, functions.Instances[index], functionNexts.GetNexts(index));
				}

				{
					using UhtCodeBlockComment blockComment = new(builder, classObj);
					using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, classObj.DefineScope);
					builder.AppendClassDef(Linker, classObj, functions, functionNexts.GetNexts(-1));
					Session.Tables!.CodeGeneratorInjectorTable.Inject(builder, classObj, UhtCodeGeneratorInjectionLocation.Source);
				}
			}
		}

		private void ExportVerseInterfaceProxy(StringBuilder builder, UhtClass classObj)
		{
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Declarations))
			{
				using UhtCodeBlockComment blockComment = new(builder, classObj, "Verse Interface Proxy");
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, classObj.DefineScope);
				builder.AppendNativeInterfaceVerseProxyDecl(classObj);
			}
			if (ExportTypeMode.HasAnyFlags(UhtExportTypeMode.Definitions))
			{
				using UhtCodeBlockComment blockComment = new(builder, classObj, "Verse Interface Proxy Functions");
				using UhtPreprocessorConditionalBlock macroBlockEmitter = new(builder, classObj.DefineScope);
				builder.AppendNativeInterfaceVerseProxyFunctionDefs(classObj);
			}
		}
	}

	/// <summary>
	/// Helper formatting methods
	/// </summary>
	static class UhtCodeGeneratorStringBuilderExtensions
	{
		extension(StringBuilder builder)
		{
			internal StringBuilder AppendLinkingMacros(UhtSession session, IReadOnlyList<UhtModule> sortedReferencedModules)
			{
				if (sortedReferencedModules.Count == 0)
				{
					return builder;
				}

				builder.AppendConstInitBlock(session, () =>
				{
					builder.AppendLine("// Monolithic linking macros");
					builder.AppendLine("#if IS_MONOLITHIC");
					foreach (UhtModule otherModule in sortedReferencedModules)
					{
						builder.AppendLine($"#define UHT_LINK_{otherModule.ShortName}(MODULE_INDEX, OBJECT_INDEX, POINTER) POINTER");
					}

					builder.AppendLine("// Modular linking macros");
					builder.AppendLine("#else // IS_MONOLITHIC");
					foreach (UhtModule otherModule in sortedReferencedModules)
					{
						builder.AppendLine($"#define UHT_LINK_{otherModule.ShortName}(MODULE_INDEX, OBJECT_INDEX, POINTER) UE::CodeGen::ConstInit::FCompiledInObjectReference{{ MODULE_INDEX, OBJECT_INDEX }}");
					}
					builder.AppendLine("#endif // IS_MONOLITHIC");
				});
				return builder;
			}

			internal StringBuilder AppendLinkingMacrosUndef(UhtSession session, IReadOnlyList<UhtModule> sortedReferencedModules)
			{
				if (sortedReferencedModules.Count == 0)
				{
					return builder;
				}

				builder.AppendConstInitBlock(session, () =>
				{
					foreach (UhtModule otherModule in sortedReferencedModules)
					{
						builder.AppendLine($"#undef UHT_LINK_{otherModule.ShortName}");
					}
				});
				return builder;
			}

			/// <summary>
			/// Append a forward declaration for the field
			/// </summary>
			/// <param name="field"></param>
			/// <returns></returns>
			internal StringBuilder AppendForwardDeclarationWithNamespace(UhtField field)
			{
				return field.Namespace.AppendSingleLine(builder, (builder) => builder.AppendForwardDeclaration(field));
			}

			/// <summary>
			/// Appends a structure initialization expression for a constant-initialized UObject, followed
			/// by a comma and newline for use in a larger aggregate initialization expression
			/// </summary>
			/// <param name="field"></param>
			/// <param name="linker"></param>
			/// <param name="tabs"></param>
			/// <param name="additionalObjectFlags"></param>
			/// <returns></returns>
			public StringBuilder AppendConstInitObjectParams(UhtField field, IUhtObjectLinker linker, int tabs, string? additionalObjectFlags = null)
			{
				if (field == field.Session.UClass)
				{
					builder.AppendLine($"{tabs.Tabs}UE::CodeGen::ConstInit::EClass::Class, ");
				}
				else if (field == field.Session.UObject)
				{
					builder.AppendLine($"{tabs.Tabs}UE::CodeGen::ConstInit::EObject::Object, ");
				}
				builder.Append($"{tabs.Tabs}UE::CodeGen::ConstInit::FObjectParams{{\r\n");
				builder.Append($"{(tabs + 1).Tabs}.Flags = {field.ObjectFlags}{additionalObjectFlags},\r\n");
				// Can't take a pointer to Class to initialize itself because of TNoDestroy, null class signals to take the address of Class in the constructor 
				if (field != field.EngineClass)
				{
					builder.AppendLine($"{(tabs + 1).Tabs}.Class = {linker.ConstInitSingletonRef(field.EngineClass)}, ");
				}
				UhtObject? outer = field.Outer as UhtObject;
				if (outer is UhtPartial partial)
				{
					outer = partial.OwnerClass;
				}
				builder.Append($"{(tabs + 1).Tabs}.NameUTF8 = UTF8TEXT({field.EngineName.Utf8Literal}),\r\n");
				builder.AppendLine($"{(tabs + 1).Tabs}.Outer = {linker.ConstInitSingletonRef(outer)},");
				builder.Append($"{tabs.Tabs}}},\r\n");
				return builder;
			}

			/// <summary>
			/// Append the parameter names for a function
			/// </summary>
			/// <param name="function">Function in question</param>
			/// <returns>Destination builder</returns>
			public StringBuilder AppendFunctionThunkParameterNames(UhtFunction function)
			{
				UhtFirstAppend firstAppend = new(builder);
				foreach (UhtProperty property in function.ParameterProperties.Span)
				{
					firstAppend.AppendNotFirst(",");
					bool needsGCBarrier = property.NeedsGCBarrierWhenPassedToFunction();
					if (needsGCBarrier)
					{
						builder.Append("P_ARG_GC_BARRIER(");
					}
					builder.AppendFunctionThunkParameterArg(property);
					if (needsGCBarrier)
					{
						builder.Append(')');
					}
				}
				return builder;
			}
		}
	}

	static class UhtCodeGeneratorTypeExtensions
	{
		extension(UhtType typeObj)
		{
			internal string NotifyTypeName => typeObj switch
			{
				UhtProperty property => property.SourceName,
				UhtFunction function => function.CppImplName,
				_ => throw new UhtIceException("Unexpected type in notification code generation"),
			};
		}

		extension(UhtEnum enumObj)
		{

			/// <summary>
			/// Return the name of the enum params
			/// </summary>
			internal string ParamsType => enumObj.IsVerseField ? "FVerseEnumParams" : "FEnumParams";
		}

		extension(UhtField fieldObj)
		{

			/// <summary>
			/// Returns the UE object flags used to create the field
			/// </summary>
			internal string ObjectFlags => fieldObj.IsVerseField && fieldObj is UhtEnum ? "RF_Public|RF_MarkAsNative" : "RF_Public|RF_Transient|RF_MarkAsNative";
		}

		extension(UhtStruct structObj)
		{

			/// <summary>
			/// Return the name of the struct params
			/// </summary>
			internal string ParamsType => structObj.IsVerseField ? "FVerseStructParams" : "FStructParams";
		}

		extension(UhtFunction functionObj)
		{
			/// <summary>
			/// Return the name of the function params type
			/// </summary>
			internal string ParamsType
			{
				get
				{
					switch (functionObj.FunctionType)
					{
						case UhtFunctionType.Function:
							return functionObj.IsVerseField ? "FVerseFunctionParams" : "FFunctionParams";
						case UhtFunctionType.Delegate:
							return "FDelegateFunctionParams";
						case UhtFunctionType.SparseDelegate:
							return "FSparseDelegateFunctionParams";
						default:
							throw new NotImplementedException();
					}
				}
			}

			/// <summary>
			/// Return the name of the function constructor
			/// </summary>
			internal string ConstructorName
			{
				get
				{
					switch (functionObj.FunctionType)
					{
						case UhtFunctionType.Function:
							return functionObj.IsVerseField ? "Verse::CodeGen::Private::ConstructUVerseFunction" : "UECodeGen_Private::ConstructUFunction";
						case UhtFunctionType.Delegate:
							return "UECodeGen_Private::ConstructUDelegateFunction";
						case UhtFunctionType.SparseDelegate:
							return "UECodeGen_Private::ConstructUSparseDelegateFunction";
						default:
							throw new NotImplementedException();
					}
				}
			}
		}

		extension(UhtClass classObj)
		{
			internal bool NeedFieldNotifyCodeGen =>
				!classObj.ClassExportFlags.HasAnyFlags(UhtClassExportFlags.HasCustomFieldNotify) &&
				classObj.ClassExportFlags.HasAnyFlags(UhtClassExportFlags.HasFieldNotify);

			/// <summary>
			/// Return the name of the class params
			/// </summary>
			internal string ParamsType => classObj.IsVerseField ? "FVerseClassParams" : "FClassParams";

			/// <summary>
			/// Return the type of constructor the class will have regardless of if one has been explicitly 
			/// declared or will be generated.
			/// </summary>
			internal UhtConstructorType ConstructorType
			{
				get
				{
					if (!classObj.ClassExportFlags.HasAnyFlags(UhtClassExportFlags.HasConstructor))
					{

						// Assume super class has OI constructor, this may not always be true but we should always be able to check this.
						// In any case, it will default to old behavior before we even checked this.
						bool superClassObjectInitializerConstructorDeclared = true;
						UhtClass? superClass = classObj.SuperClass;
						if (superClass != null)
						{
							if (!superClass.HeaderFile.IsNoExportTypes)
							{
								superClassObjectInitializerConstructorDeclared = superClass.ConstructorType == UhtConstructorType.ObjectInitializer;
							}
						}

						if (superClassObjectInitializerConstructorDeclared)
						{
							return UhtConstructorType.ObjectInitializer;
						}
						else
						{
							return UhtConstructorType.Default;
						}
					}
					else
					{
						if (classObj.ClassExportFlags.HasAnyFlags(UhtClassExportFlags.HasObjectInitializerConstructor))
						{
							return UhtConstructorType.ObjectInitializer;
						}
						else if (classObj.ClassExportFlags.HasAnyFlags(UhtClassExportFlags.HasDefaultConstructor))
						{
							return UhtConstructorType.Default;
						}
						else
						{
							return UhtConstructorType.ForbiddenDefault;
						}
					}
				}
			}

			internal UhtUsedDefineScopes<UhtType> GetFieldNotifyTypes()
			{
				List<UhtType> notifyTypes = [..classObj.Children.Where(x =>
				{
					if (x is UhtProperty property)
					{
						return property.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.FieldNotify);
					}
					else if (x is UhtFunction function)
					{
						return function.FunctionExportFlags.HasAnyFlags(UhtFunctionExportFlags.FieldNotify);
					}
					else
					{
						return false;
					}
				})];

				// We want properties followed by functions
				notifyTypes.SortBy(x => (x is UhtProperty ? 0 : 1) * (int)UhtDefineScope.ScopeCount + x.DefineScope);
				return new(notifyTypes);
			}

			internal UhtUsedDefineScopes<UhtProperty> GetAutoGetterSetterProperties()
			{
				UhtUsedDefineScopes<UhtProperty> properties = new(classObj.Properties.Where(
					x => x.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.GetterSpecifiedAuto | UhtPropertyExportFlags.SetterSpecifiedAuto
					)));
				return properties;
			}

			/// <summary>
			/// A list of sparse data structs that should export accessors for this class.
			/// This list excludes anything that has already been exported by the super class.
			/// </summary>
			/// <returns>Enumeration of structs</returns>
			internal IEnumerable<UhtScriptStruct> GetSparseDataStructsToExport()
			{
				string[]? sparseDataTypes = classObj.MetaData.GetStringArray(UhtNames.SparseClassDataTypes);
				if (sparseDataTypes != null)
				{
					HashSet<string> baseSparseDataTypes = new(classObj.SuperClass?.MetaData.GetStringArray(UhtNames.SparseClassDataTypes) ?? [], StringComparer.OrdinalIgnoreCase);
					foreach (string sparseDataType in sparseDataTypes)
					{
						UhtScriptStruct? sparseScriptStruct = classObj.FindEngineType(UhtFindOptions.ScriptStruct | UhtFindOptions.NoSelf, sparseDataType) as UhtScriptStruct;
						while (sparseScriptStruct != null && !baseSparseDataTypes.Contains(sparseScriptStruct.EngineName))
						{
							yield return sparseScriptStruct;
							sparseScriptStruct = sparseScriptStruct.SuperScriptStruct;
						}
					}
				}
			}

			internal IEnumerable<UhtProperty> EnumerateReplicatedProperties(bool includeSuper)
			{
				if (includeSuper && classObj.SuperClass != null)
				{
					foreach (UhtProperty property in classObj.SuperClass.EnumerateReplicatedProperties(true))
					{
						yield return property;
					}
				}

				foreach (UhtProperty property in classObj.Properties)
				{
					if (property.PropertyFlags.HasAnyFlags(EPropertyFlags.Net))
					{
						yield return property;
					}
				}
			}
		}

		extension(UhtModule module)
		{
			internal UhtCppIdentifier VniModuleStatics => new("Z_VerseRegistration_", module.Module.Name, "_Statics");

			// NOTE: This name is generated by V_CPP_MODULE_PACKAGEDESC_NAME macro
			internal UhtCppIdentifier VniPackageDesc => new("UHTAutoModule_", module.Module.Name, "_PackageDesc");
		}
	}
}
