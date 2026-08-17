// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MIR/MIRMaterialCache.h"

#if WITH_EDITOR

#include "Materials/MIR/MIRModule.h"
#include "Materials/MIR/MIRUserData.h"
#include "Materials/MIR/MIRValues.h"
#include "MaterialCache/MaterialCacheAttribute.h"
#include "MaterialShared.h"

namespace MIR
{

int32 MaterialCacheGetUniformTagStackIndex(FModule& Module, FValue const* Uniform)
{
	FMaterialCacheTranslationData* Data = Module.UserData().Get<FMaterialCacheTranslationData>();
	if (!Data)
	{
		return INDEX_NONE;
	}

	const int32* Found = Data->UniformStackIndices.Find(Uniform);
	return Found ? *Found : INDEX_NONE;
}

namespace MaterialCache
{

// Builds the ".xy"-style swizzle for an attribute's slice of its packed layer. Ported verbatim from the legacy
// FHLSLMaterialTranslator so the pack/unpack code is byte-identical.
static FString GetAttributeSwizzleString(const FMaterialCacheLayer& Layer, EMaterialCacheAttribute Attribute, bool bIsStore)
{
	uint8 Offset         = GetMaterialCacheLayerAttributeSwizzleOffset(Layer, Attribute, bIsStore);
	uint8 ComponentCount = GetMaterialCacheAttributeComponentCount(Attribute, bIsStore);

	FString Swizzle;
	for (uint8 i = 0; i < ComponentCount; i++)
	{
		switch (Offset++)
		{
		default:
			checkf(false, TEXT("Invalid offset"));
			return Swizzle;
		case 0:
			Swizzle += TEXT("x");
			break;
		case 1:
			Swizzle += TEXT("y");
			break;
		case 2:
			Swizzle += TEXT("z");
			break;
		case 3:
			Swizzle += TEXT("w");
			break;
		}
	}

	return Swizzle;
}

// Which normal decode a layer uses. Normals are stored as two components either way, so only the decode expression
// differs. Mirrors the Layer.bWorldSpaceNormals branches in the Unpack generator below.
static EAttributeDecodeOp GetNormalDecodeOp(FMaterialCacheLayer const& Layer)
{
	return Layer.bWorldSpaceNormals ? EAttributeDecodeOp::OctahedralNormal : EAttributeDecodeOp::TangentSpaceNormal;
}

static FAttributeDecode MakeAttributeSlice(const int32 LayerIndex, const int32 Offset, const int32 Count, EAttributeDecodeOp Op = EAttributeDecodeOp::None)
{
	FAttributeDecode Decode;
	Decode.LayerIndex = LayerIndex;
	Decode.SwizzleOffset = Offset;
	Decode.StoredComponentCount = Count;
	Decode.Op = Op;
	return Decode;
}

FAttributeDecode GetAttributeDecode(FMaterialCacheTagLayout const& Layout, EMaterialCacheAttribute Attribute)
{
	for (int32 LayerIndex = 0; LayerIndex < Layout.Layers.Num(); ++LayerIndex)
	{
		FMaterialCacheLayer const& Layer = Layout.Layers[LayerIndex];
		if (!Layer.Attributes.Contains(Attribute))
		{
			continue;
		}

		// Special case, the whole layer decodes as one packed base color (mirrors the Unpack bYCoCg case)
		if (Layer.bYCoCg)
		{
			check(Layer.Attributes.Num() == 1);
			return MakeAttributeSlice(LayerIndex, 0, 0, EAttributeDecodeOp::BaseColorYCoCg);
		}

		if (Layer.Identity == EMaterialCacheAttributeIdentity::None)
		{
			const int32 Offset = GetMaterialCacheLayerAttributeSwizzleOffset(Layer, Attribute, /* bIsStore */ true);
			const int32 Count  = GetMaterialCacheAttributeComponentCount(Attribute, /* bIsStore */ true);
			return MakeAttributeSlice(LayerIndex, Offset, Count, Attribute == EMaterialCacheAttribute::Normal ? GetNormalDecodeOp(Layer) : EAttributeDecodeOp::None);
		}

		// Packed identities have fixed component mappings, one arm per UnpackMaterialCacheABuffer_<N> identity case below
		switch (Layer.Identity)
		{
			default:
			{
				checkNoEntry();
				break;
			}
			case EMaterialCacheAttributeIdentity::BaseColorRoughness:
			{
				if (Attribute == EMaterialCacheAttribute::BaseColor)
				{
					return MakeAttributeSlice(LayerIndex, 0, 3);
				}
				if (Attribute == EMaterialCacheAttribute::Roughness)
				{
					return MakeAttributeSlice(LayerIndex, 3, 1);
				}
				break;
			}
			case EMaterialCacheAttributeIdentity::NormalSpecularOpacity:
			{
				if (Attribute == EMaterialCacheAttribute::Normal)
				{
					return MakeAttributeSlice(LayerIndex, 0, 2, GetNormalDecodeOp(Layer));
				}
				if (Attribute == EMaterialCacheAttribute::Specular)
				{
					return MakeAttributeSlice(LayerIndex, 2, 1);
				}
				if (Attribute == EMaterialCacheAttribute::Opacity)
				{
					return MakeAttributeSlice(LayerIndex, 3, 1);
				}
				break;
			}
			case EMaterialCacheAttributeIdentity::SpecularRoughnessMetallicOpacity:
			{
				if (Attribute == EMaterialCacheAttribute::Specular)
				{
					return MakeAttributeSlice(LayerIndex, 0, 1);
				}
				if (Attribute == EMaterialCacheAttribute::Roughness)
				{
					return MakeAttributeSlice(LayerIndex, 1, 1);
				}
				if (Attribute == EMaterialCacheAttribute::Metallic)
				{
					return MakeAttributeSlice(LayerIndex, 2, 1);
				}
				if (Attribute == EMaterialCacheAttribute::Opacity)
				{
					return MakeAttributeSlice(LayerIndex, 3, 1);
				}
				break;
			}
			case EMaterialCacheAttributeIdentity::MetallicWorldPositionOffset:
			{
				if (Attribute == EMaterialCacheAttribute::Metallic)
				{
					return MakeAttributeSlice(LayerIndex, 0, 1);
				}
				if (Attribute == EMaterialCacheAttribute::WorldPosition)
				{
					return MakeAttributeSlice(LayerIndex, 1, 3);
				}
				break;
			}
			case EMaterialCacheAttributeIdentity::RoughnessMetallic:
			{
				if (Attribute == EMaterialCacheAttribute::Roughness)
				{
					return MakeAttributeSlice(LayerIndex, 0, 1);
				}
				if (Attribute == EMaterialCacheAttribute::Metallic)
				{
					return MakeAttributeSlice(LayerIndex, 1, 1);
				}
				break;
			}
			case EMaterialCacheAttributeIdentity::Displacement:
			{
				if (Attribute == EMaterialCacheAttribute::Displacement)
				{
					return MakeAttributeSlice(LayerIndex, 0, 1);
				}
				break;
			}
		}

		// The layer contains the attribute but its identity mapping does not, which means the mapping above has fallen
		// out of lockstep with PackMaterialCacheAttributeLayers or the Unpack generator below.
		checkNoEntry();
		return FAttributeDecode{};
	}

	return FAttributeDecode{};
}

void GenerateHLSL(FMaterial const* Material, FModule const* Module, TMap<FString, FString>& OutParameters)
{
	// All templated sections
	FString GeneratedTypes;
	FString GeneratedCommon;
	FString GeneratedPass;

	// If there's no material cache, early out
	if (!Material->SamplesMaterialCache() && !Material->IsDefaultMaterial())
	{
		OutParameters.Add(TEXT("material_cache_types"),  GeneratedTypes);
		OutParameters.Add(TEXT("material_cache_common"), GeneratedCommon);
		OutParameters.Add(TEXT("material_cache_pass"),   GeneratedPass);
		return;
	}

	// The sidecar (populated at emit time) carries the per-tag-stack layouts. Reading it does not mutate the module,
	// but FUserData::Get is non-const, so unwrap the const module for the lookup only.
	FMaterialCacheTranslationData* Data = const_cast<FModule*>(Module)->UserData().Get<FMaterialCacheTranslationData>();

	// Allow materials to output to the material cache without a node, such as with default materials. So pack the
	// default tag. The default tag is not registered on the FUniformExpressionSet (mirrors legacy).
	TArray<FMaterialCacheTagLayout> DefaultStorage;
	TConstArrayView<FMaterialCacheTagLayout> Layouts;
	if (Data && Data->StackLayouts.Num() > 0)
	{
		Layouts = Data->StackLayouts;
	}
	else
	{
		FMaterialCacheTagLayout& DefaultLayout = DefaultStorage.AddDefaulted_GetRef();
		PackMaterialCacheAttributeLayers(DefaultMaterialCacheAttributes, DefaultLayout.Layers);
		Layouts = DefaultStorage;
	}

	// Generate structures and definitions per tag (unique). The tag stack index is the array index.
	for (int32 StackIndex = 0; StackIndex < Layouts.Num(); ++StackIndex)
	{
		const FMaterialCacheTagLayout& Tag = Layouts[StackIndex];

		// Tag_0 Tag_1...
		FString Postfix = FString::Printf(TEXT("%d"), StackIndex);

		// struct FMaterialCacheABuffer { ... }
		// Stores the unpacked attributes
		{
			GeneratedTypes += FString::Printf(TEXT("struct FMaterialCacheABuffer_%s\n"), *Postfix);
			GeneratedTypes += TEXT("{\n");

			GeneratedTypes += TEXT("\tfloat Weight;\n");
			GeneratedTypes += TEXT("\tbool Clipped;\n");

			// Naming counter
			uint32 LocalCounter = 0;

			// Store the individual attributes, not the layers
			for (int32 i = 0; i < Tag.Layers.Num(); i++)
			{
				const FMaterialCacheLayer& Layer = Tag.Layers[i];

				for (EMaterialCacheAttribute Attribute : Layer.Attributes)
				{
					GeneratedTypes += FString::Printf(
						TEXT("\tfloat%u %s;\n"),
						GetMaterialCacheAttributeComponentCount(Attribute, false),
						*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(Attribute), LocalCounter++)
					);
				}
			}

			GeneratedTypes += TEXT("};\n\n");
		}

		// FMaterialCacheABuffer_% DefaultMaterialCacheABuffer()
		// Get the default ABuffer
		{
			GeneratedCommon += FString::Printf(TEXT("FMaterialCacheABuffer_%s DefaultMaterialCacheABuffer_%s()\n"), *Postfix, *Postfix);
			GeneratedCommon += TEXT("{\n");
			GeneratedCommon += FString::Printf(TEXT("\tFMaterialCacheABuffer_%s ABuffer = (FMaterialCacheABuffer_%s)0;\n"), *Postfix, *Postfix);
			GeneratedCommon += TEXT("\tABuffer.Weight = 1.0f;\n");

			// Naming counter
			uint32 LocalCounter = 0;

			for (int32 i = 0; i < Tag.Layers.Num(); i++)
			{
				const FMaterialCacheLayer& Layer = Tag.Layers[i];

				for (EMaterialCacheAttribute Attribute : Layer.Attributes)
				{
					FString DefaultValue;

					if (Attribute == EMaterialCacheAttribute::Normal)
					{
						DefaultValue = TEXT("float3(0, 0, 1)");
					}

					// Just use the defaulted (0)
					if (DefaultValue.IsEmpty())
					{
						LocalCounter++;
						continue;
					}

					GeneratedCommon += FString::Printf(
						TEXT("\tABuffer.%s = %s;\n"),
						*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(Attribute), LocalCounter++),
						*DefaultValue
					);
				}
			}

			GeneratedCommon += TEXT("\treturn ABuffer;\n");
			GeneratedCommon += TEXT("}\n\n");
		}

		// FMaterialCacheABuffer_% UnpackMaterialCacheABuffer(float4 Layer0, ...)
		// Unpack an ABuffer from its layers
		{
			FString ParameterStack;

			// Setup parameter stack
			// Note: Initially used arrays float4 Layers[N], however, this doesn't work cleanly with the translator when getting the parameter codes
			for (int32 i = 0; i < Tag.Layers.Num(); i++)
			{
				if (i != 0)
				{
					ParameterStack += TEXT(", ");
				}

				ParameterStack += FString::Printf(TEXT("float4 Layer%i"), i);
			}

			GeneratedCommon += FString::Printf(TEXT("FMaterialCacheABuffer_%s UnpackMaterialCacheABuffer_%s(%s)\n"), *Postfix, *Postfix, *ParameterStack);
			GeneratedCommon += TEXT("{\n");
			GeneratedCommon += FString::Printf(TEXT("\tFMaterialCacheABuffer_%s ABuffer = (FMaterialCacheABuffer_%s)0;\n"), *Postfix, *Postfix);

			// Naming counter
			uint32 LocalCounter = 0;

			for (int32 i = 0; i < Tag.Layers.Num(); i++)
			{
				const FMaterialCacheLayer& Layer = Tag.Layers[i];

				// Special case
				if (Layer.bYCoCg)
				{
					GeneratedCommon += FString::Printf(
						TEXT("\tABuffer.%s = VirtualTextureUnpackBaseColorYCoCg(Layer%i.xyzw);\n"),
						*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(Layer.Attributes[0]), LocalCounter++),
						i
					);

					check(Layer.Attributes.Num() == 1);
					continue;
				}

				if (Layer.Identity == EMaterialCacheAttributeIdentity::None)
				{
					for (EMaterialCacheAttribute Attribute : Layer.Attributes)
					{
						FString Value = FString::Printf(TEXT("Layer%i.%s"), i, *GetAttributeSwizzleString(Layer, Attribute, true));

						switch (Attribute)
						{
							default:
								break;
							case EMaterialCacheAttribute::Normal:
							{
								if (Layer.bWorldSpaceNormals)
								{
									Value = FString::Printf(TEXT("OctahedronToUnitVector(%s * 2.0f - 1.0f)"), *Value);
								}
								else
								{
									Value = FString::Printf(TEXT("UnpackMaterialCacheTSNormal(%s)"), *Value);
								}
								break;
							}
						}

						GeneratedCommon += FString::Printf(
							TEXT("\tABuffer.%s = %s;\n"),
							*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(Attribute), LocalCounter++),
							*Value
						);
					}
				}
				else
				{
					switch (Layer.Identity)
					{
						default:
						{
							checkNoEntry();
							break;
						}
						case EMaterialCacheAttributeIdentity::BaseColorRoughness:
						{
							GeneratedCommon += FString::Printf(
								TEXT("\tABuffer.%s = Layer%i.xyz;\n"),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::BaseColor), LocalCounter++),
								i
							);

							GeneratedCommon += FString::Printf(
								TEXT("\tABuffer.%s = Layer%i.w;\n"),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Roughness), LocalCounter++),
								i
							);
							break;
						}
						case EMaterialCacheAttributeIdentity::NormalSpecularOpacity:
						{
							const TCHAR* NormalDecodeFormat = Layer.bWorldSpaceNormals
								? TEXT("\tABuffer.{0} = OctahedronToUnitVector(Layer{1}.xy * 2.0f - 1.0f);\n")
								: TEXT("\tABuffer.{0} = UnpackMaterialCacheTSNormal(Layer{1}.xy);\n");

							GeneratedCommon += FString::Format(NormalDecodeFormat, {
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Normal), LocalCounter++),
								i
							});

							GeneratedCommon += FString::Printf(
								TEXT("\tABuffer.%s = Layer%i.z;\n"),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Specular), LocalCounter++),
								i
							);

							GeneratedCommon += FString::Printf(
								TEXT("\tABuffer.%s = Layer%i.w;\n"),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Opacity), LocalCounter++),
								i
							);
							break;
						}
						case EMaterialCacheAttributeIdentity::SpecularRoughnessMetallicOpacity:
						{
							GeneratedCommon += FString::Printf(
								TEXT("\tABuffer.%s = Layer%i.x;\n"),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Specular), LocalCounter++),
								i
							);

							GeneratedCommon += FString::Printf(
								TEXT("\tABuffer.%s = Layer%i.y;\n"),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Roughness), LocalCounter++),
								i
							);

							GeneratedCommon += FString::Printf(
								TEXT("\tABuffer.%s = Layer%i.z;\n"),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Metallic), LocalCounter++),
								i
							);

							GeneratedCommon += FString::Printf(
								TEXT("\tABuffer.%s = Layer%i.w;\n"),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Opacity), LocalCounter++),
								i
							);
							break;
						}
						case EMaterialCacheAttributeIdentity::MetallicWorldPositionOffset:
						{
							GeneratedCommon += FString::Printf(
								TEXT("\tABuffer.%s = Layer%i.x;\n"),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Metallic), LocalCounter++),
								i
							);

							GeneratedCommon += FString::Printf(
								TEXT("\tABuffer.%s = Layer%i.yzw;\n"),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::WorldPosition), LocalCounter++),
								i
							);
							break;
						}
						case EMaterialCacheAttributeIdentity::RoughnessMetallic:
						{
							GeneratedCommon += FString::Printf(
								TEXT("\tABuffer.%s = Layer%i.x;\n"),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Roughness), LocalCounter++),
								i
							);

							GeneratedCommon += FString::Printf(
								TEXT("\tABuffer.%s = Layer%i.y;\n"),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Metallic), LocalCounter++),
								i
							);
							break;
						}
						case EMaterialCacheAttributeIdentity::Displacement:
						{
							GeneratedCommon += FString::Printf(
								TEXT("\tABuffer.%s = Layer%i.x;\n"),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Displacement), LocalCounter++),
								i
							);
							break;
						}
					}
				}
			}

			GeneratedCommon += TEXT("\treturn ABuffer;\n");
			GeneratedCommon += TEXT("}\n\n");
		}

		// FMaterialCacheABuffer_% MakeMaterialCacheABuffer(<flat attributes>)
		// MIR-only: constructor helper backing the write-path make-ABuffer extern. Takes each flat-packed attribute
		// (declaration-flattened order, matching the ABuffer fields) and assigns it directly.
		{
			FString ParameterStack;
			FString Assignments;

			uint32 LocalCounter = 0;
			for (int32 i = 0; i < Tag.Layers.Num(); i++)
			{
				const FMaterialCacheLayer& Layer = Tag.Layers[i];

				for (EMaterialCacheAttribute Attribute : Layer.Attributes)
				{
					FString FieldName = FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(Attribute), LocalCounter++);

					if (!ParameterStack.IsEmpty())
					{
						ParameterStack += TEXT(", ");
					}

					ParameterStack += FString::Printf(TEXT("float%u %s"), GetMaterialCacheAttributeComponentCount(Attribute, false), *FieldName);
					Assignments    += FString::Printf(TEXT("\tABuffer.%s = %s;\n"), *FieldName, *FieldName);
				}
			}

			GeneratedCommon += FString::Printf(TEXT("FMaterialCacheABuffer_%s MakeMaterialCacheABuffer_%s(%s)\n"), *Postfix, *Postfix, *ParameterStack);
			GeneratedCommon += TEXT("{\n");
			GeneratedCommon += FString::Printf(TEXT("\tFMaterialCacheABuffer_%s ABuffer = (FMaterialCacheABuffer_%s)0;\n"), *Postfix, *Postfix);
			GeneratedCommon += TEXT("\tABuffer.Weight = 1.0f;\n");
			GeneratedCommon += Assignments;
			GeneratedCommon += TEXT("\treturn ABuffer;\n");
			GeneratedCommon += TEXT("}\n\n");
		}

		// FMaterialCacheABuffer_% GetABufferFromMaterialInputs(...)
		// Constructs an ABuffer from the material inputs, a helper function
		{
			GeneratedPass += FString::Printf(TEXT("FMaterialCacheABuffer_%s GetABufferFromMaterialInputs_%s(in FPixelMaterialInputs PixelMaterialInputs)\n"), *Postfix, *Postfix);
			GeneratedPass += TEXT("{\n");

			GeneratedPass += FString::Printf(TEXT("\tFMaterialCacheABuffer_%s ABuffer = (FMaterialCacheABuffer_%s)0;\n"), *Postfix, *Postfix);
			GeneratedPass += TEXT("\tABuffer.Weight = 1.0f;\n");

			// Naming counter
			uint32 LocalCounter = 0;

			for (int32 i = 0; i < Tag.Layers.Num(); i++)
			{
				const FMaterialCacheLayer& Layer = Tag.Layers[i];

				for (EMaterialCacheAttribute Attribute : Layer.Attributes)
				{
					FString Value;
					switch (Attribute)
					{
					case EMaterialCacheAttribute::BaseColor:
						Value = TEXT("saturate(PixelMaterialInputs.BaseColor)");
						break;
					case EMaterialCacheAttribute::Normal:
						Value = TEXT("normalize(PixelMaterialInputs.Normal)");
						break;
					case EMaterialCacheAttribute::Roughness:
						Value = TEXT("saturate(PixelMaterialInputs.Roughness)");
						break;
					case EMaterialCacheAttribute::Specular:
						Value = TEXT("saturate(PixelMaterialInputs.Specular)");
						break;
					case EMaterialCacheAttribute::Metallic:
						Value = TEXT("saturate(PixelMaterialInputs.Metallic)");
						break;
					case EMaterialCacheAttribute::Displacement:
						Value = TEXT("saturate(PixelMaterialInputs.Displacement)");
						break;
					case EMaterialCacheAttribute::Opacity:
					case EMaterialCacheAttribute::WorldPosition:
					case EMaterialCacheAttribute::WorldHeight:
					case EMaterialCacheAttribute::Mask:
					case EMaterialCacheAttribute::Float:
						LocalCounter++;
						continue;
					}

					GeneratedPass += FString::Printf(
						TEXT("\tABuffer.%s = %s;\n"),
						*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(Attribute), LocalCounter++),
						*Value
					);
				}
			}

			GeneratedPass += TEXT("\treturn ABuffer;\n");
			GeneratedPass += TEXT("}\n\n");
		}

		// FMaterialCacheABuffer_% LoadMaterialCacheABufferPixel(...)
		// Load the material cache ABuffer from a given location
		// ! This is only used for the actual material cache rendering, hence why the destinatioon ABuffer targets arent differentiated
		{
			GeneratedPass += FString::Printf(TEXT("FMaterialCacheABuffer_%s LoadMaterialCacheABufferPixel_%s(uint3 PhysicalLocation, uint2 PagePixel)\n"), *Postfix, *Postfix);
			GeneratedPass += TEXT("{\n");
			GeneratedPass += TEXT("\tPhysicalLocation.xy += PagePixel;\n");

			FString ArgumentStack;

			for (int32 i = 0; i < Tag.Layers.Num(); i++)
			{
				if (i != 0)
				{
					ArgumentStack += TEXT(", ");
				}

				ArgumentStack += FString::Printf(TEXT("MaterialCachePass.RWABuffer_%i[PhysicalLocation]"), i);
			}

			GeneratedPass += FString::Printf(TEXT("\treturn UnpackMaterialCacheABuffer_%s(%s);\n"), *Postfix, *ArgumentStack);
			GeneratedPass += TEXT("}\n\n");
		}

		// FMaterialCacheABuffer_% StoreMaterialCacheABufferPixel(...)
		// Store the material cache ABuffer to a given location
		// ! This is only used for the actual material cache rendering, hence why the destinatioon ABuffer targets arent differentiated
		{
			GeneratedPass += FString::Printf(TEXT("void StoreMaterialCacheABufferPixel_%s(in FMaterialCacheABuffer_%s ABuffer, uint3 PhysicalLocation, uint2 PagePixel)\n"), *Postfix, *Postfix);
			GeneratedPass += TEXT("{\n");

			GeneratedPass += TEXT("\tPhysicalLocation.xy += PagePixel;\n");

			// Naming counter
			uint32 LocalCounter = 0;

			for (int32 i = 0; i < Tag.Layers.Num(); i++)
			{
				const FMaterialCacheLayer& Layer = Tag.Layers[i];

				GeneratedPass += FString::Printf(TEXT("\tfloat4 Layer%i = 0;\n"), i);

				if (Layer.Identity == EMaterialCacheAttributeIdentity::None)
				{
					for (EMaterialCacheAttribute Attribute : Layer.Attributes)
					{
						FString Value = FString::Printf(TEXT("ABuffer.%s%u"), *GetMaterialCacheAttributeDecoration(Attribute), LocalCounter++);

						switch (Attribute)
						{
							default:
								break;
							case EMaterialCacheAttribute::Normal:
							{
								if (Layer.bWorldSpaceNormals)
								{
									Value = FString::Printf(TEXT("UnitVectorToOctahedron(%s.xyz) * 0.5f + 0.5f"), *Value);
								}
								else
								{
									Value = FString::Printf(TEXT("PackMaterialCacheTSNormal(%s)"), *Value);
								}
								break;
							}
						}

						GeneratedPass += FString::Printf(
							TEXT("\tLayer%u.%s = %s;\n"),
							i,
							*GetAttributeSwizzleString(Layer, Attribute, true),
							*Value
						);
					}
				}
				else
				{
					switch (Layer.Identity)
					{
						default:
						{
							checkNoEntry();
							break;
						}
						case EMaterialCacheAttributeIdentity::BaseColorRoughness:
						{
							int32 BaseColorIndex = LocalCounter++;
							int32 RoughnessIndex = LocalCounter++;

							GeneratedPass += FString::Printf(
								TEXT("\tLayer%u = float4(ABuffer.%s, ABuffer.%s);\n"),
								i,
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::BaseColor), BaseColorIndex),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Roughness), RoughnessIndex)
							);
							break;
						}
						case EMaterialCacheAttributeIdentity::NormalSpecularOpacity:
						{
							int32 NormalIndex = LocalCounter++;
							int32 SpecularIndex = LocalCounter++;
							int32 OpacityIndex = LocalCounter++;

							const TCHAR* NormalEncodeFormat = Layer.bWorldSpaceNormals
								? TEXT("\tLayer{0} = float4(UnitVectorToOctahedron(ABuffer.{1}.xyz) * 0.5f + 0.5f, ABuffer.{2}, ABuffer.{3});\n")
								: TEXT("\tLayer{0} = float4(PackMaterialCacheTSNormal(ABuffer.{1}), ABuffer.{2}, ABuffer.{3});\n");

							GeneratedPass += FString::Format(NormalEncodeFormat, {
								i,
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Normal), NormalIndex),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Specular), SpecularIndex),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Opacity), OpacityIndex)
							});
							break;
						}
						case EMaterialCacheAttributeIdentity::SpecularRoughnessMetallicOpacity:
						{
							int32 SpecularIndex = LocalCounter++;
							int32 RoughnessIndex = LocalCounter++;
							int32 MetallicIndex = LocalCounter++;
							int32 OpacityIndex = LocalCounter++;

							GeneratedPass += FString::Printf(
								TEXT("\tLayer%u = float4(ABuffer.%s, ABuffer.%s, ABuffer.%s, ABuffer.%s);\n"),
								i,
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Specular), SpecularIndex),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Roughness), RoughnessIndex),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Metallic), MetallicIndex),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Opacity), OpacityIndex)
							);
							break;
						}
						case EMaterialCacheAttributeIdentity::MetallicWorldPositionOffset:
						{
							int32 MetallicIndex = LocalCounter++;
							int32 PositionIndex = LocalCounter++;

							GeneratedPass += FString::Printf(
								TEXT("\tLayer%u = float4(ABuffer.%s, ABuffer.%s);\n"),
								i,
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Metallic), MetallicIndex),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::WorldPosition), PositionIndex)
							);
							break;
						}
						case EMaterialCacheAttributeIdentity::RoughnessMetallic:
						{
							int32 RoughnessIndex = LocalCounter++;
							int32 MetallicIndex = LocalCounter++;

							GeneratedPass += FString::Printf(
								TEXT("\tLayer%u = float4(ABuffer.%s, ABuffer.%s, 0, 0);\n"),
								i,
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Roughness), RoughnessIndex),
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Metallic), MetallicIndex)
							);
							break;
						}
						case EMaterialCacheAttributeIdentity::Displacement:
						{
							int32 DisplacementIndex = LocalCounter++;

							GeneratedPass += FString::Printf(
								TEXT("\tLayer%u = float4(ABuffer.%s, 0, 0, 0);\n"),
								i,
								*FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(EMaterialCacheAttribute::Displacement), DisplacementIndex)
							);
							break;
						}
					}
				}

				GeneratedPass += FString::Printf(
					TEXT("\tMaterialCachePass.RWABuffer_%i[PhysicalLocation] = Layer%u;\n"),
					i, i
				);
			}

			GeneratedPass += TEXT("}\n\n");
		}

		// FMaterialCacheABuffer_% BlendMaterialCacheFixedFunctionLerp(...)
		// Interpolates all attributes, fixed function style, of an ABuffer
		{
			GeneratedPass += FString::Printf(TEXT("FMaterialCacheABuffer_%s BlendMaterialCacheFixedFunctionLerp_%s(in FMaterialCacheABuffer_%s Bottom, in FMaterialCacheABuffer_%s Top, float Weight)\n"), *Postfix, *Postfix, *Postfix, *Postfix);
			GeneratedPass += TEXT("{\n");
			GeneratedPass += FString::Printf(TEXT("\tFMaterialCacheABuffer_%s Out = (FMaterialCacheABuffer_%s)0;\n"), *Postfix, *Postfix);

			// Naming counter
			uint32 LocalCounter = 0;

			for (int32 i = 0; i < Tag.Layers.Num(); i++)
			{
				const FMaterialCacheLayer& Layer = Tag.Layers[i];

				for (EMaterialCacheAttribute Attribute : Layer.Attributes)
				{
					FString Name = FString::Printf(TEXT("%s%u"), *GetMaterialCacheAttributeDecoration(Attribute), LocalCounter++);

					GeneratedPass += FString::Printf(
						TEXT("\tOut.%s = lerp(Bottom.%s, Top.%s, Weight);\n"),
						*Name, *Name, *Name
					);
				}
			}

			GeneratedPass += TEXT("\treturn Out;\n");
			GeneratedPass += TEXT("}\n\n");
		}
	}

	// MIR-only: per-pixel custom outputs already fan out to both the pixel and the analytic-derivative (compute) entry
	// points, so the analytic twin the cache pass references is just an alias. Emit it for each tag that has a writer.
	if (Data)
	{
		for (int32 StackIndex = 0; StackIndex < Data->PendingCustomOutputs.Num(); ++StackIndex)
		{
			if (Data->PendingCustomOutputs[StackIndex])
			{
				GeneratedCommon += FString::Printf(TEXT("#define GetMaterialCache%d_Analytic GetMaterialCache%d\n"), StackIndex, StackIndex);
			}
		}
	}

	// Replace templated sections
	OutParameters.Add(TEXT("material_cache_types"),  GeneratedTypes);
	OutParameters.Add(TEXT("material_cache_common"), GeneratedCommon);
	OutParameters.Add(TEXT("material_cache_pass"),   GeneratedPass);
}

} // namespace MaterialCache
} // namespace MIR

#endif // WITH_EDITOR
