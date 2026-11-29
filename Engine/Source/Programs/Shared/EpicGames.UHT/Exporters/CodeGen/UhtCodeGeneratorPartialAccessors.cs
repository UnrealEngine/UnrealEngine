// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Exporters.CodeGen;

/// <summary>
/// Native property accessors of partials. The properties of a partial are registered on the owner class, so the container the wrappers
/// get is the owner object. They are static members of the partial, which lets them step to the partial and call accessors that aren't public.
/// </summary>
static class UhtCodeGeneratorPartialAccessors
{
	extension(StringBuilder builder)
	{
		/// <summary>
		/// Declare the accessor wrappers. Called inside the GENERATED_BODY macro of the partial.
		/// </summary>
		public StringBuilder AppendPartialAccessorDecls(UhtPartial partial)
		{
			if (!partial.HasPropertyAccessors)
			{
				return builder;
			}
			foreach (UhtProperty property in partial.Properties)
			{
				if (property.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.GetterFound))
				{
					builder.Append("\tstatic void ").AppendPropertyGetterWrapperName(property).Append("(const void* Object, void* OutValue); \\\r\n");
				}
				if (property.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.SetterFound))
				{
					builder.Append("\tstatic void ").AppendPropertySetterWrapperName(property).Append("(void* Object, const void* InValue); \\\r\n");
				}
			}
			return builder;
		}

		/// <summary>
		/// Define the accessor wrappers. The bodies match the ones of class properties apart from how Obj is found.
		/// </summary>
		public StringBuilder AppendPartialAccessorDefs(UhtPartial partial)
		{
			if (!partial.HasPropertyAccessors)
			{
				return builder;
			}
			string partialFullName = $"{partial.Namespace.FullSourceName}{partial.SourceName}";
			foreach (UhtProperty property in partial.Properties)
			{
				bool isEnumAsByte = property is UhtByteProperty byteProperty && byteProperty.Enum != null;
				if (property.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.GetterFound))
				{
					builder.Append("void ").Append(partialFullName).Append("::").AppendPropertyGetterWrapperName(property).Append("(const void* Object, void* OutValue)\r\n");
					builder.Append("{\r\n");
					using (UhtPreprocessorConditionalBlock blockEmitter = new(builder, property.DefineScope))
					{
						builder.Append("\tconst ").Append(partialFullName).Append("* Obj = (const ").Append(partialFullName).Append("*)((const uint8*)Object + PartialOffset);\r\n");
						if (property.IsStaticArray)
						{
							builder.Append('\t').AppendPropertyText(property, UhtPropertyTextType.GetterSetterArg).Append("* Source = (")
								.AppendPropertyText(property, UhtPropertyTextType.GetterSetterArg).Append("*)Obj->").Append(property.Getter!).Append("();\r\n");
							builder.Append('\t').AppendPropertyText(property, UhtPropertyTextType.GetterSetterArg).Append("* Result = (")
								.AppendPropertyText(property, UhtPropertyTextType.GetterSetterArg).Append("*)OutValue;\r\n");
							builder.Append("\tCopyAssignItems(Result, Source, ").Append(property.ArrayDimensions).Append(");\r\n");
						}
						else if (isEnumAsByte)
						{
							// The value can be a TEnumAsByte, see the class version
							builder.Append("\tuint8& Result = *(uint8*)OutValue;\r\n");
							builder.Append("\tResult = (uint8)Obj->").Append(property.Getter!).Append("();\r\n");
						}
						else
						{
							builder.Append('\t').AppendPropertyText(property, UhtPropertyTextType.GetterSetterArg).Append("& Result = *(")
								.AppendPropertyText(property, UhtPropertyTextType.GetterSetterArg).Append("*)OutValue;\r\n");
							builder.Append("\tResult = (").AppendPropertyText(property, UhtPropertyTextType.GetterSetterArg).Append(")Obj->").Append(property.Getter!).Append("();\r\n");
						}
					}
					builder.Append("}\r\n");
				}
				if (property.PropertyExportFlags.HasAnyFlags(UhtPropertyExportFlags.SetterFound))
				{
					builder.Append("void ").Append(partialFullName).Append("::").AppendPropertySetterWrapperName(property).Append("(void* Object, const void* InValue)\r\n");
					builder.Append("{\r\n");
					using (UhtPreprocessorConditionalBlock blockEmitter = new(builder, property.DefineScope))
					{
						builder.Append('\t').Append(partialFullName).Append("* Obj = (").Append(partialFullName).Append("*)((uint8*)Object + PartialOffset);\r\n");
						if (property.IsStaticArray)
						{
							builder.Append('\t').AppendPropertyText(property, UhtPropertyTextType.GetterSetterArg).Append("* Value = (")
								.AppendPropertyText(property, UhtPropertyTextType.GetterSetterArg).Append("*)InValue;\r\n");
						}
						else if (isEnumAsByte)
						{
							builder.Append('\t').AppendPropertyText(property, UhtPropertyTextType.GetterSetterArg).Append(" Value = (")
								.AppendPropertyText(property, UhtPropertyTextType.GetterSetterArg).Append(")*(uint8*)InValue;\r\n");
						}
						else
						{
							builder.Append('\t').AppendPropertyText(property, UhtPropertyTextType.GetterSetterArg).Append("& Value = *(")
								.AppendPropertyText(property, UhtPropertyTextType.GetterSetterArg).Append("*)InValue;\r\n");
						}
						builder.Append("\tObj->").Append(property.Setter!).Append("(Value);\r\n");
					}
					builder.Append("}\r\n");
				}
			}
			return builder;
		}
	}
}
