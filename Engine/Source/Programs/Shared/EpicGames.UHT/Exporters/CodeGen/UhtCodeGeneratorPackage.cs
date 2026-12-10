// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.Linq;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen;

static class UhtClassGeneratorPackage
{
	extension(StringBuilder builder)
	{
		public StringBuilder AppendPackage(UhtObjectLinker linker, UhtPackage package, List<UhtField> singletons, IoHash bodiesHash, IoHash declarationsHash)
		{
			UhtSession session = linker.Session;
			UhtUsedDefineScopes<UhtField> packageSingletons = new([.. singletons.Where(x => x.Package == package)]);
			EPackageFlags flags = package.PackageFlags & (EPackageFlags.ClientOptional | EPackageFlags.ServerSideOnly | EPackageFlags.EditorOnly | EPackageFlags.Developer | EPackageFlags.UncookedOnly);

			// Entire loop body is #if/#else/#endif
			builder.AppendConstInitBlock(session, () =>
			{
				builder.Append($"constinit UPackage {package.ConstInitSingletonName}( \r\n")
					.Append("\tUE::CodeGen::ConstInit::FPackageParams{\r\n")
					.Append("\t\t.Object = UE::CodeGen::ConstInit::FObjectParams{\r\n")
					.Append("\t\t\t.Flags = RF_Public,\r\n")
					.Append($"\t\t\t.Class = {linker.ConstInitSingletonRef(session.UPackage)},\r\n")
					.Append($"\t\t\t.NameUTF8 = UTF8TEXT({package.SourceName.Utf8Literal}),\r\n")
					.Append("\t\t\t.Outer = nullptr,\r\n")
					.Append("\t\t},\r\n")
					.Append($"\t\t.Flags = EPackageFlags(PKG_CompiledIn | 0x{(uint)flags:X8}),\r\n")
					.Append($"\t\tIF_WITH_METADATA(.MetaData = ").AppendMetaDataArrayView(package.MetaData, UhtNames.TypeId, 0, ",)\r\n")
					.Append($"\t\t.BodiesHash = 0x{(uint)bodiesHash:X8},\r\n\t\t.DeclarationsHash = 0x{(uint)declarationsHash:X8},\r\n}});\r\n\r\n");
			});

			builder.AppendParamsBlock(session, () =>
			{
				builder.Append($"static FPackageRegistrationInfo Z_Registration_Info_UPackage_{package.StrippedName};\r\n")
					.Append($"FORCENOINLINE UPackage* {package.RegisteredSingletonName}(ETypeConstructPhase)\r\n")
					.Append("{\r\n")
					.Append($"\tif (!Z_Registration_Info_UPackage_{package.StrippedName}.OuterSingleton)\r\n")
					.Append("\t{\r\n");

				builder.AppendInstances(packageSingletons,
					builder => builder.Append("\t\tstatic FTypeConstructFunc* SingletonFuncArray[] = {\r\n"),
					(builder, fieldObj, _) => builder.Append($"\t\t\t(FTypeConstructFunc*){fieldObj.RegisteredSingletonName},\r\n"),
					builder => builder.Append("\t\t};\r\n"));

				builder.Append("\t\tstatic const UECodeGen_Private::FPackageParams PackageParams = {\r\n");
				builder.Append($"\t\t\t{package.SourceName.Utf8Literal},\r\n");
				builder.AppendArrayPtrLine(packageSingletons, UhtNames.SingletonFuncArrayId, 3, ",\r\n");
				builder.AppendArrayCountLine(packageSingletons, UhtNames.SingletonFuncArrayId, 3, ",\r\n");
				builder.Append($"\t\t\tPKG_CompiledIn | 0x{(uint)flags:X8},\r\n");
				builder.Append($"\t\t\t0x{(uint)bodiesHash:X8},\r\n");
				builder.Append($"\t\t\t0x{(uint)declarationsHash:X8},\r\n");
				builder.Append("\t\t\t").AppendMetaDataParams(package, UhtNames.TypeId).Append("\r\n");
				builder.Append("\t\t};\r\n");
				builder.Append($"\t\tUECodeGen_Private::ConstructUPackage(Z_Registration_Info_UPackage_{package.StrippedName}.OuterSingleton, PackageParams);\r\n");
				builder.Append("\t}\r\n");
				builder.Append($"\treturn Z_Registration_Info_UPackage_{package.StrippedName}.OuterSingleton;\r\n");
				builder.Append("}\r\n");

				// Do not change the Z_CompiledInDeferPackage_UPackage_ without changing LC_SymbolPatterns
				builder.Append($"static FRegisterCompiledInInfo Z_CompiledInDeferPackage_UPackage_{package.StrippedName}({package.RegisteredSingletonName}")
					.Append($", TEXT(\"{package.SourceName}\"), Z_Registration_Info_UPackage_{package.StrippedName}, CONSTRUCT_RELOAD_VERSION_INFO(FPackageReloadVersionInfo, ")
					.Append($"0x{(uint)bodiesHash:X8}, 0x{(uint)declarationsHash:X8}").Append("));\r\n");
			});
			return builder;
		}

		public void AppendPackageRegistration(UhtObjectLinker linker, UhtPackage package, UhtRegistrations registrations)
		{
			UhtPackageRegistrations? packageRegistrations = registrations.TryGet(package);
			if (packageRegistrations == null)
			{
				return;
			}

			UhtSession session = linker.Session;
			UhtTypeInfo typeInfo = linker.TypeInfo;

			UhtUsedDefineScopes<UhtScriptStruct> rigVMStructScopes = new(packageRegistrations.RigVMStructs);
			UhtUsedDefineScopes<UhtEnum> enumScopes = new(packageRegistrations.Enumerations);
			UhtUsedDefineScopes<UhtScriptStruct> scriptStructScopes = new(packageRegistrations.ScriptStructs);
			UhtUsedDefineScopes<UhtClass> classScopes = new(packageRegistrations.Classes);
			UhtUsedDefineScopes<UhtPartial> partialScopes = new(packageRegistrations.Partials);

			// Partials in different scopes and none without a scope: the array exists when the scope of one of them is active.
			// The shared array helpers would test that all the scopes are active.
			bool partialsInAnyScope = !partialScopes.IsEmpty && partialScopes.SoleScope == UhtDefineScope.Invalid && !partialScopes.HasNoneScope;

			string name = $"Z_CompiledInDeferFile_{linker.FileID}_{package.StrippedName}";

			IoHash combinedHash = new(UInt64.MaxValue, UInt64.MaxValue, UInt32.MaxValue);

			using UhtCodeBlockComment blockComment = new(builder, "Registration");
			using UhtStaticsEmitter statics = new(builder, $"{name}_Statics");
			builder.Append($"struct UHT_STATICS\r\n");
			builder.Append("{\r\n");

			builder.AppendConstInitBlock(session, () =>
			{
				// Registration for RigVM functions
				builder.AppendInstances(rigVMStructScopes,
					builder => builder.Append("\tstatic inline constinit FRigVMCompiledInStruct RigVMStructs[] = {\r\n"),
					(builder, scriptStruct, _) => builder.Append($"\t\t{{ .Struct = {linker.ConstInitSingletonRef(scriptStruct)}, ")
						 .Append($".Functions = MakeArrayView({scriptStruct.StaticsName}::RigVMFunctions), ")
						.Append(" },\r\n"),
					builder => builder.Append("\t};\r\n"));
			});

			builder.AppendParamsBlock(session, () =>
			{
				// Non-constinit version
				builder.AppendInstances(enumScopes,
					builder => builder.Append("\tstatic constexpr FEnumRegisterCompiledInInfo EnumInfo[] = {\r\n"),
					(builder, enumObj, _) =>
					{
						IoHash hash = typeInfo.Objects[enumObj.ObjectTypeIndex].Hash;
						builder
							.Append($"\t\t{{ {enumObj.RegisteredSingletonName}, ")
							.Append($"TEXT(\"{enumObj.EngineName}\"), ")
							.Append($"&ZRIE_{enumObj.SourceName}, ")
							.Append($"CONSTRUCT_RELOAD_VERSION_INFO(FEnumReloadVersionInfo, {(uint)hash}U) }},\r\n");
						combinedHash = IoHash.Combine(combinedHash, hash);
					},
					builder => builder.Append("\t};\r\n"));

				builder.AppendInstances(scriptStructScopes,
					builder => builder.Append("\tstatic constexpr FStructRegisterCompiledInInfo ScriptStructInfo[] = {\r\n"),
					(builder, scriptStruct, _) =>
					{
						IoHash hash = typeInfo.Objects[scriptStruct.ObjectTypeIndex].Hash;
						builder
							.Append($"\t\t{{ {scriptStruct.RegisteredSingletonName}, ")
							.Append($"{scriptStruct.StaticsName}::NewStructOps, ")
							.Append($"TEXT(\"{scriptStruct.EngineName}\"),")
							.Append($"&Z_Registration_Info_UScriptStruct_{scriptStruct.SourceName}, ")
							.Append($"CONSTRUCT_RELOAD_VERSION_INFO(FStructReloadVersionInfo, sizeof({scriptStruct.FullyQualifiedSourceName}), {(uint)hash}U) }},\r\n");
						combinedHash = IoHash.Combine(combinedHash, hash);
					},
					builder => builder.Append("\t};\r\n"));

				builder.AppendInstances(classScopes,
					builder => builder.Append("\tstatic constexpr FClassRegisterCompiledInInfo ClassInfo[] = {\r\n"),
					(builder, classObj, _) =>
					{
						IoHash hash = typeInfo.Objects[classObj.ObjectTypeIndex].Hash;
						builder
							.Append($"\t\t{{ {classObj.RegisteredSingletonName}, ")
							.Append($"TEXT(\"{(classObj.IsVerseField ? classObj.EngineName : classObj.SourceName)}\"), ")
							.Append($"&Z_Registration_Info_UClass_{classObj.SourceName}, ")
							.Append($"CONSTRUCT_RELOAD_VERSION_INFO(FClassReloadVersionInfo, sizeof({classObj.FullyQualifiedSourceName}), {(uint)hash}U) }},\r\n");
						combinedHash = IoHash.Combine(combinedHash, hash);
					},
					builder => builder.Append("\t};\r\n"));

				if (partialsInAnyScope)
				{
					builder.AppendIfAnyScope(partialScopes);
				}
				builder.AppendInstances(partialScopes,
					builder => builder.Append("\tstatic constexpr FPartialRegisterCompiledInInfo PartialInfo[] = {\r\n"),
					(builder, partial, _) =>
					{
						IoHash hash = typeInfo.Objects[partial.ObjectTypeIndex].Hash;
						builder.Append("\t\t{ ")
							.Append($"[](ETypeConstructPhase) -> UE::CoreUObject::Private::FPartialClass* {{ return &{partial.RegisteredSingletonName}_PartialParams; }},")
							.Append($"TEXT(\"{partial.EngineName}\"), ")
							.Append($"&Z_Registration_Info_Partial_{partial.SourceName}, ")
							.Append($"CONSTRUCT_RELOAD_VERSION_INFO(FPartialReloadVersionInfo, sizeof({partial.FullyQualifiedSourceName}), {(uint)hash}U)")
							.Append(" },\r\n");
						combinedHash = IoHash.Combine(combinedHash, hash);
					},
					builder => builder.Append("\t};\r\n"));
				if (partialsInAnyScope)
				{
					builder.Append("#endif\r\n");
				}
			});

			builder.Append($"}}; // UHT_STATICS \r\n");

			builder.AppendConstInitBlock(session, () =>
			{
				if (!rigVMStructScopes.IsEmpty)
				{
					builder.Append($"static FRegisterRigVMStructs RigVM_{name}{{\r\n")
						.AppendArrayView(rigVMStructScopes, UhtNames.StaticsRigVMStructsId, 1, "\r\n")
						.Append("};\r\n");
				}
			});

			builder.AppendParamsBlock(session, () =>
			{
				builder.Append($"static FRegisterCompiledInInfo {name}_{combinedHash}{{\r\n\tTEXT(\"{package.EngineName}\"),\r\n")
					.AppendArrayPtrAndCountLine(classScopes, UhtNames.StaticsClassInfoId, 1, ",\r\n")
					.AppendArrayPtrAndCountLine(scriptStructScopes, UhtNames.StaticsScriptStructInfoId, 1, ",\r\n")
					.AppendArrayPtrAndCountLine(enumScopes, UhtNames.StaticsEnumInfoId, 1, ",\r\n");
				if (partialsInAnyScope)
				{
					builder.AppendIfAnyScope(partialScopes)
						.Append($"\t{UhtNames.StaticsPartialInfoId}, UE_ARRAY_COUNT({UhtNames.StaticsPartialInfoId}),\r\n")
						.Append("#else\r\n")
						.Append("\tnullptr, 0,\r\n")
						.Append("#endif\r\n");
				}
				else
				{
					builder.AppendArrayPtrAndCountLine(partialScopes, UhtNames.StaticsPartialInfoId, 1, ",\r\n");
				}
				builder.Append("};\r\n");
			});
		}

		public StringBuilder AppendModuleRegistration(UhtObjectLinker linker, List<UhtObject> linkableObjectsOrdered, List<UhtPartial> partials)
		{
			UhtSession session = linker.Session;
			UhtModule module = linker.Module;

			// In constinit format, emit one registration struct per module, not per-package
			builder.AppendConstInitBlock(session, () =>
			{
				builder.AppendLine($"static UPackage* const Z_Packages_{module.ShortName}[] = {{");
				foreach (UhtPackage package in module.Packages)
				{
					builder.AppendLine($"\t{linker.ConstInitSingletonRef(package)}, ");
				}
				builder.AppendLine($"}};");

				// UhtSession orders types according to UhtObject.LinkOrder to guarantee this ordering
				(int classesStart, int classesEnd) = GetTypeRange<UhtClass>(linkableObjectsOrdered.AsReadOnly(), 0);
				(int structsStart, int structsEnd) = GetTypeRange<UhtScriptStruct>(linkableObjectsOrdered.AsReadOnly(), classesEnd);
				(int enumsStart, int enumsEnd) = GetTypeRange<UhtEnum>(linkableObjectsOrdered.AsReadOnly(), structsEnd);
				int othersStart = enumsEnd;
				// A module whose only types are partials has no linkable objects array, so its views stay empty
				string linkableObjects = linkableObjectsOrdered.Count != 0 ? $"MakeConstArrayView({module.LinkableObjects})" : "TConstArrayView<UObject* const>()";
				builder.AppendLine($$"""
							static FRegisterCompiledInObjects Z_Register_Module{{module.ShortName}}{ {
							#if !IS_MONOLITHIC
								.LinkedModules = {{module.LinkedModules}},
								.LinkableObjects = {{linkableObjects}},
							#endif // !IS_MONOLITHIC
								.Packages = MakeConstArrayView(Z_Packages_{{module.ShortName}}),
								.Classes = {{linkableObjects}}.Mid({{classesStart}}, {{classesEnd - classesStart}}),
								.Structs = {{linkableObjects}}.Mid({{structsStart}}, {{structsEnd - structsStart}}),
								.Enums = {{linkableObjects}}.Mid({{enumsStart}}, {{enumsEnd - enumsStart}}),
								.Others = {{linkableObjects}}.RightChop({{othersStart}}),
							""");
				if (partials.Count > 0)
				{
					builder.Append($"\t.Partials = MakeConstArrayView(Z_Partials_{module.ShortName}),\r\n");
				}
				builder.AppendLine("} };");
			});
			return builder;
		}
	}

	private static (int Start, int End) GetTypeRange<T>(ReadOnlyCollection<UhtObject> objects, int start) where T : UhtObject
	{
		if (objects.Count > start && objects[start] is T)
		{
			for (int i = start + 1; i < objects.Count; ++i)
			{
				if (objects[i] is not T)
				{
					return (start, i);
				}
			}
			return (start, objects.Count);
		}
		return (start, start);
	}
}