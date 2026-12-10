// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialBakeValidation.h"

#include "MaterialBakeAsset.h"
#include "MaterialBakeTool.h"
#include "IMaterialBakingModule.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialExpressionMaterialAttributeLayers.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialLayersFunctions.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "RenderUtils.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "MaterialBakeValidation"

namespace UE::MaterialBakeTool::Private
{
namespace
{
#if WITH_DEV_AUTOMATION_TESTS
	TSet<const UObject*> SimulatedMissingGraphs;
	TOptional<bool> SimulatedSubstrate;
#endif

	bool HasSubstrateRoot(TNotNull<const UMaterialInterface*> Material)
	{
		const UMaterial* BaseMaterial = Material->GetMaterial();
		const UMaterialEditorOnlyData* EditorOnlyData = BaseMaterial != nullptr ? BaseMaterial->GetEditorOnlyData() : nullptr;
		return EditorOnlyData != nullptr && EditorOnlyData->FrontMaterial.GetTracedInput().Expression != nullptr;
	}

	/** The properties IsPropertyActive still evaluates for a material shown as Substrate, besides its Front Material. */
	bool IsSubstrateRootProperty(EMaterialProperty Property)
	{
		switch (Property)
		{
			case MP_Refraction:
			case MP_Opacity:
			case MP_OpacityMask:
			case MP_AmbientOcclusion:
			case MP_WorldPositionOffset:
			case MP_Displacement:
			case MP_PixelDepthOffset:
			case MP_SurfaceThickness:
			case MP_FrontMaterial:
			case MP_MaterialAttributes:
				return true;
			default:
				return Property >= MP_CustomizedUVs0 && Property <= MP_CustomizedUVs7;
		}
	}

	bool IsSubstrateExport(const UMaterialInterface& Material)
	{
#if WITH_DEV_AUTOMATION_TESTS
		if (SimulatedSubstrate.IsSet())
		{
			return SimulatedSubstrate.GetValue();
		}
#endif
		if (!Substrate::IsSubstrateEnabled())
		{
			return false;
		}

		const bool bUsesHiddenLegacyConversion = Substrate::IsHiddenMaterialAssetConversionEnabled() && !HasSubstrateRoot(&Material);

		// The translator falls back to legacy compilation for hidden legacy-root conversion with a blendable GBuffer.
		return !bUsesHiddenLegacyConversion || !Substrate::IsSubstrateBlendableGBufferEnabled(GMaxRHIShaderPlatform);
	}

	bool IsMissingGraphSimulated(const UObject& Object)
	{
#if WITH_DEV_AUTOMATION_TESTS
		return SimulatedMissingGraphs.Contains(&Object);
#else
		return false;
#endif
	}

	class FMessageList
	{
	public:
		explicit FMessageList(TArray<FValidationMessage>& InMessages)
			: Messages(InMessages)
		{
		}

		void AddError(FText Text)
		{
			Messages.Add({ true, MoveTemp(Text) });
		}

		void AddWarning(FText Text)
		{
			Messages.Add({ false, MoveTemp(Text) });
		}

	private:
		TArray<FValidationMessage>& Messages;
	};

	FText GetEntryLabel(const FMaterialBakeEntry& Entry, int32 EntryIndex)
	{
		if (Entry.Name.IsNone())
		{
			return FText::Format(LOCTEXT("UnnamedEntryLabel", "#{0}"), FText::AsNumber(EntryIndex));
		}
		return FText::FromName(Entry.Name);
	}

	FText GetPropertyLabel(EMaterialProperty Property, const UMaterialInterface* Material)
	{
		return UMaterialBakeAsset::GetPropertyDisplayName(Property, Material);
	}

	FText GetChannelLabel(int32 Channel)
	{
		static const FText Labels[4] =
		{
			LOCTEXT("ChannelR", "R"),
			LOCTEXT("ChannelG", "G"),
			LOCTEXT("ChannelB", "B"),
			LOCTEXT("ChannelA", "A")
		};
		return Labels[FMath::Clamp(Channel, 0, 3)];
	}

	EMaterialParameterType ToMaterialParameterType(EMaterialBakeParameterType Type)
	{
		switch (Type)
		{
			case EMaterialBakeParameterType::Vector:
				return EMaterialParameterType::Vector;
			case EMaterialBakeParameterType::Texture:
				return EMaterialParameterType::Texture;
			case EMaterialBakeParameterType::StaticSwitch:
				return EMaterialParameterType::StaticSwitch;
			default:
				return EMaterialParameterType::Scalar;
		}
	}

	FText GetParameterLabel(const FMaterialParameterInfo& Parameter)
	{
		if (Parameter.Association == GlobalParameter)
		{
			return FText::FromName(Parameter.Name);
		}

		const FText Association = Parameter.Association == LayerParameter
			? LOCTEXT("LayerAssociation", "layer")
			: LOCTEXT("BlendAssociation", "blend");
		return FText::Format(LOCTEXT("LayerParameterLabel", "{0} ({1} {2})"), FText::FromName(Parameter.Name), Association, FText::AsNumber(Parameter.Index));
	}

	/** Add every function reachable from Function that lacks its graph to OutMissing. */
	void CollectFunctionsMissingGraph(const UMaterialFunctionInterface* Function, TSet<const UMaterialFunctionInterface*>& Visited, TArray<const UMaterialFunctionInterface*>& OutMissing);

	void CollectFunctionsMissingGraph(TConstArrayView<TObjectPtr<UMaterialExpression>> Expressions, TSet<const UMaterialFunctionInterface*>& Visited, TArray<const UMaterialFunctionInterface*>& OutMissing)
	{
		for (const TObjectPtr<UMaterialExpression>& Expression : Expressions)
		{
			if (const UMaterialExpressionMaterialFunctionCall* FunctionCall = Cast<UMaterialExpressionMaterialFunctionCall>(Expression))
			{
				CollectFunctionsMissingGraph(FunctionCall->MaterialFunction, Visited, OutMissing);
			}
			else if (const UMaterialExpressionMaterialAttributeLayers* LayersExpression = Cast<UMaterialExpressionMaterialAttributeLayers>(Expression))
			{
				for (const TObjectPtr<UMaterialFunctionInterface>& Layer : LayersExpression->DefaultLayers.Layers)
				{
					CollectFunctionsMissingGraph(Layer, Visited, OutMissing);
				}
				for (const TObjectPtr<UMaterialFunctionInterface>& Blend : LayersExpression->DefaultLayers.Blends)
				{
					CollectFunctionsMissingGraph(Blend, Visited, OutMissing);
				}
			}
		}
	}

	void CollectFunctionsMissingGraph(const UMaterialFunctionInterface* Function, TSet<const UMaterialFunctionInterface*>& Visited, TArray<const UMaterialFunctionInterface*>& OutMissing)
	{
		if (Function == nullptr)
		{
			return;
		}

		// A function instance compiles from its base function's graph.
		const UMaterialFunctionInterface* BaseFunction = Function->GetBaseFunction();
		if (BaseFunction == nullptr || Visited.Contains(BaseFunction))
		{
			return;
		}
		Visited.Add(BaseFunction);

		if (!HasEditorOnlyGraph(*BaseFunction))
		{
			// Without the graph there are no expressions to follow into nested functions.
			OutMissing.Add(BaseFunction);
			return;
		}

		CollectFunctionsMissingGraph(BaseFunction->GetExpressions(), Visited, OutMissing);
	}

	void CollectMaterialFunctionsMissingGraph(const UMaterialInterface& Material, TArray<const UMaterialFunctionInterface*>& OutMissing)
	{
		TSet<const UMaterialFunctionInterface*> Visited;
		CollectFunctionsMissingGraph(Material.GetMaterial()->GetPartial<FMaterialBuildData>().GetExpressions(), Visited, OutMissing);

		FMaterialLayersFunctions Layers;
		if (Material.GetMaterialLayers(Layers))
		{
			for (const TObjectPtr<UMaterialFunctionInterface>& Layer : Layers.Layers)
			{
				CollectFunctionsMissingGraph(Layer, Visited, OutMissing);
			}
			for (const TObjectPtr<UMaterialFunctionInterface>& Blend : Layers.Blends)
			{
				CollectFunctionsMissingGraph(Blend, Visited, OutMissing);
			}
		}
	}

	/**
	 * Check that everything the entry's material compiles from has its editor-only graph: the base
	 * material, and every function and layer it calls, including layers set on an instance.
	 */
	void ValidateMaterialGraphs(const FMaterialBakeEntry& Entry, const FText& EntryLabel, bool bHasStaticSwitchOverrides, FMessageList& Messages)
	{
		const UMaterialInterface* Material = Entry.Material;
		const UMaterial* BaseMaterial = Material->GetMaterial();
		if (BaseMaterial == nullptr)
		{
			Messages.AddError(FText::Format(
				LOCTEXT("NoBaseMaterial", "Entry '{0}': material '{1}' has no base material."),
				EntryLabel, FText::FromString(Material->GetPathName())));
			return;
		}

		if (!HasEditorOnlyGraph(*BaseMaterial))
		{
			if (BaseMaterial == Material)
			{
				Messages.AddError(FText::Format(
					LOCTEXT("MaterialMissingGraph", "Entry '{0}': material '{1}' has no editor-only graph, so it can't be baked. It was cooked without its editor data; baking compiles the material from its graph."),
					EntryLabel, FText::FromString(BaseMaterial->GetPathName())));
			}
			else
			{
				Messages.AddError(FText::Format(
					LOCTEXT("BaseMaterialMissingGraph", "Entry '{0}': base material '{1}' (of '{2}') has no editor-only graph, so it can't be baked. It was cooked without its editor data; baking compiles the base material from its graph."),
					EntryLabel, FText::FromString(BaseMaterial->GetPathName()), FText::FromString(Material->GetPathName())));
			}

			if (bHasStaticSwitchOverrides)
			{
				Messages.AddError(FText::Format(
					LOCTEXT("StaticSwitchMissingGraph", "Entry '{0}': static switch overrides need base material '{1}' to have its editor-only graph, to compile the new shader permutation."),
					EntryLabel, FText::FromString(BaseMaterial->GetPathName())));
			}

			// Without the graph there are no function calls to follow.
			return;
		}

		TArray<const UMaterialFunctionInterface*> Missing;
		CollectMaterialFunctionsMissingGraph(*Material, Missing);

		for (const UMaterialFunctionInterface* Function : Missing)
		{
			Messages.AddError(FText::Format(
				LOCTEXT("FunctionMissingGraph", "Entry '{0}': material function '{1}', used by '{2}', has no editor-only graph, so the material can't be baked. It was cooked without its editor data; baking compiles every function the material uses from its graph."),
				EntryLabel, FText::FromString(Function->GetPathName()), FText::FromString(Material->GetPathName())));
		}
	}

	/** Check one list of overrides on its own, without reference to a material. */
	void ValidateOverrideList(TConstArrayView<FMaterialBakeParameterOverride> Overrides, const FText& OwnerLabel, FMessageList& Messages)
	{
		TSet<FMaterialParameterInfo> Seen;
		for (const FMaterialBakeParameterOverride& Override : Overrides)
		{
			if (Override.Parameter.Name.IsNone())
			{
				Messages.AddError(FText::Format(LOCTEXT("OverrideNoName", "{0}: a parameter override has no parameter name."), OwnerLabel));
				continue;
			}

			const FText ParameterLabel = GetParameterLabel(Override.Parameter);

			bool bAlreadySeen = false;
			Seen.Add(Override.Parameter, &bAlreadySeen);
			if (bAlreadySeen)
			{
				Messages.AddError(FText::Format(LOCTEXT("OverrideDuplicate", "{0}: parameter '{1}' is overridden more than once."), OwnerLabel, ParameterLabel));
			}

			if (Override.Type != EMaterialBakeParameterType::Texture)
			{
				continue;
			}

			if (Override.TextureSource == EMaterialBakeTextureSource::ExternalTexture)
			{
				if (Override.ExternalTexture == nullptr)
				{
					Messages.AddError(FText::Format(LOCTEXT("OverrideNoTexture", "{0}: texture parameter '{1}' has no texture set."), OwnerLabel, ParameterLabel));
				}
			}
			else if (Override.BakeOutputName.IsNone())
			{
				Messages.AddError(FText::Format(LOCTEXT("OverrideNoBakeOutput", "{0}: texture parameter '{1}' has no bake output name set."), OwnerLabel, ParameterLabel));
			}
		}
	}

	void ValidateOutputReferences(TConstArrayView<FMaterialBakeParameterOverride> Overrides, const FText& OwnerLabel, const TMap<FName, int32>& OutputToProducer, FMessageList& Messages)
	{
		for (const FMaterialBakeParameterOverride& Override : Overrides)
		{
			if (Override.Type == EMaterialBakeParameterType::Texture
				&& Override.TextureSource == EMaterialBakeTextureSource::BakeOutput
				&& !Override.BakeOutputName.IsNone()
				&& !OutputToProducer.Contains(Override.BakeOutputName))
			{
				Messages.AddError(FText::Format(LOCTEXT("OverrideUnknownBakeOutput", "{0}: texture parameter '{1}' references bake output '{2}', which no entry produces."),
					OwnerLabel, GetParameterLabel(Override.Parameter), FText::FromName(Override.BakeOutputName)));
			}
		}
	}

	void ValidateOutput(const FMaterialBakeOutput& Output, const UMaterialInterface* Material, const FText& EntryLabel, FMessageList& Messages)
	{
		const FText OutputLabel = Output.Name.IsNone() ? LOCTEXT("UnnamedOutputLabel", "(unnamed)") : FText::FromName(Output.Name);
		const int32 MaxBakeTextureSize = IMaterialBakingModule::GetMaxBakeTextureSize();
		const bool bOutputSizeIsPositive = Output.Size.X > 0 && Output.Size.Y > 0;
		const bool bOutputSizeExceedsLimit = Output.Size.X > MaxBakeTextureSize || Output.Size.Y > MaxBakeTextureSize;

		if (!bOutputSizeIsPositive)
		{
			Messages.AddError(FText::Format(LOCTEXT("OutputBadSize", "Entry '{0}' output '{1}': size {2}x{3} is invalid."),
				EntryLabel, OutputLabel, FText::AsNumber(Output.Size.X), FText::AsNumber(Output.Size.Y)));
		}
		else if (bOutputSizeExceedsLimit)
		{
			Messages.AddError(FText::Format(LOCTEXT("OutputSizeExceedsLimit", "Entry '{0}' output '{1}': size {2}x{3} exceeds the maximum bake texture size of {4} texels per axis."),
				EntryLabel, OutputLabel, FText::AsNumber(Output.Size.X), FText::AsNumber(Output.Size.Y), FText::AsNumber(MaxBakeTextureSize)));
		}

		if (Output.RenderSizeMode == EMaterialBakeRenderSize::Custom)
		{
			const FIntPoint RenderSize = GetRenderSize(Output);
			if (RenderSize.X <= 0 || RenderSize.Y <= 0)
			{
				Messages.AddError(FText::Format(LOCTEXT("OutputBadRenderSize", "Entry '{0}' output '{1}': render size {2}x{3} is invalid."),
					EntryLabel, OutputLabel, FText::AsNumber(RenderSize.X), FText::AsNumber(RenderSize.Y)));
			}
			else if (RenderSize.X > MaxBakeTextureSize || RenderSize.Y > MaxBakeTextureSize)
			{
				Messages.AddError(FText::Format(LOCTEXT("OutputRenderSizeExceedsLimit", "Entry '{0}' output '{1}': render size {2}x{3} exceeds the maximum bake texture size of {4} texels per axis."),
					EntryLabel, OutputLabel, FText::AsNumber(RenderSize.X), FText::AsNumber(RenderSize.Y), FText::AsNumber(MaxBakeTextureSize)));
			}
		}
		else if (bOutputSizeIsPositive)
		{
			const FIntPoint RenderSize = GetRenderSize(Output);
			// OutputSize renders exactly at Size, so its output-size error already explains this violation.
			if ((RenderSize.X > MaxBakeTextureSize || RenderSize.Y > MaxBakeTextureSize)
				&& !(Output.RenderSizeMode == EMaterialBakeRenderSize::OutputSize && bOutputSizeExceedsLimit))
			{
				Messages.AddError(FText::Format(LOCTEXT("OutputEffectiveRenderSizeExceedsLimit", "Entry '{0}' output '{1}': effective render size {2}x{3} exceeds the maximum bake texture size of {4} texels per axis."),
					EntryLabel, OutputLabel, FText::AsNumber(RenderSize.X), FText::AsNumber(RenderSize.Y), FText::AsNumber(MaxBakeTextureSize)));
			}
		}

		const int32 RequestedScale = GetRequestedSupersampleScale(Output.RenderSizeMode);
		const int32 Scale = GetSupersampleScale(Output);
		if (Scale < RequestedScale && Output.Size.X > 0 && Output.Size.Y > 0)
		{
			FFormatNamedArguments Arguments;
			Arguments.Add(TEXT("Entry"), EntryLabel);
			Arguments.Add(TEXT("Output"), OutputLabel);
			Arguments.Add(TEXT("Requested"), FText::AsNumber(RequestedScale));
			Arguments.Add(TEXT("Scale"), FText::AsNumber(Scale));
			Arguments.Add(TEXT("Limit"), FText::AsNumber(MaxBakeTextureSize, &FNumberFormattingOptions::DefaultNoGrouping()));
			Arguments.Add(TEXT("Width"), FText::AsNumber(Output.Size.X * Scale, &FNumberFormattingOptions::DefaultNoGrouping()));
			Arguments.Add(TEXT("Height"), FText::AsNumber(Output.Size.Y * Scale, &FNumberFormattingOptions::DefaultNoGrouping()));
			Messages.AddWarning(FText::Format(
				LOCTEXT("OutputSupersampleCapped", "Entry '{Entry}' output '{Output}': {Requested}x supersampling would render larger than {Limit} texels, so it renders at {Width}x{Height} ({Scale}x) instead."),
				Arguments));
		}

		if (!Output.bTransient && Output.bVirtualTextureStreaming && Output.MipGenSettings == TMGS_NoMipmaps)
		{
			Messages.AddWarning(FText::Format(
				LOCTEXT("OutputVirtualTextureNoMips", "Entry '{0}' output '{1}': virtual textures need mips, so the texture will use SimpleAverage instead of NoMipmaps."),
				EntryLabel, OutputLabel));
		}

		// For each texture channel, the mapping and source channel that writes it.
		struct FChannelWriter
		{
			int32 MappingIndex = INDEX_NONE;
			int32 SourceChannel = INDEX_NONE;
		};
		FChannelWriter Writers[4];
		bool bAnyRoute = false;

		for (int32 MappingIndex = 0; MappingIndex < Output.Channels.Num(); ++MappingIndex)
		{
			const FMaterialBakeChannelMapping& Mapping = Output.Channels[MappingIndex];
			const EMaterialProperty Property = Mapping.SourceProperty.GetValue();
			const int32 NumReadableChannels = UMaterialBakeAsset::GetNumReadableChannels(Property);

			if (!IMaterialBakingModule::IsPropertySupported(Property))
			{
				Messages.AddError(FText::Format(
					LOCTEXT("MappingUnsupportedProperty", "Entry '{0}' output '{1}', mapping {2}: {3} can't be baked to a texture."),
					EntryLabel, OutputLabel, FText::AsNumber(MappingIndex), GetPropertyLabel(Property, Material)));
			}
			const EMaterialBakeTextureChannel Targets[4] = { Mapping.RTarget, Mapping.GTarget, Mapping.BTarget, Mapping.ATarget };

			for (int32 SourceChannel = 0; SourceChannel < 4; ++SourceChannel)
			{
				const int32 DestinationChannel = ToTextureChannelIndex(Targets[SourceChannel]);
				if (DestinationChannel == INDEX_NONE)
				{
					continue;
				}
				bAnyRoute = true;

				if (SourceChannel >= NumReadableChannels)
				{
					Messages.AddWarning(FText::Format(
						LOCTEXT("MappingReadsMissingChannel", "Entry '{0}' output '{1}', mapping {2}: {3} has no {4} channel, so texture channel {5} gets no material data."),
						EntryLabel, OutputLabel, FText::AsNumber(MappingIndex), GetPropertyLabel(Property, Material), GetChannelLabel(SourceChannel), GetChannelLabel(DestinationChannel)));
				}

				FChannelWriter& Writer = Writers[DestinationChannel];
				if (Writer.MappingIndex != INDEX_NONE)
				{
					const EMaterialProperty OtherProperty = Output.Channels[Writer.MappingIndex].SourceProperty.GetValue();
					Messages.AddError(FText::Format(
						LOCTEXT("ChannelCollision", "Entry '{0}' output '{1}': texture channel {2} is written by both mapping {3} ({4} {5}) and mapping {6} ({7} {8}). Merging is not supported."),
						{
							EntryLabel,
							OutputLabel,
							GetChannelLabel(DestinationChannel),
							FText::AsNumber(Writer.MappingIndex),
							GetPropertyLabel(OtherProperty, Material),
							GetChannelLabel(Writer.SourceChannel),
							FText::AsNumber(MappingIndex),
							GetPropertyLabel(Property, Material),
							GetChannelLabel(SourceChannel)
						}));
				}
				else
				{
					Writer.MappingIndex = MappingIndex;
					Writer.SourceChannel = SourceChannel;
				}
			}
		}

		if (!bAnyRoute)
		{
			Messages.AddError(FText::Format(LOCTEXT("OutputNoMappings", "Entry '{0}' output '{1}' has no channel mappings that write a texture channel."), EntryLabel, OutputLabel));
		}
	}

	/**
	 * Warn about mapped properties that won't hold the material's value when baked: properties the
	 * material doesn't use, which bake their default, and properties Substrate's export rebuilds
	 * rather than reading from the material input.
	 *
	 * Each property is reported once per entry.
	 */
	void ValidatePropertyUse(const FMaterialBakeEntry& Entry, const FText& EntryLabel, FMessageList& Messages)
	{
		const UMaterialInterface& Material = *Entry.Material;
		const FText MaterialLabel = FText::FromString(Material.GetPathName());
		const bool bSubstrate = IsSubstrateExport(Material);

		TArray<EMaterialProperty> Properties;
		for (const FMaterialBakeOutput& Output : Entry.Outputs)
		{
			for (const FMaterialBakeChannelMapping& Mapping : Output.Channels)
			{
				const bool bWritesChannel = Mapping.RTarget != EMaterialBakeTextureChannel::None
					|| Mapping.GTarget != EMaterialBakeTextureChannel::None
					|| Mapping.BTarget != EMaterialBakeTextureChannel::None
					|| Mapping.ATarget != EMaterialBakeTextureChannel::None;
				// Unsupported properties are already reported as errors by ValidateOutput.
				if (bWritesChannel && IMaterialBakingModule::IsPropertySupported(Mapping.SourceProperty.GetValue()))
				{
					Properties.AddUnique(Mapping.SourceProperty.GetValue());
				}
			}
		}

		for (const EMaterialProperty Property : Properties)
		{
			if (!IsPropertyUsedByBake(&Material, Property))
			{
				Messages.AddWarning(FText::Format(
					LOCTEXT("PropertyInactive", "Entry '{0}': material '{1}' doesn't use {2} with its blend mode and shading model, so outputs that read it get the default value."),
					EntryLabel, MaterialLabel, GetPropertyLabel(Property, &Material)));
				continue;
			}

			if (!bSubstrate)
			{
				continue;
			}

			if (Property == MP_Metallic)
			{
				Messages.AddWarning(FText::Format(
					LOCTEXT("SubstrateMetallic", "Entry '{0}': with Substrate, baked Metallic is estimated from the surface reflectance (F0), not read from the material's Metallic input, so it only matches the input for plain metals and non-metals. To bake other data, route it through Emissive Color."),
					EntryLabel));
			}
			else if (Property == MP_Opacity)
			{
				Messages.AddWarning(FText::Format(
					LOCTEXT("SubstrateOpacity", "Entry '{0}': with Substrate, baked Opacity is the surface coverage, not the material's Opacity input. Baking renders every material as opaque, so it is always 1. To bake other data, route it through Emissive Color."),
					EntryLabel));
			}
			else if ((Property == MP_Specular || Property == MP_BaseColor) && Properties.Contains(MP_Metallic))
			{
				Messages.AddWarning(FText::Format(
					LOCTEXT("SubstrateMetallicMix", "Entry '{0}' also bakes Metallic, so its Metallic is probably not 0. With Substrate, baked {1} is rebuilt from the surface reflectance, and only matches the material's input where Metallic is 0."),
					EntryLabel, GetPropertyLabel(Property, &Material)));
			}
		}
	}

	/** Check known texture inputs without compiling a new material permutation. */
	void ValidateNoVirtualTextureSources(UMaterialInterface& Material, TConstArrayView<FMaterialBakeParameterOverride> Overrides, const FText& EntryLabel, FMessageList& Messages)
	{
		const bool bNeedsResolvedProxy = Overrides.ContainsByPredicate([](const FMaterialBakeParameterOverride& Override)
		{
			return Override.Type == EMaterialBakeParameterType::StaticSwitch
				|| (Override.Type == EMaterialBakeParameterType::Texture && Override.TextureSource == EMaterialBakeTextureSource::BakeOutput);
		});
		if (bNeedsResolvedProxy)
		{
			// The current permutation and default textures do not describe this request. Baking checks
			// the final proxy's textures after compilation and resolving chained inputs, before residency.
			return;
		}

		UMaterialInstanceDynamic* Instance = nullptr;
		for (const FMaterialBakeParameterOverride& Override : Overrides)
		{
			if (Override.Type == EMaterialBakeParameterType::Texture && Override.ExternalTexture != nullptr)
			{
				if (Instance == nullptr)
				{
					Instance = CreateDynamicInstance(&Material);
				}
				Instance->SetTextureParameterValueByInfo(Override.Parameter, Override.ExternalTexture);
			}
		}

		TArray<UTexture*> Textures;
		const UMaterialInterface& EffectiveMaterial = Instance != nullptr ? *Instance : Material;
		EffectiveMaterial.GetUsedTextures(Textures);

		for (const UTexture* Texture : Textures)
		{
			if (Texture != nullptr && IsVirtualTextureSource(*Texture))
			{
				Messages.AddError(GetVirtualTextureSourceError(*Texture, EntryLabel));
			}
		}
	}

	/** Warn about overrides for parameters the material doesn't have; they would have no effect. */
	void ValidateOverridesMatchMaterial(const UMaterialInterface& Material, TConstArrayView<FMaterialBakeParameterOverride> Overrides, const FText& OwnerLabel, FMessageList& Messages)
	{
		TMap<EMaterialParameterType, TMap<FMaterialParameterInfo, FMaterialParameterMetadata>> ParametersByType;
		for (const FMaterialBakeParameterOverride& Override : Overrides)
		{
			if (Override.Parameter.Name.IsNone())
			{
				continue;
			}

			const EMaterialParameterType Type = ToMaterialParameterType(Override.Type);
			TMap<FMaterialParameterInfo, FMaterialParameterMetadata>* Parameters = ParametersByType.Find(Type);
			if (Parameters == nullptr)
			{
				Parameters = &ParametersByType.Add(Type);
				Material.GetAllParametersOfType(Type, *Parameters);
			}

			if (!Parameters->Contains(Override.Parameter))
			{
				Messages.AddWarning(FText::Format(
					LOCTEXT("OverrideParameterNotFound", "{0}: material '{1}' has no {2} parameter '{3}', so the value has no effect."),
					OwnerLabel, FText::FromString(Material.GetPathName()),
					StaticEnum<EMaterialBakeParameterType>()->GetDisplayNameTextByValue(static_cast<int64>(Override.Type)),
					GetParameterLabel(Override.Parameter)));
			}
		}
	}

	/** Check the entry's target material settings that don't depend on how the bake is run. */
	void ValidateTargetMaterial(const FMaterialBakeEntry& Entry, const FText& EntryLabel, const TMap<FName, int32>& OutputToProducer, FMessageList& Messages)
	{
		const FMaterialBakeTargetMaterial& Target = Entry.TargetMaterial;
		if (Target.Parent == nullptr)
		{
			if (!Target.Name.IsNone() || Target.ParametersToCopy.Num() > 0 || Target.ParameterValues.Num() > 0 || Target.bCopyAllNumericalParameters)
			{
				Messages.AddWarning(FText::Format(
					LOCTEXT("TargetNoParent", "Entry '{0}': the target material has settings but no parent, so no material instance is created."),
					EntryLabel));
			}
			return;
		}

		const FText TargetLabel = FText::Format(LOCTEXT("TargetLabel", "Entry '{0}' target material"), EntryLabel);

		if (Target.Name.IsNone())
		{
			Messages.AddError(FText::Format(LOCTEXT("TargetNoName", "{0} has no name."), TargetLabel));
		}

		ValidateOverrideList(Target.ParameterValues, TargetLabel, Messages);
		ValidateOutputReferences(Target.ParameterValues, TargetLabel, OutputToProducer, Messages);
		ValidateOverridesMatchMaterial(*Target.Parent, Target.ParameterValues, TargetLabel, Messages);

		const bool bSetsStaticSwitchValues = Target.ParameterValues.ContainsByPredicate([](const FMaterialBakeParameterOverride& Value)
		{
			return Value.Type == EMaterialBakeParameterType::StaticSwitch;
		});
		const bool bCopiesStaticValues = Entry.Material != nullptr && Target.ParametersToCopy.ContainsByPredicate([&Entry, &Target](const FMaterialParameterInfo& Parameter)
		{
			FMaterialParameterValue Value;
			return FindCopyableParameterValue(*Entry.Material, Parameter, Value)
				&& IsStaticMaterialParameter(Value.Type)
				&& ShouldCopyStaticValue(*Target.Parent, Parameter, Value);
		});
		if (bSetsStaticSwitchValues || bCopiesStaticValues)
		{
			const UMaterial* BaseMaterial = Target.Parent->GetMaterial();
			if (BaseMaterial == nullptr || !HasEditorOnlyGraph(*BaseMaterial))
			{
				Messages.AddError(FText::Format(
					LOCTEXT("TargetStaticSwitchMissingGraph", "{0}: static parameter values need base material '{1}' of parent '{2}' to have its editor-only graph, to compile the new shader permutation. It was cooked without its editor data."),
					TargetLabel,
					FText::FromString(BaseMaterial != nullptr ? BaseMaterial->GetPathName() : FString()),
					FText::FromString(Target.Parent->GetPathName())));
			}
			else
			{
				TArray<const UMaterialFunctionInterface*> Missing;
				CollectMaterialFunctionsMissingGraph(*Target.Parent, Missing);
				for (const UMaterialFunctionInterface* Function : Missing)
				{
					Messages.AddError(FText::Format(
						LOCTEXT("TargetFunctionMissingGraph", "{0}: static parameter values need material function '{1}', used by parent '{2}', to have its editor-only graph, to compile the new shader permutation. It was cooked without its editor data."),
						TargetLabel, FText::FromString(Function->GetPathName()), FText::FromString(Target.Parent->GetPathName())));
				}
			}
		}

		for (const FMaterialParameterInfo& Parameter : Target.ParametersToCopy)
		{
			if (Parameter.Name.IsNone())
			{
				Messages.AddError(FText::Format(LOCTEXT("TargetCopyNoName", "{0}: a parameter to copy has no name."), TargetLabel));
				continue;
			}

			// An entry without a material is already an error, and there is nothing to copy from.
			if (Entry.Material == nullptr)
			{
				continue;
			}

			FMaterialParameterValue SourceValue;
			FMaterialParameterMetadata ParentValue;
			if (!FindCopyableParameterValue(*Entry.Material, Parameter, SourceValue))
			{
				Messages.AddWarning(FText::Format(
					LOCTEXT("TargetCopyNotInSource", "{0}: source material '{1}' has no scalar, vector, texture or static parameter '{2}' to copy."),
					TargetLabel, FText::FromString(Entry.Material->GetPathName()), GetParameterLabel(Parameter)));
			}
			else if (!Target.Parent->GetParameterValue(SourceValue.Type, FMemoryImageMaterialParameterInfo(Parameter), ParentValue))
			{
				Messages.AddWarning(FText::Format(
					LOCTEXT("TargetCopyNotInParent", "{0}: parent '{1}' has no {3} parameter '{2}', so copying it has no effect."),
					TargetLabel,
					FText::FromString(Target.Parent->GetPathName()),
					GetParameterLabel(Parameter),
					StaticEnum<EMaterialParameterType>()->GetDisplayNameTextByValue(static_cast<int64>(SourceValue.Type)).ToLower()));
			}
		}
	}

	/** Visit the output names that an entry's material or target material uses as texture values. */
	template <typename FunctorType>
	void ForEachUsedBakeOutput(TConstArrayView<FMaterialBakeParameterOverride> EffectiveOverrides, const FMaterialBakeEntry& Entry, FunctorType&& Functor)
	{
		const auto VisitList = [&Functor](TConstArrayView<FMaterialBakeParameterOverride> Values)
		{
			for (const FMaterialBakeParameterOverride& Value : Values)
			{
				if (Value.Type == EMaterialBakeParameterType::Texture && Value.TextureSource == EMaterialBakeTextureSource::BakeOutput && !Value.BakeOutputName.IsNone())
				{
					Functor(Value.BakeOutputName);
				}
			}
		};

		VisitList(EffectiveOverrides);
		if (Entry.TargetMaterial.Parent != nullptr)
		{
			VisitList(Entry.TargetMaterial.ParameterValues);
		}
	}

	/**
	 * Order entries so that each producer of a chained output bakes before its consumers.
	 *
	 * Returns false, and reports the entries involved, on a cycle.
	 */
	bool SortEntries(
		TConstArrayView<FMaterialBakeEntry> Entries,
		const TArray<TArray<FMaterialBakeParameterOverride>>& EffectiveOverrides,
		const TMap<FName, int32>& OutputToProducer,
		FMessageList& Messages,
		TArray<int32>& OutOrder)
	{
		// Dependencies[Entry] = entries it must bake after.
		TArray<TArray<int32>> Dependencies;
		Dependencies.SetNum(Entries.Num());
		bool bSelfReference = false;
		for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
		{
			for (const FMaterialBakeParameterOverride& Override : EffectiveOverrides[EntryIndex])
			{
				if (Override.Type != EMaterialBakeParameterType::Texture || Override.TextureSource != EMaterialBakeTextureSource::BakeOutput)
				{
					continue;
				}

				const int32* Producer = OutputToProducer.Find(Override.BakeOutputName);
				if (Producer == nullptr)
				{
					// Reported by ValidateOutputReferences.
					continue;
				}

				if (*Producer == EntryIndex)
				{
					Messages.AddError(FText::Format(
						LOCTEXT("EntryConsumesOwnOutput", "Entry '{0}' uses its own output '{1}' as a texture parameter. An entry can only use outputs of other entries."),
						GetEntryLabel(Entries[EntryIndex], EntryIndex), FText::FromName(Override.BakeOutputName)));
					bSelfReference = true;
					continue;
				}

				Dependencies[EntryIndex].AddUnique(*Producer);
			}
		}

		if (bSelfReference)
		{
			return false;
		}

		// Iterative DFS post-order with cycle detection. State: 0=unvisited, 1=in progress, 2=done.
		TArray<uint8> State;
		State.SetNumZeroed(Entries.Num());
		OutOrder.Reset();

		// (entry, next dependency index)
		TArray<TPair<int32, int32>> Stack;
		for (int32 Root = 0; Root < Entries.Num(); ++Root)
		{
			if (State[Root] != 0)
			{
				continue;
			}

			Stack.Push({ Root, 0 });
			while (Stack.Num() > 0)
			{
				TPair<int32, int32>& Top = Stack.Last();
				const int32 Node = Top.Key;
				State[Node] = 1;

				if (Top.Value < Dependencies[Node].Num())
				{
					const int32 Dependency = Dependencies[Node][Top.Value];
					++Top.Value;

					if (State[Dependency] == 1)
					{
						// The cycle is the part of the stack from Dependency up to Node.
						TArray<FString> CycleNames;
						bool bInCycle = false;
						for (const TPair<int32, int32>& Frame : Stack)
						{
							bInCycle |= Frame.Key == Dependency;
							if (bInCycle)
							{
								CycleNames.Add(GetEntryLabel(Entries[Frame.Key], Frame.Key).ToString());
							}
						}
						CycleNames.Add(GetEntryLabel(Entries[Dependency], Dependency).ToString());

						Messages.AddError(FText::Format(
							LOCTEXT("ChainCycle", "Cyclic bake dependency between entries: {0}."),
							FText::FromString(FString::Join(CycleNames, TEXT(" -> ")))));
						OutOrder.Reset();
						return false;
					}
					if (State[Dependency] == 0)
					{
						Stack.Push({ Dependency, 0 });
					}
				}
				else
				{
					State[Node] = 2;
					OutOrder.Add(Node);
					Stack.Pop();
				}
			}
		}

		return true;
	}

	/** An asset a bake creates or updates under OutputPath. */
	struct FSavedAsset
	{
		FName Name;
		const UClass* Class = nullptr;

		/** For a target material: its parent, which can't be the asset it replaces. */
		const UMaterialInterface* Parent = nullptr;
	};

	TArray<FSavedAsset> GatherSavedAssets(TConstArrayView<FMaterialBakeEntry> Entries)
	{
		TArray<FSavedAsset> SavedAssets;
		for (const FMaterialBakeEntry& Entry : Entries)
		{
			for (const FMaterialBakeOutput& Output : Entry.Outputs)
			{
				if (!Output.bTransient && !Output.Name.IsNone())
				{
					SavedAssets.Add({ Output.Name, UTexture2D::StaticClass(), nullptr });
				}
			}

			const FMaterialBakeTargetMaterial& Target = Entry.TargetMaterial;
			if (Target.Parent != nullptr && !Target.Name.IsNone())
			{
				SavedAssets.Add({ Target.Name, UMaterialInstanceConstant::StaticClass(), Target.Parent });
			}
		}
		return SavedAssets;
	}

	/** A target material asset must not reference a transient output, which cannot be saved with it. */
	void ValidateSavedTargetsUseSavedOutputs(TConstArrayView<FMaterialBakeEntry> Entries, FMessageList& Messages)
	{
		TSet<FName> TransientOutputs;
		for (const FMaterialBakeEntry& Entry : Entries)
		{
			for (const FMaterialBakeOutput& Output : Entry.Outputs)
			{
				if (Output.bTransient)
				{
					TransientOutputs.Add(Output.Name);
				}
			}
		}

		for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
		{
			const FMaterialBakeEntry& Entry = Entries[EntryIndex];
			if (Entry.TargetMaterial.Parent == nullptr)
			{
				continue;
			}

			for (const FMaterialBakeParameterOverride& Value : Entry.TargetMaterial.ParameterValues)
			{
				if (Value.Type == EMaterialBakeParameterType::Texture
					&& Value.TextureSource == EMaterialBakeTextureSource::BakeOutput
					&& TransientOutputs.Contains(Value.BakeOutputName))
				{
					Messages.AddError(FText::Format(
						LOCTEXT("TargetUsesTransientOutput", "Entry '{0}' target material: texture parameter '{1}' uses transient output '{2}', which isn't saved, so the saved material instance can't reference it. Make the output non-transient, or bake in memory."),
						GetEntryLabel(Entry, EntryIndex), GetParameterLabel(Value.Parameter), FText::FromName(Value.BakeOutputName)));
				}
			}
		}
	}

	/**
	 * Check that output assets can be created or updated under OutputPath.
	 *
	 * Does not save packages.
	 */
	void ValidateOutputPath(const FString& OutputPath, TConstArrayView<FMaterialBakeEntry> Entries, FMessageList& Messages)
	{
		const FText OutputPathText = FText::FromString(OutputPath);

		FText Reason;
		if (!FPackageName::IsValidLongPackageName(OutputPath, /*bIncludeReadOnlyRoots*/ false, &Reason))
		{
			Messages.AddError(FText::Format(LOCTEXT("OutputPathInvalid", "OutputPath '{0}' isn't a writable content path: {1}"), OutputPathText, Reason));
			return;
		}

		// A mount whose content root has no folder on disk is packaged (pak/IoStore) content, as in a
		// cooked editor, and can't take new assets. Whether individual files can be written, such as
		// under source control, is left to the save.
		const FString MountPoint = FPackageName::GetPackageMountPoint(OutputPath, /*InWithoutSlashes*/ false).ToString();
		FString MountFolder;
		if (MountPoint.IsEmpty() || !FPackageName::TryConvertLongPackageNameToFilename(MountPoint, MountFolder))
		{
			Messages.AddError(FText::Format(LOCTEXT("OutputPathNotMounted", "OutputPath '{0}' isn't under a mounted content root."), OutputPathText));
			return;
		}

		MountFolder = FPaths::ConvertRelativePathToFull(MountFolder);
		if (!IFileManager::Get().DirectoryExists(*MountFolder))
		{
			Messages.AddError(FText::Format(
				LOCTEXT("OutputPathNotOnDisk", "OutputPath '{0}' is under content root '{1}', which has no folder on disk ('{2}'), so output textures can't be saved there. It's probably packaged content; choose a path in a project or plugin you can edit."),
				OutputPathText, FText::FromString(MountPoint), FText::FromString(MountFolder)));
			return;
		}

		// Existing assets are updated in place, which needs an editable asset of the same class.
		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
		for (const FSavedAsset& SavedAsset : GatherSavedAssets(Entries))
		{
			const FName PackageName(*(OutputPath / SavedAsset.Name.ToString()));
			const FText ClassName = SavedAsset.Class->GetDisplayNameText();

			if (SavedAsset.Parent != nullptr && SavedAsset.Parent->GetPackage()->GetFName() == PackageName)
			{
				Messages.AddError(FText::Format(
					LOCTEXT("OutputPathTargetIsParent", "Target material '{0}' can't be saved: its parent is the asset it would replace, '{1}'."),
					FText::FromName(SavedAsset.Name), FText::FromName(PackageName)));
			}

			TArray<FAssetData> Assets;
			AssetRegistry.GetAssetsByPackageName(PackageName, Assets, /*bIncludeOnlyOnDiskAssets*/ true);
			for (const FAssetData& AssetData : Assets)
			{
				if (AssetData.AssetName != SavedAsset.Name)
				{
					continue;
				}

				if (AssetData.AssetClassPath != SavedAsset.Class->GetClassPathName())
				{
					Messages.AddError(FText::Format(
						LOCTEXT("OutputPathWrongClass", "'{0}' can't be saved: '{1}' already exists and is a {2}, not a {3}."),
						FText::FromName(SavedAsset.Name), FText::FromName(PackageName), FText::FromString(AssetData.AssetClassPath.ToString()), ClassName));
				}
				else if ((AssetData.PackageFlags & PKG_Cooked) != 0)
				{
					Messages.AddError(FText::Format(
						LOCTEXT("OutputPathCooked", "'{0}' can't be saved: the existing {2} '{1}' is cooked, so it can't be updated."),
						FText::FromName(SavedAsset.Name), FText::FromName(PackageName), ClassName));
				}
			}
		}
	}
}

bool FindCopyableParameterValue(const UMaterialInterface& Material, const FMaterialParameterInfo& Parameter, FMaterialParameterValue& OutValue)
{
	for (const EMaterialParameterType Type : CopyableParameterTypes)
	{
		FMaterialParameterMetadata Metadata;
		if (Material.GetParameterValue(Type, FMemoryImageMaterialParameterInfo(Parameter), Metadata))
		{
			OutValue = Metadata.Value;
			return true;
		}
	}
	return false;
}

bool ShouldCopyStaticValue(const UMaterialInterface& Parent, const FMaterialParameterInfo& Parameter, const FMaterialParameterValue& Value)
{
	FMaterialParameterMetadata ParentValue;
	return Parent.GetParameterValue(Value.Type, FMemoryImageMaterialParameterInfo(Parameter), ParentValue)
		&& ParentValue.Value != Value;
}

int32 GetRequestedSupersampleScale(EMaterialBakeRenderSize Mode)
{
	switch (Mode)
	{
	case EMaterialBakeRenderSize::Supersample2x:
		return 2;
	case EMaterialBakeRenderSize::Supersample4x:
		return 4;
	default:
		return 1;
	}
}

int32 GetSupersampleScale(const FMaterialBakeOutput& Output)
{
	const int32 RequestedScale = GetRequestedSupersampleScale(Output.RenderSizeMode);
	const int32 LargestAxis = FMath::Max(Output.Size.X, Output.Size.Y);
	if (LargestAxis <= 0)
	{
		return 1;
	}
	return FMath::Clamp(IMaterialBakingModule::GetMaxBakeTextureSize() / LargestAxis, 1, RequestedScale);
}

FIntPoint GetRenderSize(const FMaterialBakeOutput& Output)
{
	if (Output.RenderSizeMode == EMaterialBakeRenderSize::Custom)
	{
		return Output.RenderSize;
	}
	return Output.Size * GetSupersampleScale(Output);
}

bool IsPropertyUsedByBake(TNotNull<const UMaterialInterface*> Material, EMaterialProperty Property)
{
	// A material shown as Substrate reports its legacy inputs (Base Color, Normal, Emissive...) unused, since its
	// Front Material replaces them. The Substrate export rebuilds those properties from the Front Material instead.
	const bool bShownAsSubstrate = Substrate::IsSubstrateEnabled()
		&& (!Substrate::IsHiddenMaterialAssetConversionEnabled() || HasSubstrateRoot(Material));
	if (bShownAsSubstrate && !IsSubstrateRootProperty(Property))
	{
		return true;
	}
	return Material->IsPropertyActive(Property);
}

bool IsVirtualTextureSource(const UTexture& Texture)
{
	return Texture.VirtualTextureStreaming || Texture.IsCurrentlyVirtualTextured();
}

FText GetVirtualTextureSourceError(const UTexture& Texture, const FText& EntryLabel)
{
	return FText::Format(
		LOCTEXT("VirtualTextureSource", "Entry '{0}': the material samples virtual texture '{1}'. Baking can't make sure a virtual texture is fully resident, so it could bake from a blurry, lower resolution version. Use a non-virtual texture."),
		EntryLabel, FText::FromString(Texture.GetPathName()));
}

int32 ToTextureChannelIndex(EMaterialBakeTextureChannel Channel)
{
	switch (Channel)
	{
		case EMaterialBakeTextureChannel::R:
			return 0;
		case EMaterialBakeTextureChannel::G:
			return 1;
		case EMaterialBakeTextureChannel::B:
			return 2;
		case EMaterialBakeTextureChannel::A:
			return 3;
		default:
			return INDEX_NONE;
	}
}

bool FValidationResult::HasErrors() const
{
	return Messages.ContainsByPredicate([](const FValidationMessage& Message)
	{
		return Message.bIsError;
	});
}

TArray<FMaterialBakeParameterOverride> GetEffectiveOverrides(TConstArrayView<FMaterialBakeParameterOverride> SharedOverrides, const FMaterialBakeEntry& Entry)
{
	TArray<FMaterialBakeParameterOverride> Overrides(SharedOverrides);
	for (const FMaterialBakeParameterOverride& EntryOverride : Entry.ParameterOverrides)
	{
		FMaterialBakeParameterOverride* Existing = Overrides.FindByPredicate([&EntryOverride](const FMaterialBakeParameterOverride& Override)
		{
			return Override.Parameter == EntryOverride.Parameter;
		});

		if (Existing != nullptr)
		{
			*Existing = EntryOverride;
		}
		else
		{
			Overrides.Add(EntryOverride);
		}
	}
	return Overrides;
}

UMaterialInstanceDynamic* CreateDynamicInstance(TNotNull<UMaterialInterface*> Material)
{
	UMaterialInstanceDynamic* SourceInstance = Cast<UMaterialInstanceDynamic>(Material);
	if (SourceInstance == nullptr)
	{
		return UMaterialInstanceDynamic::Create(Material, GetTransientPackage());
	}

	UMaterialInstanceDynamic* Instance = UMaterialInstanceDynamic::Create(SourceInstance->Parent, GetTransientPackage());
	Instance->CopyParameterOverrides(SourceInstance);
	return Instance;
}

FValidationResult SelectBakeEntries(TConstArrayView<FMaterialBakeEntry> Entries, TConstArrayView<FMaterialBakeParameterOverride> SharedOverrides, TConstArrayView<FName> EntryNames, TArray<int32>& OutEntryIndices)
{
	FValidationResult Result;
	FMessageList Messages(Result.Messages);
	OutEntryIndices.Reset();

	TMultiMap<FName, int32> OutputToProducers;
	for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
	{
		for (const FMaterialBakeOutput& Output : Entries[EntryIndex].Outputs)
		{
			OutputToProducers.Add(Output.Name, EntryIndex);
		}
	}

	TArray<int32> Pending;
	if (EntryNames.IsEmpty())
	{
		for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
		{
			Pending.Add(EntryIndex);
		}
	}
	else
	{
		for (const FName EntryName : EntryNames)
		{
			const int32 PendingBefore = Pending.Num();
			for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
			{
				if (Entries[EntryIndex].Name == EntryName)
				{
					Pending.Add(EntryIndex);
				}
			}
			if (Pending.Num() == PendingBefore)
			{
				Messages.AddError(FText::Format(LOCTEXT("SelectedEntryUnknown", "Entry '{0}' was selected for baking, but isn't in the bake asset."), FText::FromName(EntryName)));
			}
		}
	}

	TSet<int32> Selected;
	while (!Pending.IsEmpty())
	{
		const int32 EntryIndex = Pending.Pop();
		bool bAlreadySelected = false;
		Selected.Add(EntryIndex, &bAlreadySelected);
		if (bAlreadySelected)
		{
			continue;
		}

		const FMaterialBakeEntry& Entry = Entries[EntryIndex];
		ForEachUsedBakeOutput(GetEffectiveOverrides(SharedOverrides, Entry), Entry, [&OutputToProducers, &Pending](FName OutputName)
		{
			OutputToProducers.MultiFind(OutputName, Pending);
		});
	}

	TSet<FName> SelectedNames;
	TSet<FName> SelectedOutputs;
	for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
	{
		if (!Selected.Contains(EntryIndex))
		{
			continue;
		}

		const FMaterialBakeEntry& Entry = Entries[EntryIndex];
		bool bDuplicateName = false;
		SelectedNames.Add(Entry.Name, &bDuplicateName);
		if (bDuplicateName)
		{
			Messages.AddError(FText::Format(LOCTEXT("EntryDuplicateName", "More than one entry is named '{0}'. Entry names must be unique."), GetEntryLabel(Entry, EntryIndex)));
		}
		for (const FMaterialBakeOutput& Output : Entry.Outputs)
		{
			bool bDuplicateOutput = false;
			SelectedOutputs.Add(Output.Name, &bDuplicateOutput);
			if (bDuplicateOutput)
			{
				Messages.AddError(FText::Format(LOCTEXT("SelectedOutputAmbiguous", "Bake output '{0}' has more than one producer in the selected entries. Output names must be unique."), FText::FromName(Output.Name)));
			}
		}
		OutEntryIndices.Add(EntryIndex);
	}
	return Result;
}

FValidationResult ValidateEntries(TConstArrayView<FMaterialBakeEntry> Entries, TConstArrayView<FMaterialBakeParameterOverride> SharedOverrides)
{
	FValidationResult Result;
	FMessageList Messages(Result.Messages);

	// Output names identify chained inputs and the created textures, so they must be unique across all entries.
	TMap<FName, int32> OutputToProducer;
	TSet<FName> EntryNames;
	for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
	{
		const FMaterialBakeEntry& Entry = Entries[EntryIndex];
		const FText EntryLabel = GetEntryLabel(Entry, EntryIndex);

		if (Entry.Name.IsNone())
		{
			Messages.AddError(FText::Format(LOCTEXT("EntryNoName", "Entry {0} has no name. Every entry needs a unique name."), EntryLabel));
		}
		else
		{
			bool bAlreadyUsed = false;
			EntryNames.Add(Entry.Name, &bAlreadyUsed);
			if (bAlreadyUsed)
			{
				Messages.AddError(FText::Format(LOCTEXT("EntryDuplicateName", "More than one entry is named '{0}'. Entry names must be unique."), EntryLabel));
			}
		}

		for (const FMaterialBakeOutput& Output : Entry.Outputs)
		{
			if (Output.Name.IsNone())
			{
				Messages.AddError(FText::Format(LOCTEXT("OutputNoName", "Entry '{0}' has an output with no name."), EntryLabel));
				continue;
			}

			if (const int32* OtherProducer = OutputToProducer.Find(Output.Name))
			{
				Messages.AddError(FText::Format(LOCTEXT("OutputDuplicateName", "Output name '{0}' is used by both entry '{1}' and entry '{2}'. Output names must be unique."),
					FText::FromName(Output.Name), GetEntryLabel(Entries[*OtherProducer], *OtherProducer), EntryLabel));
			}
			else
			{
				OutputToProducer.Add(Output.Name, EntryIndex);
			}
		}
	}

	// A target material is saved next to the output textures, so its name must not clash with any of them.
	TMap<FName, int32> TargetToEntry;
	for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
	{
		const FMaterialBakeTargetMaterial& Target = Entries[EntryIndex].TargetMaterial;
		if (Target.Parent == nullptr || Target.Name.IsNone())
		{
			continue;
		}

		const FText EntryLabel = GetEntryLabel(Entries[EntryIndex], EntryIndex);
		if (const int32* Producer = OutputToProducer.Find(Target.Name))
		{
			Messages.AddError(FText::Format(LOCTEXT("TargetNameIsOutput", "Entry '{0}' target material is named '{1}', which is also an output of entry '{2}'. Names must be unique across outputs and target materials."),
				EntryLabel, FText::FromName(Target.Name), GetEntryLabel(Entries[*Producer], *Producer)));
		}
		else if (const int32* OtherEntry = TargetToEntry.Find(Target.Name))
		{
			Messages.AddError(FText::Format(LOCTEXT("TargetDuplicateName", "Target material name '{0}' is used by both entry '{1}' and entry '{2}'. Names must be unique across outputs and target materials."),
				FText::FromName(Target.Name), GetEntryLabel(Entries[*OtherEntry], *OtherEntry), EntryLabel));
		}
		else
		{
			TargetToEntry.Add(Target.Name, EntryIndex);
		}
	}

	ValidateOverrideList(SharedOverrides, LOCTEXT("SharedOverridesLabel", "Shared parameter overrides"), Messages);

	TArray<TArray<FMaterialBakeParameterOverride>> EffectiveOverrides;
	EffectiveOverrides.Reserve(Entries.Num());

	for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
	{
		const FMaterialBakeEntry& Entry = Entries[EntryIndex];
		const FText EntryLabel = GetEntryLabel(Entry, EntryIndex);

		ValidateOverrideList(Entry.ParameterOverrides, FText::Format(LOCTEXT("EntryOverridesLabel", "Entry '{0}'"), EntryLabel), Messages);
		const TArray<FMaterialBakeParameterOverride>& Overrides = EffectiveOverrides.Add_GetRef(GetEffectiveOverrides(SharedOverrides, Entry));
		ValidateOutputReferences(Overrides, FText::Format(LOCTEXT("EntryOverridesLabel", "Entry '{0}'"), EntryLabel), OutputToProducer, Messages);

		if (Entry.Material == nullptr)
		{
			Messages.AddError(FText::Format(LOCTEXT("EntryNoMaterial", "Entry '{0}' has no material."), EntryLabel));
		}
		else
		{
			const bool bHasStaticSwitchOverrides = Overrides.ContainsByPredicate([](const FMaterialBakeParameterOverride& Override)
			{
				return Override.Type == EMaterialBakeParameterType::StaticSwitch;
			});
			ValidateMaterialGraphs(Entry, EntryLabel, bHasStaticSwitchOverrides, Messages);
			ValidateNoVirtualTextureSources(*Entry.Material, Overrides, EntryLabel, Messages);
			ValidatePropertyUse(Entry, EntryLabel, Messages);
			ValidateOverridesMatchMaterial(*Entry.Material, Overrides, FText::Format(LOCTEXT("EntryOverridesLabel", "Entry '{0}'"), EntryLabel), Messages);
		}

		ValidateTargetMaterial(Entry, EntryLabel, OutputToProducer, Messages);

		if (Entry.Outputs.Num() == 0)
		{
			Messages.AddWarning(FText::Format(LOCTEXT("EntryNoOutputs", "Entry '{0}' has no outputs."), EntryLabel));
		}

		for (const FMaterialBakeOutput& Output : Entry.Outputs)
		{
			ValidateOutput(Output, Entry.Material, EntryLabel, Messages);
		}
	}

	TArray<int32> Order;
	const bool bSorted = SortEntries(Entries, EffectiveOverrides, OutputToProducer, Messages, Order);
	if (bSorted && !Result.HasErrors())
	{
		Result.BakeOrder = MoveTemp(Order);
	}
	return Result;
}

FValidationResult ValidateBake(TConstArrayView<FMaterialBakeEntry> Entries, TConstArrayView<FMaterialBakeParameterOverride> SharedOverrides, const FString& OutputPath, bool bWillWriteAssets)
{
	FValidationResult Result = ValidateEntries(Entries, SharedOverrides);
	if (!bWillWriteAssets)
	{
		return Result;
	}

	FMessageList Messages(Result.Messages);
	ValidateSavedTargetsUseSavedOutputs(Entries, Messages);
	if (GatherSavedAssets(Entries).Num() > 0)
	{
		ValidateOutputPath(OutputPath, Entries, Messages);
	}

	if (Result.HasErrors())
	{
		Result.BakeOrder.Reset();
	}
	return Result;
}

FValidationResult ValidateBakeAsset(const UMaterialBakeAsset& Asset, bool bWillWriteAssets)
{
	FMaterialBakeOptions Options;
	Options.Destination = bWillWriteAssets ? EMaterialBakeDestination::WriteAssets : EMaterialBakeDestination::InMemory;
	TArray<FMaterialBakeEntry> Entries;
	return PrepareBake(Asset, Options, Entries);
}

FValidationResult PrepareBake(const UMaterialBakeAsset& Asset, const FMaterialBakeOptions& Options, TArray<FMaterialBakeEntry>& OutEntries)
{
	FValidationResult OptionsResult;
	FMessageList OptionsMessages(OptionsResult.Messages);

	TArray<FMaterialBakeEntry> AllEntries = Asset.Entries;
	for (const TPair<FName, TObjectPtr<UMaterialInterface>>& Override : Options.MaterialOverrides)
	{
		bool bFound = false;
		for (FMaterialBakeEntry& Entry : AllEntries)
		{
			if (Entry.Name == Override.Key)
			{
				Entry.Material = Override.Value;
				bFound = true;
			}
		}

		if (!bFound)
		{
			OptionsMessages.AddError(FText::Format(LOCTEXT("MaterialOverrideUnknownEntry", "A material override is set for entry '{0}', which isn't in the bake asset."), FText::FromName(Override.Key)));
		}
	}

	TArray<int32> SelectedIndices;
	FValidationResult Selection = SelectBakeEntries(AllEntries, Asset.ParameterOverrides, Options.EntryNames, SelectedIndices);
	OptionsResult.Messages.Append(MoveTemp(Selection.Messages));
	OutEntries.Reset();
	if (OptionsResult.HasErrors())
	{
		return OptionsResult;
	}
	for (const int32 EntryIndex : SelectedIndices)
	{
		OutEntries.Add(MoveTemp(AllEntries[EntryIndex]));
	}

	FValidationResult Result = ValidateBake(OutEntries, Asset.ParameterOverrides, GetOutputPath(Asset), Options.Destination == EMaterialBakeDestination::WriteAssets);
	for (FMaterialBakeEntry& Entry : OutEntries)
	{
		Entry.ParameterOverrides = GetEffectiveOverrides(Asset.ParameterOverrides, Entry);
	}
	return Result;
}

FString GetOutputPath(const UMaterialBakeAsset& Asset)
{
	return Asset.OutputPath.Path.IsEmpty() ? TEXT("/Game") : Asset.OutputPath.Path;
}

bool HasEditorOnlyGraph(const UMaterial& Material)
{
	return Material.GetEditorOnlyData() != nullptr && !IsMissingGraphSimulated(Material);
}

bool HasEditorOnlyGraph(const UMaterialFunctionInterface& Function)
{
	// UMaterialFunction::GetEditorOnlyData asserts when the data is missing, so query the base class.
	return Function.UMaterialFunctionInterface::GetEditorOnlyData() != nullptr && !IsMissingGraphSimulated(Function);
}

#if WITH_DEV_AUTOMATION_TESTS
FScopedSimulateMissingGraph::FScopedSimulateMissingGraph(TConstArrayView<const UObject*> Objects)
{
	check(IsInGameThread());
	check(SimulatedMissingGraphs.IsEmpty());
	SimulatedMissingGraphs.Append(Objects);
}

FScopedSimulateMissingGraph::~FScopedSimulateMissingGraph()
{
	SimulatedMissingGraphs.Reset();
}

FScopedSimulateSubstrate::FScopedSimulateSubstrate(bool bEnabled)
{
	check(IsInGameThread());
	check(!SimulatedSubstrate.IsSet());
	SimulatedSubstrate = bEnabled;
}

FScopedSimulateSubstrate::~FScopedSimulateSubstrate()
{
	SimulatedSubstrate.Reset();
}
#endif
}

#undef LOCTEXT_NAMESPACE
