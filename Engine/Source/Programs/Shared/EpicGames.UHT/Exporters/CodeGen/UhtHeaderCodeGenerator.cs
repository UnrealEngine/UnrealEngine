// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen
{
	class UhtHeaderCodeGenerator(UhtObjectLinker linker) : UhtPackageCodeGenerator(linker)
	{

		public readonly UhtHeaderFile HeaderFile = linker.HeaderFile;
		public UhtHeaderFileID FileID { get; } = new(linker.HeaderFile);

		#region Function helper methods
		/// <summary>
		/// Type of constructor on the class regardless of explicit or generated.
		/// </summary>
		protected enum ConstructorType
		{
			ObjectInitializer,
			Default,
			ForbiddenDefault,
		}

		/// <summary>
		/// Return the type of constructor the class will have regardless of if one has been explicitly 
		/// declared or will be generated.
		/// </summary>
		/// <param name="classObj">Class in question</param>
		/// <returns>Constructor type</returns>
		protected static ConstructorType GetConstructorType(UhtClass classObj)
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
						superClassObjectInitializerConstructorDeclared = GetConstructorType(superClass) == ConstructorType.ObjectInitializer;
					}
				}

				if (superClassObjectInitializerConstructorDeclared)
				{
					return ConstructorType.ObjectInitializer;
				}
				else
				{
					return ConstructorType.Default;
				}
			}
			else
			{
				if (classObj.ClassExportFlags.HasAnyFlags(UhtClassExportFlags.HasObjectInitializerConstructor))
				{
					return ConstructorType.ObjectInitializer;
				}
				else if (classObj.ClassExportFlags.HasAnyFlags(UhtClassExportFlags.HasDefaultConstructor))
				{
					return ConstructorType.Default;
				}
				else
				{
					return ConstructorType.ForbiddenDefault;
				}
			}
		}

		/// <summary>
		/// A list of sparse data structs that should export accessors for this class.
		/// This list excludes anything that has already been exported by the super class.
		/// </summary>
		/// <param name="classObj">Class in question</param>
		/// <returns>Enumeration of structs</returns>
		protected static IEnumerable<UhtScriptStruct> GetSparseDataStructsToExport(UhtClass classObj)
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
		#endregion

		#region Field notify support
		protected static bool NeedFieldNotifyCodeGen(UhtClass classObj)
		{
			return
				!classObj.ClassExportFlags.HasAnyFlags(UhtClassExportFlags.HasCustomFieldNotify) &&
				classObj.ClassExportFlags.HasAnyFlags(UhtClassExportFlags.HasFieldNotify);
		}

		protected static string GetNotifyTypeName(UhtType notifyType)
		{
			if (notifyType is UhtProperty property)
			{
				return property.SourceName;
			}
			else if (notifyType is UhtFunction function)
			{
				return function.CppImplName;
			}
			else
			{
				throw new UhtIceException("Unexpected type in notification code generation");
			}
		}

		protected static UhtUsedDefineScopes<UhtType> GetFieldNotifyTypes(UhtClass classObj)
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
		#endregion

		#region AutoGettersSetters support
		protected static UhtUsedDefineScopes<UhtProperty> GetAutoGetterSetterProperties(UhtClass classObj)
		{
			UhtUsedDefineScopes<UhtProperty> properties = new(classObj.Properties.Where(
				x => x.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.GetterSpecifiedAuto | UhtPropertyExportFlags.SetterSpecifiedAuto
				)));
			return properties;
		}
		#endregion
	}
}
