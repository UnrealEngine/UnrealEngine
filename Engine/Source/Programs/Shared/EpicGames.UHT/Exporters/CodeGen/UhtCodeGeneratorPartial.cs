// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Linq;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen;

static class UhtCodeGeneratorPartial
{
	extension(StringBuilder builder)
	{
		public StringBuilder AppendPartialDecl(UhtPreprocessorDefineFactory defineFactory, UhtPartial partial)
		{
			UhtModule module = partial.Module;

			// Forward declare the statics struct at global scope so the partial can befriend it.
			// The statics take member offsets and construct/destruct the partial, which must work for non-public members.
			builder.Append($"struct {partial.StaticsName};\r\n\r\n");

			using (UhtPreprocessorDefine macro = defineFactory.Make(builder, partial, UhtSuffix.GeneratedBody))
			{
				builder.Append($"\tfriend struct ::{partial.StaticsName}; \\\r\n");
				builder.Append('\t').Append(module.Api).Append("static int32 PartialOffset; \\\r\n");
				builder.Append('\t').Append(partial.OwnerClassName).Append("& GetOwner() {");
				builder.Append(" return *reinterpret_cast<").Append(partial.OwnerClassName).Append("*>((uint8*)this - PartialOffset); } \\\r\n");
				builder.Append("\tconst ").Append(partial.OwnerClassName).Append("& GetOwner() const {");
				builder.Append(" return *reinterpret_cast<const ").Append(partial.OwnerClassName).Append("*>((const uint8*)this - PartialOffset); } \\\r\n");
				if (partial.Functions.Count > 0)
				{
					builder.Append("\t \\\r\n");
					foreach (UhtFunction function in partial.Functions)
					{
						if (function.FunctionFlags.HasAnyFlags(EFunctionFlags.Native))
						{
							builder.Append("\tDECLARE_FUNCTION(").Append(function.UnMarshalAndCallName).Append("); \\\r\n");
						}
					}
				}
			}

			return builder;
		}

		public StringBuilder AppendPartialDef(UhtObjectLinker linker, UhtPartial partial)
		{
			UhtSession session = linker.Session;

			// Generate functions for this partial first
			// Functions must be generated before the function pointer array
			//TODO: Use the sorted version.  Keeping it unsorted with the IndexOf to keep output the same
			List<UhtFunction> sortedFunctions = [.. partial.Functions];
			sortedFunctions.Sort((x, y) => StringComparerUE.OrdinalIgnoreCase.Compare(x.EngineName, y.EngineName));
			using UhtDefineScopeAutoNexts<UhtFunction> functionNexts = new(session, sortedFunctions);

			for (int index = 0; index < partial.Functions.Count; index++)
			{
				int nextIndex = sortedFunctions.IndexOf(partial.Functions[index]);
				if (nextIndex < 0)
				{
					throw new UhtIceException("Could not find function index");
				}
				builder.AppendClassFunction(linker, partial.OwnerClass!, partial.Functions[index], functionNexts.GetNexts(nextIndex));
			}

			string registrationName = $"Z_Registration_Info_Partial_{partial.SourceName}";

			builder.AppendParamsBlock(session, () =>
			{
				builder.Append("static FPartialRegistrationInfo ").Append(registrationName).Append(";\r\n");
			});

			// Collect the properties
			using UhtDefineScopeAutoNexts<UhtProperty> propertyNexts = new(session, partial.Properties);
			UhtUsedDefineScopes<UhtProperty> properties = new(partial.Properties);
			UhtPropertyMemberContext context = new(linker, partial, propertyNexts.Nexts);

			using UhtStaticsEmitter statics = new(builder, partial);// staticsName);

			builder.Append($"struct UHT_STATICS\r\n");
			builder.Append("{\r\n");

			// Meta data
			// No need adding this since the partial "disappears" in runtime so there is way to access the information here
			builder.AppendConditionalMetaData(partial, UhtNames.TypeId, context, properties, 1);

			// Declare properties
			// ROBM: NOTE: This should already create property linked lists in the constinit case, but the head of the list is usually a field in a UStruct
			builder.AppendPropertiesDecl(context, properties, propertyNexts.Nexts, 1);

			if (partial.Functions.Count > 0)
			{
				builder.AppendConstInitBlock(session, () =>
				{
					builder.AppendFirstFunction(linker, functionNexts.GetNexts(-1).Span, 1);
				});
			}

			// Lifetime wrappers live in the statics struct, which the partial befriends, so they can reach a non-public constructor, destructor or BeginDestroy
			string partialFullName = $"{partial.Namespace.FullSourceName}{partial.SourceName}";
			builder.Append($"\tstatic void ConstructPartial(void* Memory) {{ new(Memory) {partialFullName}(); }}\r\n");
			builder.Append($"\tstatic void DestructPartial(void* Memory) {{ (({partialFullName}*)Memory)->~{partial.SourceName}(); }}\r\n");
			if (partial.HasBeginDestroy)
			{
				builder.Append($"\tstatic void BeginDestroyPartial(void* Memory) {{ (({partialFullName}*)Memory)->BeginDestroy(); }}\r\n");
			}

			builder.Append("};\r\n\r\n");

			// Define properties
			builder.AppendPropertiesDefs(context, properties, propertyNexts.Nexts, 0);
			builder.Append("\r\n");

			// Define static PartialOffset member
			builder.Append($"int32 {partial.Namespace.FullSourceName}{partial.SourceName}::PartialOffset;\r\n\r\n");

			// Forward declare the partial class for partial function compilation
			if (partial.Functions.Count > 0)
			{
				builder.Append($"class {partial.OwnerClass!.Namespace.FullSourceName}{partial.OwnerClass.SourceName};\r\n\r\n");
			}

			// Generate function arrays for partial functions (after functions are generated)
			if (partial.Functions.Count > 0)
			{
				builder.AppendParamsBlock(session, () =>
				{
					bool allIsEditorOnly = partial.Functions.All(f => f.FunctionFlags.HasAnyFlags(EFunctionFlags.EditorOnly));
					using UhtPreprocessorSimpleConditionalBlock editorBlock = new(builder, UhtNames.WithEditorOnlyData, allIsEditorOnly);

					// Function constructor pointers (for creating UFunctions)
					builder.Append($"static UFunction* (*PartialFunctionConstructors_{partial.SourceName}[])(ETypeConstructPhase) = {{\r\n");
					foreach (UhtFunction function in partial.Functions)
					{
						builder.Append($"\t&{function.RegisteredSingletonName},\r\n");
					}
					builder.Append("};\r\n");

					// Native function bindings (for registering exec functions)
					builder.Append($"static constexpr UE::CodeGen::FClassNativeFunction PartialNativeFunctions_{partial.SourceName}[] = {{\r\n");
					foreach (UhtFunction function in partial.Functions)
					{
						builder.Append($"\t{{ .NameUTF8 = UTF8TEXT(\"{function.EngineName}\"), .Pointer = &{partial.SourceName}::{function.UnMarshalAndCallName} }},\r\n");
					}
					builder.Append("};\r\n\r\n");
				});
			}

			// ROBM: There should be an if/else constinit case here, and the constinit case should just store the head of the linked list of properties etc
			// See UClass/UStruct versions 
			// There should be a global var like `Z_ConstInit_UPartial_{BaseName}_{PartialName}` here that can be linked in the package code generator 
			builder.Append($"UE_CONSTINIT_UOBJECT_DECL UE::CoreUObject::Private::FPartialClass {partial.RegisteredSingletonName}_PartialParams\r\n");
			builder.Append("{\r\n");
			builder.Append($"\t.Name = TEXT(\"{partial.SourceName}\"),\r\n");
			builder.Append($"\t.Size = sizeof({partial.Namespace.FullSourceName}{partial.SourceName}),\r\n");
			builder.Append($"\t.Alignment = alignof({partial.Namespace.FullSourceName}{partial.SourceName}),\r\n");

			builder.AppendConstInitBlock(session, () =>
			{
				builder.Append($"\t.Class = &{partial.OwnerClass!.ConstInitSingletonName},\r\n");

				if (partial.Properties.Count > 0)
				{
					builder.Append($"\t.FirstProperty = UHT_STATICS::GetFirstProperty(),\r\n");
				}
				if (partial.Functions.Count > 0)
				{
					builder.Append($"\t.FirstChild = UHT_STATICS::GetFirstFunction(),\r\n");
				}
			});

			builder.AppendParamsBlock(session, () =>
			{
				builder.Append($"\t.Class = {partial.OwnerClass!.RegisteredSingletonName},\r\n");
				if (partial.Properties.Count > 0)
				{
					bool allIsEditorOnly = partial.Properties.All(p => p.PropertyFlags.HasAnyFlags(EPropertyFlags.EditorOnly));
					using UhtPreprocessorSimpleConditionalBlock editorBlock = new(builder, UhtNames.WithEditorOnlyData, allIsEditorOnly);
					builder.Append($"\t.Properties = UHT_STATICS::PropPointers,\r\n");
					builder.Append($"\t.NumProperties = UE_ARRAY_COUNT(UHT_STATICS::PropPointers),\r\n");
				}
				if (partial.Functions.Count > 0)
				{
					bool allIsEditorOnly = partial.Functions.All(f => f.FunctionFlags.HasAnyFlags(EFunctionFlags.EditorOnly));
					using UhtPreprocessorSimpleConditionalBlock editorBlock = new(builder, UhtNames.WithEditorOnlyData, allIsEditorOnly);
					builder.Append($"\t.FunctionConstructors = PartialFunctionConstructors_{partial.SourceName},\r\n");
					builder.Append($"\t.NativeFunctions = PartialNativeFunctions_{partial.SourceName},\r\n");
					builder.Append($"\t.NumFunctions = {partial.Functions.Count},\r\n");
				}
			});

			builder.Append($"\t.PartialOffsetPtr = &{partial.Namespace.FullSourceName}{partial.SourceName}::PartialOffset,\r\n");
			builder.Append("\t.Constructor = &UHT_STATICS::ConstructPartial,\r\n");
			builder.Append($"\t.BeginDestroy = {(partial.HasBeginDestroy ? "&UHT_STATICS::BeginDestroyPartial" : "nullptr")},\r\n");
			builder.Append("\t.Destructor = &UHT_STATICS::DestructPartial,\r\n");
			builder.Append($"\t.GetLifetimeReplicatedProps = nullptr, // TODO: Detect if method exists\r\n");
			builder.Append("};\r\n");

			return builder;
		}
	}
}
