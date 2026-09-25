// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen
{
	readonly record struct UhtCodeGeneratorProperty(UhtObjectLinker Linker)
	{

		public static StringBuilder AppendPropertiesDecl(StringBuilder builder, UhtPropertyMemberContext context, UhtUsedDefineScopes<UhtProperty> properties, UhtDefineScopeNexts<UhtProperty>? propertyNexts, int tabs)
		{
			UhtSession session = context.OuterStruct.Session;
			if (session.IsUsingCompiledInObjectFormat(UhtCompiledInObjectFormat.ConstInit))
			{
				using UhtPreprocessorSimpleConditionalBlock macroBlock = new(builder, "UE_WITH_CONSTINIT_UOBJECT", session.IsUsingMultipleCompiledInObjectFormats);
				if (properties.IsEmpty)
				{
					builder.Append($"{tabs.Tabs}static consteval FProperty* GetFirstProperty() {{ return nullptr; }}\r\n");
				}
				else
				{
					builder.AppendInstances(properties, (builder, property, propertyIndex) =>
					{
						context.PropertyIndex = propertyIndex;
						UhtCppIdentifier identifier = UhtNames.GetPropertyIdentifier(property);
						UhtVerseValueEmitMode emitMode = property.VerseValueEmitMode;
						if (emitMode != UhtVerseValueEmitMode.AsIs)
						{
							builder.AppendLine("#if WITH_VERSE_VM");
							if (emitMode == UhtVerseValueEmitMode.WithLegacy)
							{
								context.LegacyMode = UhtLegacyMode.LegacyProperty;
								builder.AppendConstInitDecl(property, context, identifier.AppendSuffix("_Legacy"), tabs);
							}
							context.LegacyMode = UhtLegacyMode.LegacyRestValue;
							UhtProperty.AppendConstInitDecl(builder, property, identifier, tabs, "VRestValueProperty");
							builder.AppendLine("#else");
						}
						context.LegacyMode = UhtLegacyMode.NotLegacyProperty;
						builder.AppendConstInitDecl(property, context, identifier, tabs);
						if (emitMode != UhtVerseValueEmitMode.AsIs)
						{
							builder.AppendLine("#endif");
						}
					});

					// declare consteval function to provide first property for constructor unconditionally - body will be empty if there are no properties
					builder.Append($"{tabs.Tabs}static consteval FProperty* GetFirstProperty();\r\n");

					// for properties which have more than one 'next' property depending on preprocessor definitions, define a function to return the correct property
					builder.AppendInstances(properties, (builder, property, propertyIndex) =>
					{
						builder.AppendNextFunction(propertyNexts!, propertyIndex, tabs);
					});
				}
			}
			if (session.IsUsingCompiledInObjectFormat(UhtCompiledInObjectFormat.Params))
			{
				using UhtPreprocessorSimpleConditionalBlock macroBlock = new(builder, "!UE_WITH_CONSTINIT_UOBJECT", session.IsUsingMultipleCompiledInObjectFormats);
				builder.AppendInstances(properties,
					builder => { },
					(builder, property, _) =>
					{
						UhtCppIdentifier identifier = UhtNames.GetPropertyIdentifier(property);
						UhtVerseValueEmitMode emitMode = property.VerseValueEmitMode;
						if (emitMode != UhtVerseValueEmitMode.AsIs)
						{
							builder.AppendLine("#if WITH_VERSE_VM");
							if (emitMode == UhtVerseValueEmitMode.WithLegacy)
							{
								context.LegacyMode = UhtLegacyMode.LegacyProperty;
								builder.AppendParamsDecl(property, context, identifier.AppendSuffix("_Legacy"), tabs);
							}
							context.LegacyMode = UhtLegacyMode.LegacyRestValue;
							UhtProperty.AppendParamsDecl(builder, identifier, tabs, "FVerseValuePropertyParams");
							builder.AppendLine("#else");
						}
						context.LegacyMode = UhtLegacyMode.NotLegacyProperty;
						builder.AppendParamsDecl(property, context, identifier, tabs);
						if (emitMode != UhtVerseValueEmitMode.AsIs)
						{
							builder.AppendLine("#endif");
						}
					},
					builder => builder.Append($"{tabs.Tabs}static const UECodeGen_Private::FPropertyParamsBase* const PropPointers[];\r\n")
					);
			}

			return builder;
		}

		public static StringBuilder AppendPropertiesDefs(StringBuilder builder, UhtPropertyMemberContext context, UhtUsedDefineScopes<UhtProperty> properties, UhtDefineScopeNexts<UhtProperty>? propertyNexts, int tabs)
		{
			if (properties.IsEmpty)
			{
				return builder;
			}

			UhtSession session = context.OuterStruct.Session;

			if (session.IsUsingCompiledInObjectFormat(UhtCompiledInObjectFormat.ConstInit))
			{
				using UhtPreprocessorSimpleConditionalBlock macroBlock = new(builder, "UE_WITH_CONSTINIT_UOBJECT", session.IsUsingMultipleCompiledInObjectFormats);
				builder.AppendInstances(properties, (builder, property, propertyIndex) =>
				{
					context.PropertyIndex = propertyIndex;
					UhtCppIdentifier identifier = UhtNames.GetPropertyIdentifier(property);
					UhtVerseValueEmitMode emitMode = property.VerseValueEmitMode;
					if (emitMode != UhtVerseValueEmitMode.AsIs)
					{
						builder.AppendLine("#if WITH_VERSE_VM");
						if (emitMode == UhtVerseValueEmitMode.WithLegacy)
						{
							context.LegacyMode = UhtLegacyMode.LegacyProperty;
							builder.AppendConstInitDef(property, context, identifier.AppendSuffix("_Legacy"), (builder) => property.AppendConstInitPtr(builder, identifier, tabs, ""), "0", tabs);
							context.LegacyMode = UhtLegacyMode.LegacyRestValue;
							UhtProperty.AppendConstInitDefStart(builder, property, context, identifier, null, null, tabs, "VRestValueProperty");
							context.LegacyMode = UhtLegacyMode.LegacyProperty;
							property.AppendConstInitPtr(builder, identifier.AppendSuffix("_Legacy"), 0, ", ");
							context.LegacyMode = UhtLegacyMode.LegacyRestValue;
							UhtProperty.AppendConstInitDefEnd(builder, property, context);
						}
						else
						{
							context.LegacyMode = UhtLegacyMode.LegacyRestValue;
							UhtProperty.AppendConstInitDefStart(builder, property, context, identifier, null, null, tabs, "VRestValueProperty");
							builder.Append("nullptr, ");
							UhtProperty.AppendConstInitDefEnd(builder, property, context);
						}
						builder.AppendLine("#else");
					}
					context.LegacyMode = UhtLegacyMode.NotLegacyProperty;
					builder.AppendConstInitDef(property, context, identifier, null, null, tabs);
					if (emitMode != UhtVerseValueEmitMode.AsIs)
					{
						builder.AppendLine("#endif");
					}
				});

				builder.AppendNextFunction(propertyNexts!, -1, tabs);
			}
			if (session.IsUsingCompiledInObjectFormat(UhtCompiledInObjectFormat.Params))
			{
				using UhtPreprocessorSimpleConditionalBlock macroBlock = new(builder, "!UE_WITH_CONSTINIT_UOBJECT", session.IsUsingMultipleCompiledInObjectFormats);
				builder.AppendInstances(properties,
					(builder, property, _) =>
					{
						UhtCppIdentifier identifier = UhtNames.GetPropertyIdentifier(property);
						UhtVerseValueEmitMode emitMode = property.VerseValueEmitMode;
						if (emitMode != UhtVerseValueEmitMode.AsIs)
						{
							builder.AppendLine("#if WITH_VERSE_VM");
							if (emitMode == UhtVerseValueEmitMode.WithLegacy)
							{
								context.LegacyMode = UhtLegacyMode.LegacyProperty;
								builder.AppendParamsDef(property, context, identifier.AppendSuffix("_Legacy"), "0", tabs);
								context.LegacyMode = UhtLegacyMode.LegacyRestValue;
								UhtProperty.AppendParamsDefStart(builder, property, context, identifier, null, tabs, "FVerseValuePropertyParams", "UECodeGen_Private::EPropertyGenFlags::VerseLegacyValue", true);
								UhtProperty.AppendParamsDefEnd(builder, property, context, identifier);
							}
							else
							{
								context.LegacyMode = UhtLegacyMode.LegacyRestValue;
								UhtProperty.AppendParamsDefStart(builder, property, context, identifier, null, tabs, "FVerseValuePropertyParams", "UECodeGen_Private::EPropertyGenFlags::VerseValue", true);
								UhtProperty.AppendParamsDefEnd(builder, property, context, identifier);
							}
							builder.AppendLine("#else");
						}
						context.LegacyMode = UhtLegacyMode.NotLegacyProperty;
						builder.AppendParamsDef(property, context, identifier, null, tabs);
						if (emitMode != UhtVerseValueEmitMode.AsIs)
						{
							builder.AppendLine("#endif");
						}
					});

				builder.AppendInstances(properties,
					builder => builder.Append($"{tabs.Tabs}const UECodeGen_Private::FPropertyParamsBase* const UHT_STATICS::PropPointers[] = {{\r\n"),
					(builder, property, _) =>
					{
						UhtCppIdentifier identifier = UhtNames.GetPropertyIdentifier(property);
						UhtVerseValueEmitMode emitMode = property.VerseValueEmitMode;
						if (emitMode != UhtVerseValueEmitMode.AsIs)
						{
							builder.AppendLine("#if WITH_VERSE_VM");
							if (emitMode == UhtVerseValueEmitMode.WithLegacy)
							{
								context.LegacyMode = UhtLegacyMode.LegacyProperty;
								builder.AppendParamsPtr(property, context, identifier.AppendSuffix("_Legacy"), tabs + 1);
							}
							context.LegacyMode = UhtLegacyMode.LegacyRestValue;
							UhtProperty.AppendParamsPtr(builder, identifier, tabs + 1);
							builder.AppendLine("#else");
						}
						context.LegacyMode = UhtLegacyMode.NotLegacyProperty;
						builder.AppendParamsPtr(property, context, UhtNames.GetPropertyIdentifier(property), tabs + 1);
						if (emitMode != UhtVerseValueEmitMode.AsIs)
						{
							builder.AppendLine("#endif");
						}
					},
					builder =>
					{
						builder.Append($"{tabs.Tabs}}};\r\n");
						builder.Append($"{tabs.Tabs}static_assert(UE_ARRAY_COUNT(UHT_STATICS::PropPointers) < 2048);\r\n");
					});
			}
			return builder;
		}
	}
}
