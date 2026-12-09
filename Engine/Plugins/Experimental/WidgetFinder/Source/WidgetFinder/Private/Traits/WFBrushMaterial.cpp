// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Traits/WFBrushMaterial.h"
#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameters.h"
#include "Math/NumericLimits.h"
#include "Misc/StringBuilder.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/Casts.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTemplate.h"
#include "Traits/WFWidgetWatcher.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "WFCoreRecord.h"
#include "Widgets/SWidget.h"

namespace UE::WidgetFinder::Private
{
	namespace BrushMaterial
	{
		/**
		 * Watches the texture overrides of the dynamic material instances a widget's brushes draw with.
		 * Only the instances' own override arrays are read, which keeps a flush cheap:
		 * a texture changed on a parent material asset is seen when the widget is next extracted.
		 * So is a brush pointed at another material in place, without telling its widget, as its brushname already is.
		 */
		class FWatcher final : public IWidgetWatcher
		{
		public:
			/** Called by the brush extractor for each dynamic instance it reads. Ignored outside an extraction. */
			void Watch(const UMaterialInstance& Instance)
			{
				if (bExtracting)
				{
					Reported.AddUnique(&Instance);
				}
			}

			//~ Begin IWidgetWatcher
			virtual void BeginExtraction(const SWidget& Widget) override
			{
				bExtracting = true;
				Reported.Reset();
			}

			virtual void EndExtraction(const SWidget& Widget) override
			{
				bExtracting = false;
				if (Reported.IsEmpty())
				{
					Watched.Remove(&Widget);
					return;
				}

				// Hashed in the flush that read the instances, so it is the hash of the stored row.
				const uint32 Hash = HashOverrides(Reported);
				Watched.Add(&Widget, FWatchedWidget{ Widget.AsWeak(), MoveTemp(Reported), Hash });
				Reported.Reset();
			}

			virtual void FindChanged(TFunctionRef<void(const SWidget&)> OnChanged) override
			{
				for (auto It = Watched.CreateIterator(); It; ++It)
				{
					const TSharedPtr<const SWidget> Pinned = It->Value.Widget.Pin();
					if (!Pinned.IsValid())
					{
						It.RemoveCurrent();
					}
					else if (HashOverrides(It->Value.Instances) != It->Value.Hash)
					{
						OnChanged(*Pinned);
					}
				}
			}

			virtual void Forget(const SWidget& Widget) override
			{
				Watched.Remove(&Widget);
			}

			virtual void Reset() override
			{
				Watched.Reset();
			}
			//~ End IWidgetWatcher

		private:
			using FInstances = TArray<TWeakObjectPtr<const UMaterialInstance>>;

			struct FWatchedWidget
			{
				/** Liveness witness: the map's raw-pointer keys dangle, and the allocator reuses addresses. */
				TWeakPtr<const SWidget> Widget;
				FInstances Instances;
				/** Of the instances' texture overrides when the widget was extracted. */
				uint32 Hash = 0;
			};

			static uint32 HashOverrides(const FInstances& Instances)
			{
				uint32 Hash = 0;
				for (const TWeakObjectPtr<const UMaterialInstance>& WeakInstance : Instances)
				{
					const UMaterialInstance* Instance = WeakInstance.Get();
					if (Instance == nullptr)
					{
						// Gone counts as a change, so the widget is extracted again without it.
						Hash = HashCombineFast(Hash, MAX_uint32);
						continue;
					}
					// The count first, so an override moving from one instance to the next is not the same sequence.
					// The whole parameter info, a layered material having one parameter of a name per layer.
					Hash = HashCombineFast(Hash, GetTypeHash(Instance->TextureParameterValues.Num()));
					for (const FTextureParameterValue& Override : Instance->TextureParameterValues)
					{
						Hash = HashCombineFast(Hash, HashCombineFast(GetTypeHash(Override.ParameterInfo), GetTypeHash(Override.ParameterValue)));
					}
				}
				return Hash;
			}

			/** The widgets a dynamic instance draws, few among those stored, and the only ones a flush reads. */
			TMap<const SWidget*, FWatchedWidget> Watched;

			/** What the extractors reported for the widget being extracted. */
			FInstances Reported;
			bool bExtracting = false;
		};

		static FWatcher& GetWatcher()
		{
			static FWatcher Instance;
			return Instance;
		}

		/** The texture the parent draws a parameter with, for an instance whose own override of it is null and so changes nothing. */
		static const UTexture* FindInheritedTexture(const UMaterialInterface& Material, const FMaterialParameterInfo& Info)
		{
			UTexture* Texture = nullptr;
			const UMaterialInstance* Instance = Cast<UMaterialInstance>(&Material);
			if (Instance != nullptr && Instance->Parent != nullptr)
			{
				Instance->Parent->GetTextureParameterValue(FHashedMaterialParameterInfo(Info), Texture);
			}
			return Texture;
		}

		/**
		 * A material layer's or blend's parameter is qualified by where it sits, a global one keeps its bare name.
		 * A global parameter that is itself named Layer0.Icon would read as layer 0's Icon: both are then listed, under one key.
		 */
		static FString ParameterKey(const FMaterialParameterInfo& Info)
		{
			switch (Info.Association)
			{
			case EMaterialParameterAssociation::LayerParameter:
				return FString::Printf(TEXT("Layer%d.%s"), Info.Index, *Info.Name.ToString());
			case EMaterialParameterAssociation::BlendParameter:
				return FString::Printf(TEXT("Blend%d.%s"), Info.Index, *Info.Name.ToString());
			default:
				return Info.Name.ToString();
			}
		}
	}

	void EmitBrushMaterialMeta(const UMaterialInterface& Material, FTraitOutput& Out, int32 Layer)
	{
		using namespace BrushMaterial;

		TRACE_CPUPROFILER_EVENT_SCOPE(WidgetFinder::EmitBrushMaterialMeta);

		// Up the instance chain: dynamic instances are watched for texture changes, and the first level saved in a package is the asset.
		// Bounded, in case a chain is ever cyclic.
		constexpr int32 MaxChainDepth = 16;
		const UMaterialInterface* Level = &Material;
		for (int32 Depth = 0; Level != nullptr && Depth < MaxChainDepth; ++Depth)
		{
			const UMaterialInstance* Instance = Cast<UMaterialInstance>(Level);
			if (const UMaterialInstanceDynamic* Dynamic = Cast<UMaterialInstanceDynamic>(Level))
			{
				GetWatcher().Watch(*Dynamic);
			}
			else if (Level->GetOutermost() != GetTransientPackage())
			{
				Out.Emplace(Meta::LayerKey(Meta::BrushMatAssetName, Layer), Level->GetName());
				Out.Emplace(Meta::LayerKey(Meta::BrushMatAssetPath, Layer), Level->GetPathName());
				break;
			}
			Level = Instance != nullptr ? Instance->Parent.Get() : nullptr;
		}

		// Every texture parameter the material declares, with the value it holds here:
		// the engine resolves instance overrides down to the base material's defaults.
		// The defaults are hard references of the material, in memory with it, so reading them loads nothing.
		TMap<FMaterialParameterInfo, FMaterialParameterMetadata> Parameters;
		Material.GetAllParametersOfType(EMaterialParameterType::Texture, Parameters);

		// Of those, only the ones the compiled material samples are drawn:
		// a parameter in a branch a static switch turned off, or wired to nothing, is declared but compiled out.
		// The list is empty while the shader compiles and without a renderer. Every parameter is then kept,
		// a longer list being the safer answer, and the widget's next extraction narrows it.
		TArray<UTexture*> SampledTextures;
		Material.GetUsedTextures(SampledTextures);

		using FKeyedTexture = TPair<FString, const UTexture*>;
		TArray<FKeyedTexture, TInlineAllocator<8>> Textures;
		for (const TPair<FMaterialParameterInfo, FMaterialParameterMetadata>& Parameter : Parameters)
		{
			const UTexture* Texture = Parameter.Value.Value.Texture;
			if (Texture == nullptr)
			{
				Texture = FindInheritedTexture(Material, Parameter.Key);
			}
			if (Texture != nullptr && (SampledTextures.IsEmpty() || SampledTextures.Contains(Texture)))
			{
				Textures.Emplace(ParameterKey(Parameter.Key), Texture);
			}
		}
		if (Textures.IsEmpty())
		{
			return;
		}

		// Sorted, so the stored value does not follow the map's order.
		Textures.Sort([](const FKeyedTexture& A, const FKeyedTexture& B) { return A.Key < B.Key; });

		// Both halves escaped: a parameter's name is free text and may hold the characters the elements are split at.
		TStringBuilder<256> Names;
		TStringBuilder<512> Paths;
		TStringBuilder<FName::StringBufferSize> TextureName;
		TStringBuilder<256> TexturePath;
		for (const FKeyedTexture& Texture : Textures)
		{
			if (Names.Len() > 0)
			{
				Names << Meta::MultiValueSeparator;
				Paths << Meta::MultiValueSeparator;
			}

			TextureName.Reset();
			Texture.Value->GetFName().AppendString(TextureName);
			Meta::AppendKeyValueHalf(Names, Texture.Key);
			Names << Meta::KeyValueSeparator;
			Meta::AppendKeyValueHalf(Names, TextureName);

			TexturePath.Reset();
			Texture.Value->GetPathName(nullptr, TexturePath);
			Meta::AppendKeyValueHalf(Paths, Texture.Key);
			Paths << Meta::KeyValueSeparator;
			Meta::AppendKeyValueHalf(Paths, TexturePath);
		}
		Out.Emplace(Meta::LayerKey(Meta::BrushMatTexName, Layer), FString(Names));
		Out.Emplace(Meta::LayerKey(Meta::BrushMatTexPath, Layer), FString(Paths));
	}

	IWidgetWatcher& GetBrushMaterialWatcher()
	{
		return BrushMaterial::GetWatcher();
	}
}
