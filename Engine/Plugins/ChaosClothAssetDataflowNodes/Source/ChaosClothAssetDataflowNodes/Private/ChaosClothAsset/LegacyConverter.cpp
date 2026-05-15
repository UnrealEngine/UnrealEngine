// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/LegacyConverter.h"

#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosClothAsset/ClothGeometryTools.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "ChaosClothAsset/ImportedValue.h"
#include "ChaosClothAsset/ReferenceBoneNode.h"
#include "ChaosClothAsset/SelectionNode.h"
#include "ChaosClothAsset/SetPhysicsAssetNode.h"
#include "ChaosClothAsset/SimulationAerodynamicsConfigNode.h"
#include "ChaosClothAsset/SimulationAnimDriveConfigNode.h"
#include "ChaosClothAsset/SimulationBackstopConfigNode.h"
#include "ChaosClothAsset/SimulationBendingConfigNode.h"
#include "ChaosClothAsset/SimulationCollisionConfigNode.h"
#include "ChaosClothAsset/SimulationDampingConfigNode.h"
#include "ChaosClothAsset/SimulationGravityConfigNode.h"
#include "ChaosClothAsset/SimulationLongRangeAttachmentConfigNode.h"
#include "ChaosClothAsset/SimulationMassConfigNode.h"
#include "ChaosClothAsset/SimulationMaxDistanceConfigNode.h"
#include "ChaosClothAsset/SimulationPressureConfigNode.h"
#include "ChaosClothAsset/SimulationSelfCollisionConfigNode.h"
#include "ChaosClothAsset/SimulationConfigNodePropertyTypes.h"
#include "ChaosClothAsset/SimulationSelfCollisionSpheresConfigNode.h"
#include "ChaosClothAsset/SimulationSolverConfigNode.h"
#include "ChaosClothAsset/SimulationStretchConfigNode.h"
#include "ChaosClothAsset/SimulationVelocityScaleConfigNode.h"
#include "ChaosClothAsset/WeightMapNode.h"
#include "ChaosClothAsset/WeightedValue.h"
#include "ChaosCloth/ChaosClothConfig.h"
#include "ClothingAsset.h"
#include "ClothLODData.h"
#include "ClothPhysicalMeshData.h"
#include "ClothVertBoneData.h"
#include "Dataflow/DataflowAssetEditUtils.h"
#include "Dataflow/DataflowBlueprintLibrary.h"
#include "Dataflow/DataflowEdNode.h"
#include "Dataflow/DataflowGraph.h"
#include "Dataflow/DataflowInstance.h"
#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowObject.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/SkeletalMesh.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "ReferenceSkeleton.h"
#include "PointWeightMap.h"
#include "UObject/Package.h"

DEFINE_LOG_CATEGORY_STATIC(LogChaosClothAssetLegacyConverter, Log, All);

#define LOCTEXT_NAMESPACE "ChaosClothAssetLegacyConverter"

namespace UE::Chaos::ClothAsset
{
	namespace Private
	{
		// Locate the embedded UDataflow held by a UChaosClothAsset via its FDataflowInstance.
		static UDataflow* GetEmbeddedDataflow(UChaosClothAsset* InAsset)
		{
			if (!InAsset)
			{
				return nullptr;
			}
			return InAsset->GetDataflowInstance().GetDataflowAsset();
		}

		// Find a node by its name (e.g. "UseSelfCollisions"). Useful for template-supplied helper
		// nodes whose USTRUCT type (e.g. FBranchCollectionDataflowNode) appears multiple times.
		static TSharedPtr<FDataflowNode> FindNodeByName(UDataflow* InDataflow, FName Name)
		{
			if (!InDataflow)
			{
				return nullptr;
			}
			TSharedPtr<UE::Dataflow::FGraph> Graph = InDataflow->GetDataflow();
			if (!Graph)
			{
				return nullptr;
			}
			return Graph->FindBaseNode(Name);
		}

		// Find the first node in the graph whose USTRUCT matches the given type.
		template <typename TNodeStruct>
		static TSharedPtr<FDataflowNode> FindNodeByType(UDataflow* InDataflow)
		{
			if (!InDataflow)
			{
				return nullptr;
			}
			TSharedPtr<UE::Dataflow::FGraph> Graph = InDataflow->GetDataflow();
			if (!Graph)
			{
				return nullptr;
			}
			const UScriptStruct* const TargetStruct = TNodeStruct::StaticStruct();
			for (const TSharedPtr<FDataflowNode>& Node : Graph->GetNodes())
			{
				if (Node && Node->TypedScriptStruct() == TargetStruct)
				{
					return Node;
				}
			}
			return nullptr;
		}

		// Get a typed pointer into a node's UPROPERTY by name. Returns nullptr if the property
		// doesn't exist or the node is null. Type is not checked against the property's CPP type;
		// callers must use the correct TValue for the property's declared type.
		template <typename TValue>
		static TValue* GetNodePropertyPtr(FDataflowNode* Node, FName PropertyName)
		{
			if (!Node)
			{
				return nullptr;
			}
			const UScriptStruct* const Struct = Node->TypedScriptStruct();
			if (!Struct)
			{
				return nullptr;
			}
			const FProperty* const Property = Struct->FindPropertyByName(PropertyName);
			if (!Property)
			{
				return nullptr;
			}
			return Property->ContainerPtrToValuePtr<TValue>(Node);
		}

		// Write a scalar value as both Low and High of a weighted value property.
		template <typename TWeighted>
		static void WriteScalarToWeighted(FDataflowNode* Node, FName Prop, float Value)
		{
			if (TWeighted* const W = GetNodePropertyPtr<TWeighted>(Node, Prop))
			{
				W->Low = Value;
				W->High = Value;
			}
		}

		// Copy a legacy FChaosClothWeightedValue to a new weighted value property (Low/High only).
		template <typename TWeighted>
		static void WriteLegacyWeighted(FDataflowNode* Node, FName Prop, const FChaosClothWeightedValue& Legacy)
		{
			if (TWeighted* const W = GetNodePropertyPtr<TWeighted>(Node, Prop))
			{
				W->Low = Legacy.Low;
				W->High = Legacy.High;
			}
		}

		// Write to an FChaosClothAssetImported{Float,Int,Vector}Value::ImportedValue field.
		template <typename TImported, typename TValue>
		static void WriteToImported(FDataflowNode* Node, FName Prop, const TValue& Value)
		{
			if (TImported* const I = GetNodePropertyPtr<TImported>(Node, Prop))
			{
				I->ImportedValue = Value;
			}
		}

		// Set a plain-old-data UPROPERTY by name (bool, float, int32, enum, FVector3f).
		template <typename TValue>
		static void WritePlain(FDataflowNode* Node, FName Prop, const TValue& Value)
		{
			if (TValue* const V = GetNodePropertyPtr<TValue>(Node, Prop))
			{
				*V = Value;
			}
		}

		// Compute the scale factor for converting a legacy weight map's values into [0,1].
		// Returns 1.0 when the legacy max is already <= 1 (no rescaling required). The view-taking
		// overload lets callers pass either the original FPointWeightMap::Values or an adjusted
		// array (e.g. after the bUseLegacyBackstop per-vertex remap).
		static float ComputeLegacyMax(TConstArrayView<float> Values)
		{
			float Max = 0.f;
			for (const float V : Values)
			{
				Max = FMath::Max(Max, V);
			}
			return Max > 1.f ? Max : 1.f;
		}

		// Reflection helper: get pointers to the Low and High float subfields of a weighted-value
		// UPROPERTY on a node. Returns false if the property does not exist, is not a struct, or
		// does not contain Low/High floats. Works on any weighted-value struct
		// (FChaosClothAssetWeightedValue, FChaosClothAssetWeightedValueNonAnimatable, etc.).
		static bool FindLowHighFloats(FDataflowNode* Node, FName WeightedPropName, float*& OutLow, float*& OutHigh)
		{
			OutLow = nullptr;
			OutHigh = nullptr;
			if (!Node)
			{
				return false;
			}
			const UScriptStruct* const NodeStruct = Node->TypedScriptStruct();
			if (!NodeStruct)
			{
				return false;
			}
			FStructProperty* const StructProp = CastField<FStructProperty>(NodeStruct->FindPropertyByName(WeightedPropName));
			if (!StructProp || !StructProp->Struct)
			{
				return false;
			}
			void* const StructPtr = StructProp->ContainerPtrToValuePtr<void>(Node);
			if (!StructPtr)
			{
				return false;
			}
			if (FFloatProperty* const LowFloat = CastField<FFloatProperty>(StructProp->Struct->FindPropertyByName(TEXT("Low"))))
			{
				OutLow = LowFloat->ContainerPtrToValuePtr<float>(StructPtr);
			}
			if (FFloatProperty* const HighFloat = CastField<FFloatProperty>(StructProp->Struct->FindPropertyByName(TEXT("High"))))
			{
				OutHigh = HighFloat->ContainerPtrToValuePtr<float>(StructPtr);
			}
			return OutLow != nullptr || OutHigh != nullptr;
		}

		// Two distinct semantics exist for legacy weight maps:
		//   Value    : legacy per-vertex output = raw_mask (no Lerp). Used for absolute-distance masks
		//              such as MaxDistance / BackstopDistance / BackstopRadius (units of cm).
		//   Weighted : legacy per-vertex output = Lerp(legacy_low, legacy_high, raw_mask) with raw_mask
		//              normally in [0,1]. Used for stiffness / drag / lift / pressure / anim drive /
		//              tether masks where the legacy config supplied scalar Low/High and the mask was
		//              a [0,1] blend weight.
		enum class EWeightMapRescaleMode : uint8
		{
			Value,
			Weighted,
		};

		// Apply the appropriate per-vertex-output-preserving rescale to a consumer's weighted-value
		// Low/High after the upstream WeightMap has been normalized by LegacyMax.
		//
		//   Value mode (MaxDistance / BackstopDistance / BackstopRadius):
		//     Legacy semantics: per-vertex output = raw_mask (no Lerp; the template's High default
		//     was a no-mask fallback and has no bearing on the legacy mask consumption). To recover:
		//     set Low=0, High=LegacyMax. With normalized_mask in [0,1] we get
		//     Lerp(0, LegacyMax, normalized) = LegacyMax * (raw/LegacyMax) = raw. Exact.
		//
		//   Weighted mode (Drag / Lift / Pressure / AnimDrive* / Tether*):
		//     Legacy semantics: per-vertex output = Lerp(legacy_low, legacy_high, raw_mask) with
		//     raw_mask normally in [0,1]. To preserve:
		//       new_low  = legacy_low
		//       new_high = legacy_low + LegacyMax * (legacy_high - legacy_low)
		//     i.e. expand the Low->High span by LegacyMax. When legacy_low == legacy_high (flat
		//     scalar), the result is unchanged. When LegacyMax == 1 (mask already in [0,1]), the
		//     result is also unchanged.
		static void RescaleConsumerLowHigh(FDataflowNode* Node, FName WeightedPropName, float LegacyMax, EWeightMapRescaleMode Mode)
		{
			float* Low = nullptr;
			float* High = nullptr;
			if (!FindLowHighFloats(Node, WeightedPropName, Low, High))
			{
				return;
			}
			switch (Mode)
			{
			case EWeightMapRescaleMode::Value:
				if (Low)  { *Low  = 0.0f; }
				if (High) { *High = LegacyMax; }
				break;
			case EWeightMapRescaleMode::Weighted:
				if (Low && High)
				{
					const float LegacyLow  = *Low;
					const float LegacyHigh = *High;
					*High = LegacyLow + LegacyMax * (LegacyHigh - LegacyLow);
					// Low stays at LegacyLow.
				}
				break;
			}
		}

		// Identifies the consuming simulation node + string-pin name for a given legacy mask, and
		// the rescale-mode that should be applied to the consumer's weighted-value Low/High after
		// the mask is normalized to [0,1]. ConsumerNode is null when no consumer is known
		// (e.g. TetherEndsMask, which is processed via the SelectionNode path in Step 6).
		struct FWeightMapConsumer
		{
			TSharedPtr<FDataflowNode> ConsumerNode;
			FString                   ConsumerWeightMapPinName;
			EWeightMapRescaleMode     RescaleMode = EWeightMapRescaleMode::Weighted;
		};

		// Map a canonical legacy mask name (resolved via ResolveLegacyMaskName) to the simulation
		// config node that consumes it and the specific string-input pin that takes the per-vertex
		// WeightMap name. The WeightMap node will be spliced immediately upstream of ConsumerNode
		// in the Collection chain, and its OutputName.StringValue output will be wired to
		// ConsumerWeightMapPinName.
		static FWeightMapConsumer ResolveWeightMapConsumer(UDataflow* InDataflow, const FString& MaskName)
		{
			FWeightMapConsumer Result;
			auto Set = [&Result, InDataflow](auto NodeTypeTag, const TCHAR* PinName, EWeightMapRescaleMode Mode)
			{
				using TNode = typename decltype(NodeTypeTag)::Type;
				Result.ConsumerNode = FindNodeByType<TNode>(InDataflow);
				Result.ConsumerWeightMapPinName = PinName;
				Result.RescaleMode = Mode;
			};
			// Helper trick to pass a type through lambda parameters.
			auto T = [](auto* Ptr) { struct Tag { using Type = std::remove_pointer_t<decltype(Ptr)>; }; return Tag{}; };

			if      (MaskName == TEXT("MaxDistance"))        { Set(T((FChaosClothAssetSimulationMaxDistanceConfigNode*)nullptr),       TEXT("MaxDistance.WeightMap"),       EWeightMapRescaleMode::Value); }
			else if (MaskName == TEXT("BackstopDistance"))   { Set(T((FChaosClothAssetSimulationBackstopConfigNode*)nullptr),          TEXT("BackstopDistance.WeightMap"),  EWeightMapRescaleMode::Value); }
			else if (MaskName == TEXT("BackstopRadius"))     { Set(T((FChaosClothAssetSimulationBackstopConfigNode*)nullptr),          TEXT("BackstopRadius.WeightMap"),    EWeightMapRescaleMode::Value); }
			else if (MaskName == TEXT("AnimDriveStiffness")) { Set(T((FChaosClothAssetSimulationAnimDriveConfigNode*)nullptr),         TEXT("AnimDriveStiffness.WeightMap"), EWeightMapRescaleMode::Weighted); }
			else if (MaskName == TEXT("AnimDriveDamping"))   { Set(T((FChaosClothAssetSimulationAnimDriveConfigNode*)nullptr),         TEXT("AnimDriveDamping.WeightMap"),   EWeightMapRescaleMode::Weighted); }
			else if (MaskName == TEXT("TetherStiffness"))    { Set(T((FChaosClothAssetSimulationLongRangeAttachmentConfigNode_v2*)nullptr), TEXT("TetherStiffness.WeightMap"), EWeightMapRescaleMode::Weighted); }
			else if (MaskName == TEXT("TetherScale"))        { Set(T((FChaosClothAssetSimulationLongRangeAttachmentConfigNode_v2*)nullptr), TEXT("TetherScale.WeightMap"),     EWeightMapRescaleMode::Weighted); }
			else if (MaskName == TEXT("Drag"))               { Set(T((FChaosClothAssetSimulationAerodynamicsConfigNode*)nullptr),      TEXT("Drag.WeightMap"),              EWeightMapRescaleMode::Weighted); }
			else if (MaskName == TEXT("OuterDrag"))          { Set(T((FChaosClothAssetSimulationAerodynamicsConfigNode*)nullptr),      TEXT("OuterDrag.WeightMap"),         EWeightMapRescaleMode::Weighted); }
			else if (MaskName == TEXT("Lift"))               { Set(T((FChaosClothAssetSimulationAerodynamicsConfigNode*)nullptr),      TEXT("Lift.WeightMap"),              EWeightMapRescaleMode::Weighted); }
			else if (MaskName == TEXT("OuterLift"))          { Set(T((FChaosClothAssetSimulationAerodynamicsConfigNode*)nullptr),      TEXT("OuterLift.WeightMap"),         EWeightMapRescaleMode::Weighted); }
			else if (MaskName == TEXT("Pressure"))           { Set(T((FChaosClothAssetSimulationPressureConfigNode*)nullptr),          TEXT("Pressure.WeightMap"),          EWeightMapRescaleMode::Weighted); }
			// Intentionally absent: TetherEndsMask — handled by Step 6's custom-tether-generation
			// path which builds a SelectionNode, not a WeightMap node.
			return Result;
		}

		// Find the UDataflowEdNode in a UDataflow whose underlying FDataflowNode has the given GUID.
		// Used to map an FDataflowNode runtime pointer back to its visual editor node so we can read
		// or write NodePosX/NodePosY.
		static UDataflowEdNode* FindEdNodeByGuid(UDataflow* InDataflow, const FGuid& NodeGuid)
		{
			if (!InDataflow)
			{
				return nullptr;
			}
			for (UEdGraphNode* const Node : InDataflow->Nodes)
			{
				if (UDataflowEdNode* const EdNode = Cast<UDataflowEdNode>(Node))
				{
					if (EdNode->GetDataflowNodeGuid() == NodeGuid)
					{
						return EdNode;
					}
				}
			}
			return nullptr;
		}

		// Splice a WeightMap node immediately upstream of a consumer simulation node in the
		// Collection chain, and wire its OutputName.StringValue → ConsumerWeightMapPinName.
		// Returns true if the splice + pin connection both succeeded. When WMEdNode is non-null and
		// the consumer had an upstream provider, the WeightMap's editor position is set to read as
		// a visible insertion directly below the upstream node.
		static bool SpliceWeightMapUpstreamOfConsumer(
			UDataflow* InDataflow,
			UE::Dataflow::FGraph& Graph,
			const TSharedPtr<FDataflowNode>& WMNode,
			UDataflowEdNode* WMEdNode,
			const TSharedPtr<FDataflowNode>& ConsumerNode,
			const FString& ConsumerWeightMapPinName,
			TSet<FGuid>& InOutNodesToRefresh)
		{
			if (!WMNode || !ConsumerNode)
			{
				return false;
			}

			FDataflowInput* const  WMCollectionIn      = WMNode->FindInput(FName(TEXT("Collection")));
			FDataflowOutput* const WMCollectionOut     = WMNode->FindOutput(FName(TEXT("Collection")));
			FDataflowOutput* const WMOutputNameOut     = WMNode->FindOutput(FName(TEXT("OutputName.StringValue")));
			FDataflowInput* const  ConsumerCollectionIn = ConsumerNode->FindInput(FName(TEXT("Collection")));
			FDataflowInput* const  ConsumerPropertyIn  = ConsumerNode->FindInput(FName(*ConsumerWeightMapPinName));
			if (!WMCollectionIn || !WMCollectionOut || !ConsumerCollectionIn)
			{
				return false;
			}

			// Cache the upstream output currently feeding the consumer's Collection input.
			FDataflowOutput* UpstreamOutput = nullptr;
			FGuid UpstreamGuid;
			if (const FDataflowOutput* const ConnectedFromOutput = ConsumerCollectionIn->GetConnection())
			{
				FDataflowNode* const UpstreamNode = const_cast<FDataflowNode*>(ConnectedFromOutput->GetOwningNode());
				if (UpstreamNode)
				{
					UpstreamOutput = UpstreamNode->FindOutput(ConnectedFromOutput->GetName());
					UpstreamGuid = UpstreamNode->GetGuid();
					InOutNodesToRefresh.Add(UpstreamGuid);
				}
			}

			// Position the new WeightMap visually directly below its upstream provider so the chain
			// reads top-to-bottom rather than the WeightMap sitting off in a separate stack. 192 is a
			// natural vertical step matching the existing template's row spacing.
			if (WMEdNode && UpstreamGuid.IsValid())
			{
				if (const UDataflowEdNode* const UpstreamEdNode = FindEdNodeByGuid(InDataflow, UpstreamGuid))
				{
					constexpr int32 VerticalStep = 192;
					WMEdNode->NodePosX = UpstreamEdNode->NodePosX;
					WMEdNode->NodePosY = UpstreamEdNode->NodePosY + VerticalStep;
				}
			}

			InDataflow->Modify();
			Graph.ClearConnections(ConsumerCollectionIn);
			if (UpstreamOutput)
			{
				Graph.Connect(*UpstreamOutput, *WMCollectionIn);
			}
			Graph.Connect(*WMCollectionOut, *ConsumerCollectionIn);

			// Wire the string pin so the consumer reads its weight map by an explicit pin link
			// (rather than only by name lookup on the cloth collection).
			if (WMOutputNameOut && ConsumerPropertyIn)
			{
				Graph.Connect(*WMOutputNameOut, *ConsumerPropertyIn);
			}

			InOutNodesToRefresh.Add(WMNode->GetGuid());
			InOutNodesToRefresh.Add(ConsumerNode->GetGuid());
			return true;
		}

		// Resolve a legacy FClothPhysicalMeshData::WeightMaps key (a uint32 EChaosWeightMapTarget
		// value) into the canonical mask name (e.g. "MaxDistance", "TetherStiffness"). The
		// EChaosWeightMapTarget enum lives in a private header in the ChaosCloth plugin, so
		// resolve it dynamically via FindObject rather than #include.
		static FString ResolveLegacyMaskName(uint32 TargetID)
		{
			static const UEnum* const ChaosWeightMapTargetEnum =
				FindObject<UEnum>(nullptr, TEXT("/Script/ChaosCloth.EChaosWeightMapTarget"));
			if (ChaosWeightMapTargetEnum)
			{
				const FString Name = ChaosWeightMapTargetEnum->GetNameStringByValue(static_cast<int64>(TargetID));
				if (!Name.IsEmpty())
				{
					return Name;
				}
			}
			// Unknown target — fall back to a stable, debuggable name.
			return FString::Printf(TEXT("LegacyMask_%u"), TargetID);
		}
	}

	FChaosClothAssetLegacyConverterResult FChaosClothAssetLegacyConverter::Convert(
		const UClothingAssetCommon* SourceAsset,
		const FString& OutputPackagePath,
		const FString& AssetName)
	{
		FChaosClothAssetLegacyConverterResult Result;

		if (!SourceAsset)
		{
			Result.ErrorText = LOCTEXT("NullSource", "SourceAsset is null.");
			return Result;
		}

		// Resolve the output package + asset name, then create an empty UChaosClothAsset. The
		// embedded Dataflow + the per-graph conversion work is deferred to ConvertInto, which we
		// share with the right-click "Export to Chaos Cloth Asset" path.
		const FString ResolvedAssetName = AssetName.IsEmpty()
			? FString::Printf(TEXT("CA_Converted_%s"), *SourceAsset->GetName())
			: AssetName;
		const FString PackageName = FString::Printf(TEXT("%s/%s"),
			OutputPackagePath.EndsWith(TEXT("/")) ? *OutputPackagePath.LeftChop(1) : *OutputPackagePath,
			*ResolvedAssetName);

		UPackage* const Package = CreatePackage(*PackageName);
		if (!Package)
		{
			Result.ErrorText = FText::Format(LOCTEXT("CreatePackageFailed", "Failed to create package at {0}."), FText::FromString(PackageName));
			return Result;
		}

		UChaosClothAsset* const NewAsset = NewObject<UChaosClothAsset>(
			Package, FName(*ResolvedAssetName), RF_Public | RF_Standalone | RF_Transactional);
		if (!NewAsset)
		{
			Result.ErrorText = LOCTEXT("AssetCreateFailed", "Failed to create UChaosClothAsset.");
			return Result;
		}
		FAssetRegistryModule::AssetCreated(NewAsset);

		return ConvertInto(SourceAsset, NewAsset);
	}

	FChaosClothAssetLegacyConverterResult FChaosClothAssetLegacyConverter::ConvertInto(
		const UClothingAssetCommon* SourceAsset,
		UChaosClothAsset* TargetAsset)
	{
		FChaosClothAssetLegacyConverterResult Result;

		if (!SourceAsset)
		{
			Result.ErrorText = LOCTEXT("NullSource", "SourceAsset is null.");
			return Result;
		}
		if (!TargetAsset)
		{
			Result.ErrorText = LOCTEXT("NullTarget", "TargetAsset is null.");
			return Result;
		}

		// Embed the legacy conversion template's Dataflow into the target asset, replacing any
		// existing one. Mirrors the embed step that UE::DataflowAssetDefinitionHelpers::FactoryCreateNew
		// does when creating from a template. Idempotent — invoking back-to-back with the same
		// template just replaces it with a fresh duplicate.
		static const FString LegacyTemplatePath(TEXT("/ChaosClothAsset/DF_LegacyClothingAssetTemplate.DF_LegacyClothingAssetTemplate"));
		UDataflow* const Template = LoadObject<UDataflow>(nullptr, *LegacyTemplatePath);
		if (!Template)
		{
			Result.ErrorText = FText::Format(
				LOCTEXT("LoadTemplateFailed", "Failed to load legacy conversion Dataflow template at {0}."),
				FText::FromString(LegacyTemplatePath));
			return Result;
		}
		UDataflow* const Embedded = DuplicateObject(Template, TargetAsset, TEXT("EmbeddedDataflow"));
		if (!Embedded)
		{
			Result.ErrorText = LOCTEXT("EmbedTemplateFailed", "Failed to embed legacy template Dataflow into target asset.");
			return Result;
		}
		Embedded->ClearFlags(RF_Public | RF_Standalone);
		Embedded->SetFlags(RF_Transactional);
		TargetAsset->GetDataflowInstance().SetDataflowAsset(Embedded);

		// Alias so the rest of this function (the per-graph conversion steps, originally written
		// against a local `NewClothAsset` in the old Convert() body) reads naturally.
		UChaosClothAsset* const NewClothAsset = TargetAsset;
		Result.CreatedAsset = NewClothAsset;
		Result.CreatedAssetPath = NewClothAsset->GetPathName();

		UDataflow* const Dataflow = Private::GetEmbeddedDataflow(NewClothAsset);
		if (!Dataflow)
		{
			Result.ErrorText = LOCTEXT("NoEmbeddedDataflow", "Target cloth asset has no embedded Dataflow graph. Verify the legacy template asset.");
			return Result;
		}

		// =============================================================================================
		// Step 2: Build the imported sim cloth collection from the legacy asset and store it as a
		// Dataflow variable override on the new asset. This was previously the work of
		// FChaosClothAssetClothingAssetImportNode::Evaluate; moving it into the converter makes the
		// result a one-shot bake instead of a per-Dataflow-eval recomputation, and matches the
		// updated template which no longer contains a per-asset import node and instead consumes
		// the imported collection through a Get-Variable node.
		//
		// The legacy asset's owning SkeletalMesh is also stored as the RenderSkeletalMesh variable
		// override so the template's downstream render-mesh import can pick it up by name.
		// =============================================================================================
		if (!SourceAsset->LodData.IsValidIndex(0))
		{
			Result.ErrorText = LOCTEXT("NoLOD0", "Source clothing asset has no LOD 0.");
			return Result;
		}
		const FClothPhysicalMeshData& PhysData = SourceAsset->LodData[0].PhysicalMeshData;

		const int32 NumLegacyVerts = PhysData.Vertices.Num();
		const int32 NumLegacyTris  = PhysData.Indices.Num() / 3;
		if (NumLegacyVerts == 0 || NumLegacyTris == 0)
		{
			Result.ErrorText = LOCTEXT("EmptyMesh", "Source clothing asset LOD 0 has no simulation mesh data.");
			return Result;
		}

		USkeletalMesh* const OwningMesh = Cast<USkeletalMesh>(SourceAsset->GetOuter());

		// Build the cloth collection from the legacy FClothPhysicalMeshData.
		const TSharedRef<FManagedArrayCollection> ImportedCollection = MakeShared<FManagedArrayCollection>();
		{
			using namespace UE::Chaos::ClothAsset;
			FCollectionClothFacade ImportedFacade(ImportedCollection);
			ImportedFacade.DefineSchema(EClothCollectionExtendedSchemas::Import);

			// 2D positions are unused for this asset type — legacy cloth has no UV seams and there is
			// a one-to-one correspondence between 2D and 3D vertices, so populate 2D with zeros.
			TArray<FVector2f> Positions2D;
			Positions2D.Init(FVector2f::ZeroVector, NumLegacyVerts);

			FCollectionClothSimPatternFacade SimPattern = ImportedFacade.AddGetSimPattern();
			SimPattern.Initialize(Positions2D, PhysData.Vertices, PhysData.Indices, INDEX_NONE, PhysData.Normals);

			// Identity SimImportVertexID so each Sim2D index maps back to its legacy vertex index.
			// Downstream WeightMap nodes use this to apply per-legacy-vertex mask values onto sim
			// vertices, surviving any later CleanupAndCompactMesh reordering.
			TArrayView<int32> SimImportVertexID = ImportedFacade.GetSimImportVertexID();
			for (int32 Index = 0; Index < SimImportVertexID.Num(); ++Index)
			{
				SimImportVertexID[Index] = Index;
			}

			// Copy FClothVertBoneData (bone indices + weights, max 12) into the cloth collection's
			// sim 3D bone arrays.
			TArrayView<TArray<int32>> SimBoneIndices = ImportedFacade.GetSimBoneIndices();
			TArrayView<TArray<float>> SimBoneWeights = ImportedFacade.GetSimBoneWeights();
			const int32 NumSim3D = FMath::Min(SimBoneIndices.Num(), PhysData.BoneData.Num());
			for (int32 V = 0; V < NumSim3D; ++V)
			{
				const FClothVertBoneData& BoneDatum = PhysData.BoneData[V];
				const int32 NumInfluences = FMath::Clamp(BoneDatum.NumInfluences, 0, (int32)FClothVertBoneData::MaxTotalInfluences);
				SimBoneIndices[V].Reset(NumInfluences);
				SimBoneWeights[V].Reset(NumInfluences);
				for (int32 I = 0; I < NumInfluences; ++I)
				{
					SimBoneIndices[V].Add(static_cast<int32>(BoneDatum.BoneIndices[I]));
					SimBoneWeights[V].Add(BoneDatum.BoneWeights[I]);
				}
			}

			// Skeletal mesh path — downstream consumers need to know which skeleton the bone weights
			// were authored against.
			if (OwningMesh)
			{
				ImportedFacade.SetSkeletalMeshSoftObjectPathName(OwningMesh->GetPathName());
			}

			FClothGeometryTools::CleanupAndCompactMesh(ImportedCollection);
		}

		// Apply variable overrides on the new asset's FDataflowInstance.
		{
			FDataflowVariableOverrides& Overrides = NewClothAsset->GetDataflowInstance().GetVariableOverrides();
			Overrides.OverrideVariableStruct<FManagedArrayCollection>(FName(TEXT("ImportedSimClothCollection")), *ImportedCollection);
			if (OwningMesh)
			{
				Overrides.OverrideVariableObject(FName(TEXT("RenderSkeletalMesh")), OwningMesh);
			}
		}

		// =============================================================================================
		// Step 3: Read configs.
		// =============================================================================================
		const UChaosClothConfig* const PerCloth = SourceAsset->GetClothConfig<UChaosClothConfig>();
		const UChaosClothSharedSimConfig* const Shared = SourceAsset->GetClothConfig<UChaosClothSharedSimConfig>();

		// =============================================================================================
		// Step 4: Bake UChaosClothConfig scalar values onto Simulation* config nodes (Bucket A).
		// All writes are direct UProperty mutations on existing template nodes — no AddDataflowNode.
		// Bucket B special-case toggles (bUseBendingElements, bUseSelfCollisions, bUseSelfCollisionSpheres,
		// bUseXPBDConstraints, bUseLegacyBackstop, FlatnessRatio -> RestAngleType) are TODO.
		// Bucket D warnings (VolumeStiffness, ShapeTargetStiffness, bUseTetrahedralConstraints, etc.)
		// are TODO.
		// =============================================================================================
		if (PerCloth)
		{
			using namespace Private;

			// --- Mass ---
			if (const TSharedPtr<FDataflowNode> N = FindNodeByType<FChaosClothAssetSimulationMassConfigNode>(Dataflow))
			{
				WritePlain<EClothMassMode>(N.Get(), TEXT("MassMode"), PerCloth->MassMode);
				WriteScalarToWeighted<FChaosClothAssetWeightedValueNonAnimatable>(N.Get(), TEXT("UniformMassWeighted"), PerCloth->UniformMass);
				WritePlain<float>(N.Get(), TEXT("TotalMass"), PerCloth->TotalMass);
				WriteScalarToWeighted<FChaosClothAssetWeightedValueNonAnimatable>(N.Get(), TEXT("DensityWeighted"), PerCloth->Density);
				WritePlain<float>(N.Get(), TEXT("MinPerParticleMass"), PerCloth->MinPerParticleMass);
			}

			// --- Stretch ---
			if (const TSharedPtr<FDataflowNode> N = FindNodeByType<FChaosClothAssetSimulationStretchConfigNode>(Dataflow))
			{
				WriteLegacyWeighted<FChaosClothAssetWeightedValue>(N.Get(), TEXT("StretchStiffness"), PerCloth->EdgeStiffnessWeighted);
				WriteLegacyWeighted<FChaosClothAssetWeightedValue>(N.Get(), TEXT("AreaStiffness"), PerCloth->AreaStiffnessWeighted);
			}

			// --- Bending ---
			if (const TSharedPtr<FDataflowNode> N = FindNodeByType<FChaosClothAssetSimulationBendingConfigNode>(Dataflow))
			{
				WriteLegacyWeighted<FChaosClothAssetWeightedValue>(N.Get(), TEXT("BendingStiffness"), PerCloth->BendingStiffnessWeighted);
				WriteScalarToWeighted<FChaosClothAssetWeightedValue>(N.Get(), TEXT("BucklingRatioWeighted"), PerCloth->BucklingRatio);
				WriteLegacyWeighted<FChaosClothAssetWeightedValue>(N.Get(), TEXT("BucklingStiffness"), PerCloth->BucklingStiffnessWeighted);
				WriteLegacyWeighted<FChaosClothAssetWeightedValueNonAnimatable>(N.Get(), TEXT("FlatnessRatio"), PerCloth->FlatnessRatio);

				// Bucket B: bUseBendingElements -> ConstraintType. Legacy "bending elements" = new HingeAngles
				// (angular constraint between adjacent faces). Legacy "edge springs" = new FacesSpring
				// (spring between opposite vertices of adjacent faces).
				WritePlain<EChaosClothAssetBendingConstraintType>(N.Get(), TEXT("ConstraintType"),
					PerCloth->bUseBendingElements
						? EChaosClothAssetBendingConstraintType::HingeAngles
						: EChaosClothAssetBendingConstraintType::FacesSpring);

				// Bucket B: legacy FlatnessRatio is only meaningful when bUseBendingElements is true
				// (its UI EditCondition gates it on that bool). Route to RestAngleType=FlatnessRatio when
				// either FlatnessRatio.Low or FlatnessRatio.High is non-zero, so the new bending node
				// honours the rest-angle override. Otherwise leave RestAngleType at the template default
				// (Use3DRestAngles).
				if (PerCloth->bUseBendingElements &&
					(PerCloth->FlatnessRatio.Low != 0.f || PerCloth->FlatnessRatio.High != 0.f))
				{
					WritePlain<EChaosClothAssetRestAngleConstructionType>(N.Get(), TEXT("RestAngleType"),
						EChaosClothAssetRestAngleConstructionType::FlatnessRatio);
				}
			}

			// --- Collision ---
			if (const TSharedPtr<FDataflowNode> N = FindNodeByType<FChaosClothAssetSimulationCollisionConfigNode>(Dataflow))
			{
				WriteToImported<FChaosClothAssetImportedFloatValue, float>(N.Get(), TEXT("CollisionThicknessImported"), PerCloth->CollisionThickness);
				WriteScalarToWeighted<FChaosClothAssetWeightedValue>(N.Get(), TEXT("FrictionCoefficientWeighted"), PerCloth->FrictionCoefficient);
				WritePlain<bool>(N.Get(), TEXT("bUseCCD"), PerCloth->bUseCCD);
			}

			// --- SelfCollision (v2) ---
			if (const TSharedPtr<FDataflowNode> N = FindNodeByType<FChaosClothAssetSimulationSelfCollisionConfigNode_v2>(Dataflow))
			{
				WriteScalarToWeighted<FChaosClothAssetWeightedValue>(N.Get(), TEXT("SelfCollisionThickness"), PerCloth->SelfCollisionThickness);
				WriteToImported<FChaosClothAssetImportedFloatValue, float>(N.Get(), TEXT("SelfCollisionFriction"), PerCloth->SelfCollisionFriction);
				WritePlain<bool>(N.Get(), TEXT("bUseSelfIntersections"), PerCloth->bUseSelfIntersections);
			}
			// Bucket B: gate the SelfCollisionConfig branch in the template on bUseSelfCollisions.
			// The template wires SelfCollisionConfig into a FBranchCollectionDataflowNode named
			// "UseSelfCollisions" whose bCondition selects between the TrueCollection (with self
			// collision applied) and the FalseCollection (bypass).
			if (const TSharedPtr<FDataflowNode> Branch = FindNodeByName(Dataflow, TEXT("UseSelfCollisions")))
			{
				WritePlain<bool>(Branch.Get(), TEXT("bCondition"), PerCloth->bUseSelfCollisions);
			}

			// --- SelfCollisionSpheres ---
			if (const TSharedPtr<FDataflowNode> N = FindNodeByType<FChaosClothAssetSimulationSelfCollisionSpheresConfigNode>(Dataflow))
			{
				WritePlain<float>(N.Get(), TEXT("SelfCollisionSphereRadius"), PerCloth->SelfCollisionSphereRadius);
				WritePlain<float>(N.Get(), TEXT("SelfCollisionSphereStiffness"), PerCloth->SelfCollisionSphereStiffness);
				WritePlain<float>(N.Get(), TEXT("SelfCollisionSphereRadiusCullMultiplier"), PerCloth->SelfCollisionSphereRadiusCullMultiplier);
			}
			// Bucket B: gate the SelfCollisionSpheresConfig branch on bUseSelfCollisionSpheres.
			if (const TSharedPtr<FDataflowNode> Branch = FindNodeByName(Dataflow, TEXT("UseSelfCollisionSpheres")))
			{
				WritePlain<bool>(Branch.Get(), TEXT("bCondition"), PerCloth->bUseSelfCollisionSpheres);
			}

			// --- Damping ---
			// Legacy LocalDampingCoefficient was a single scalar that the simulation applied to both
			// linear and angular local damping. The new system splits it into two fields, so write the
			// same legacy value to both.
			if (const TSharedPtr<FDataflowNode> N = FindNodeByType<FChaosClothAssetSimulationDampingConfigNode>(Dataflow))
			{
				WriteScalarToWeighted<FChaosClothAssetWeightedValue>(N.Get(), TEXT("DampingCoefficientWeighted"), PerCloth->DampingCoefficient);
				WritePlain<float>(N.Get(), TEXT("LocalDampingLinearCoefficient"), PerCloth->LocalDampingCoefficient);
				WritePlain<float>(N.Get(), TEXT("LocalDampingAngularCoefficient"), PerCloth->LocalDampingCoefficient);
			}

			// --- Aerodynamics ---
			if (const TSharedPtr<FDataflowNode> N = FindNodeByType<FChaosClothAssetSimulationAerodynamicsConfigNode>(Dataflow))
			{
				WritePlain<bool>(N.Get(), TEXT("bUsePointBasedWindModel"), PerCloth->bUsePointBasedWindModel);
				WriteLegacyWeighted<FChaosClothAssetWeightedValue>(N.Get(), TEXT("Drag"), PerCloth->Drag);
				WritePlain<bool>(N.Get(), TEXT("bEnableOuterDrag"), PerCloth->bEnableOuterDrag);
				WriteLegacyWeighted<FChaosClothAssetWeightedValue>(N.Get(), TEXT("OuterDrag"), PerCloth->OuterDrag);
				WriteLegacyWeighted<FChaosClothAssetWeightedValue>(N.Get(), TEXT("Lift"), PerCloth->Lift);
				WritePlain<bool>(N.Get(), TEXT("bEnableOuterLift"), PerCloth->bEnableOuterLift);
				WriteLegacyWeighted<FChaosClothAssetWeightedValue>(N.Get(), TEXT("OuterLift"), PerCloth->OuterLift);
			}

			// --- Gravity ---
			if (const TSharedPtr<FDataflowNode> N = FindNodeByType<FChaosClothAssetSimulationGravityConfigNode>(Dataflow))
			{
				WritePlain<bool>(N.Get(), TEXT("bUseGravityOverride"), PerCloth->bUseGravityOverride);
				WriteScalarToWeighted<FChaosClothAssetWeightedValue>(N.Get(), TEXT("GravityScaleWeighted"), PerCloth->GravityScale);
				WriteToImported<FChaosClothAssetImportedVectorValue, FVector3f>(N.Get(), TEXT("GravityOverrideImported"), FVector3f(PerCloth->Gravity));
			}

			// --- Pressure ---
			if (const TSharedPtr<FDataflowNode> N = FindNodeByType<FChaosClothAssetSimulationPressureConfigNode>(Dataflow))
			{
				WriteLegacyWeighted<FChaosClothAssetWeightedValue>(N.Get(), TEXT("Pressure"), PerCloth->Pressure);
			}

			// --- AnimDrive ---
			if (const TSharedPtr<FDataflowNode> N = FindNodeByType<FChaosClothAssetSimulationAnimDriveConfigNode>(Dataflow))
			{
				WriteLegacyWeighted<FChaosClothAssetWeightedValue>(N.Get(), TEXT("AnimDriveStiffness"), PerCloth->AnimDriveStiffness);
				WriteLegacyWeighted<FChaosClothAssetWeightedValue>(N.Get(), TEXT("AnimDriveDamping"), PerCloth->AnimDriveDamping);
			}

			// --- VelocityScale ---
			if (const TSharedPtr<FDataflowNode> N = FindNodeByType<FChaosClothAssetSimulationVelocityScaleConfigNode>(Dataflow))
			{
				WritePlain<EChaosSoftsSimulationSpace>(N.Get(), TEXT("VelocityScaleSpace"), PerCloth->VelocityScaleSpace);
				WritePlain<FVector3f>(N.Get(), TEXT("LinearVelocityScale"), FVector3f(PerCloth->LinearVelocityScale));
				WritePlain<bool>(N.Get(), TEXT("bEnableLinearVelocityClamping"), PerCloth->bEnableLinearVelocityClamping);
				WritePlain<FVector3f>(N.Get(), TEXT("MaxLinearVelocity"), PerCloth->MaxLinearVelocity);
				WritePlain<bool>(N.Get(), TEXT("bEnableLinearAccelerationClamping"), PerCloth->bEnableLinearAccelerationClamping);
				WritePlain<FVector3f>(N.Get(), TEXT("MaxLinearAcceleration"), PerCloth->MaxLinearAcceleration);
				WritePlain<float>(N.Get(), TEXT("AngularVelocityScale"), PerCloth->AngularVelocityScale);
				WritePlain<bool>(N.Get(), TEXT("bEnableAngularVelocityClamping"), PerCloth->bEnableAngularVelocityClamping);
				WritePlain<float>(N.Get(), TEXT("MaxAngularVelocity"), PerCloth->MaxAngularVelocity);
				WritePlain<bool>(N.Get(), TEXT("bEnableAngularAccelerationClamping"), PerCloth->bEnableAngularAccelerationClamping);
				WritePlain<float>(N.Get(), TEXT("MaxAngularAcceleration"), PerCloth->MaxAngularAcceleration);
				WritePlain<EChaosClothingSimulationSolverFictitiousForcesModel>(N.Get(), TEXT("FictitiousForcesModel"), PerCloth->FictitiousForcesModel);
				WritePlain<float>(N.Get(), TEXT("FictitiousAngularScale"), PerCloth->FictitiousAngularScale);
			}
		}

		// =============================================================================================
		// Step 5: Create one WeightMap node per legacy weight map (Bucket B core).
		// Each legacy FPointWeightMap is imported as its own user-editable FChaosClothAssetWeightMapNode
		// whose vertex weights are rescaled into [0,1] by the per-map LegacyMax.
		//
		// Each WeightMap node is spliced into the Collection chain immediately upstream of the
		// simulation node that consumes it (e.g. MaxDistance mask → upstream of SimulationMaxDistance
		// Config), and its OutputName.StringValue output is wired into the consumer's
		// <Property>.WeightMap input pin so the consumption is an explicit graph connection rather
		// than only a name lookup on the cloth collection. Masks with no known consumer (today only
		// TetherEndsMask, which is handled by Step 6's custom-tether path) are skipped — no orphan
		// WeightMap node is created for them.
		//
		// IMPORTANT: NodeTypeName passed to AddNewNode must be the USTRUCT name
		// ("FChaosClothAssetWeightMapNode"), not the DATAFLOW_NODE_DEFINE_INTERNAL display name
		// ("WeightMap"). The factory keys its type registry on the USTRUCT; an unknown type causes
		// AddNewNode to silently return nullptr.
		// =============================================================================================
		{
			using namespace Private;

			const bool bUseLegacyBackstop = PerCloth && PerCloth->bUseLegacyBackstop;
			TSharedPtr<UE::Dataflow::FGraph> Graph = Dataflow->GetDataflow();
			TSet<FGuid> NodesToRefresh;

			for (const auto& TargetAndMap : PhysData.WeightMaps)
			{
				const uint32 TargetID = TargetAndMap.Key;
				const FPointWeightMap& Map = TargetAndMap.Value;
				if (Map.Values.IsEmpty())
				{
					continue;
				}

				const FString MaskName = ResolveLegacyMaskName(TargetID);

				// Skip masks that have no consumer (TetherEndsMask), or whose consumer is missing
				// from the template (warn instead of leaving an orphan WeightMap node behind).
				const FWeightMapConsumer Consumer = ResolveWeightMapConsumer(Dataflow, MaskName);
				if (!Consumer.ConsumerNode)
				{
					if (MaskName != TEXT("TetherEndsMask"))
					{
						UE_LOG(LogChaosClothAssetLegacyConverter, Warning,
							TEXT("Legacy mask '%s' has no consumer node in the converted asset's template; skipping its WeightMap node creation."),
							*MaskName);
					}
					continue;
				}

				// Bucket B: bUseLegacyBackstop=true means the legacy BackstopDistance values were
				// painted as distance to the *center* of the backstop sphere (the radius is baked
				// into the value). The new system stores BackstopDistance as distance to the *surface*
				// of the sphere and adds the radius back at runtime. To preserve effective behavior,
				// subtract the per-vertex BackstopRadius from each BackstopDistance value during
				// import. Mismatched / missing BackstopRadius mask is warn-then-pass-through.
				TArray<float> AdjustedValues;
				TConstArrayView<float> ValuesToImport = Map.Values;
				if (bUseLegacyBackstop && TargetID == static_cast<uint32>(EWeightMapTargetCommon::BackstopDistance))
				{
					const FPointWeightMap* const RadiusMap = PhysData.FindWeightMap(EWeightMapTargetCommon::BackstopRadius);
					if (RadiusMap && RadiusMap->Values.Num() == Map.Values.Num())
					{
						AdjustedValues.SetNumUninitialized(Map.Values.Num());
						for (int32 Index = 0; Index < Map.Values.Num(); ++Index)
						{
							AdjustedValues[Index] = Map.Values[Index] - RadiusMap->Values[Index];
						}
						ValuesToImport = AdjustedValues;
					}
					else
					{
						UE_LOG(LogChaosClothAssetLegacyConverter, Warning,
							TEXT("bUseLegacyBackstop is true but BackstopRadius mask is missing or has mismatched length (%d vs %d); BackstopDistance values were left unmodified, so backstop behavior may differ between legacy and converted assets."),
							RadiusMap ? RadiusMap->Values.Num() : 0, Map.Values.Num());
					}
				}

				const float LegacyMax = ComputeLegacyMax(ValuesToImport);
				const FString NodeBaseName = FString::Printf(TEXT("LegacyMask_%s"), *MaskName);

				// Initial position is a placeholder — SpliceWeightMapUpstreamOfConsumer will move
				// the node directly below its upstream provider once the chain is resolved.
				UDataflowEdNode* const NewEdNode = UE::Dataflow::FEditAssetUtils::AddNewNode(
					Dataflow,
					FVector2D(64.0, 0.0),
					FName(*NodeBaseName),
					TEXT("FChaosClothAssetWeightMapNode"),  // USTRUCT name, not display name
					/*FromPin*/ nullptr);

				if (!NewEdNode)
				{
					UE_LOG(LogChaosClothAssetLegacyConverter, Warning,
						TEXT("Failed to create WeightMap node for legacy mask '%s' (target id %u)."),
						*MaskName, TargetID);
					continue;
				}

				TSharedPtr<FDataflowNode> WMNodeBase = NewEdNode->GetDataflowNode();
				if (!WMNodeBase)
				{
					continue;
				}

				if (FChaosClothAssetConnectableOStringValue* const OutputName =
					GetNodePropertyPtr<FChaosClothAssetConnectableOStringValue>(WMNodeBase.Get(), TEXT("OutputName")))
				{
					OutputName->StringValue = MaskName;
				}

				if (TArray<float>* const VertexWeights =
					GetNodePropertyPtr<TArray<float>>(WMNodeBase.Get(), TEXT("VertexWeights")))
				{
					VertexWeights->Reset(ValuesToImport.Num());
					for (const float V : ValuesToImport)
					{
						VertexWeights->Add(V / LegacyMax);
					}
				}

				// Splice this WeightMap immediately upstream of its consumer + wire string pins. The
				// splice also repositions the new WeightMap's editor node to sit below its upstream.
				if (Graph.IsValid())
				{
					SpliceWeightMapUpstreamOfConsumer(
						Dataflow, *Graph, WMNodeBase, NewEdNode,
						Consumer.ConsumerNode, Consumer.ConsumerWeightMapPinName,
						NodesToRefresh);
				}

				// Apply the per-vertex-output-preserving rescale to the consumer's weighted-value
				// Low/High to compensate for normalizing the mask into [0,1]. The pin name is
				// "<WeightedFieldName>.WeightMap"; strip the suffix to get the UPROPERTY name. The
				// rescale is mode-aware (Value vs Weighted) — see RescaleConsumerLowHigh comment.
				// Skipped for Weighted masks whose LegacyMax <= 1 (no normalization happened, so no
				// compensation is needed); always applied for Value masks so the new Low/High describe
				// the actual legacy data range rather than the template's no-mask default.
				{
					static const FString WeightMapSuffix(TEXT(".WeightMap"));
					if (Consumer.ConsumerWeightMapPinName.EndsWith(WeightMapSuffix) &&
						(Consumer.RescaleMode == EWeightMapRescaleMode::Value || LegacyMax > 1.0f))
					{
						const FString WeightedFieldName = Consumer.ConsumerWeightMapPinName.LeftChop(WeightMapSuffix.Len());
						RescaleConsumerLowHigh(
							Consumer.ConsumerNode.Get(),
							FName(*WeightedFieldName),
							LegacyMax,
							Consumer.RescaleMode);
					}
				}
			}

			for (const FGuid& NodeGuid : NodesToRefresh)
			{
				Dataflow->RefreshEdNodeByGuid(NodeGuid);
			}
		}

		// =============================================================================================
		// Step 6: Tether configuration.
		//
		// 1. Bake scalar TetherStiffness / TetherScale / bUseGeodesicDistance onto LRA_v2.
		// 2. FixedEndSet stays wired to MaxDistanceConfig.KinematicVertices3D (template default) —
		//    that preserves legacy behavior for assets that derive tether anchors from MaxDistance.
		// 3. When the legacy asset has a TetherEndsMask weight map, switch LRA_v2 into custom-tether
		//    generation mode:
		//      a. Create a SelectionNode_v2 "LegacyTetherEnds" containing all SimVertex3D indices
		//         where TetherEndsMask < 0.1 (mirrors the ChaosCloth runtime's local
		//         FClothTetherDataPrivate::KinematicDistanceThreshold).
		//      b. Create a SelectionNode_v2 "LegacyAllSimVertices3D" containing every SimVertex3D
		//         index (the dynamic-end set).
		//      c. Splice both SelectionNodes into the Collection chain upstream of LRA_v2 so the
		//         named selections are written onto the cloth collection before LRA evaluates.
		//      d. Set LRA_v2.bEnableCustomTetherGeneration = true and wire the two selections'
		//         OutputName.StringValue outputs into LRA_v2.CustomTetherData[0].{CustomFixedEndSet,
		//         CustomDynamicEndSet}.StringValue. CustomTetherData defaults to size 1 already
		//         (NumInitialCustomTetherSets = 1), so we don't need to call AddPins().
		// =============================================================================================
		if (PerCloth)
		{
			using namespace Private;

			TSharedPtr<FDataflowNode> LraNode = FindNodeByType<FChaosClothAssetSimulationLongRangeAttachmentConfigNode_v2>(Dataflow);
			if (LraNode)
			{
				// If the legacy config has zero tether stiffness on both Low and High, NeedsTethers()
				// returns false and the legacy sim skips long-range attachment entirely. Mirror that
				// by disabling the LRA_v2 node — same pattern as the disable-on-missing-mask audit.
				if (!PerCloth->NeedsTethers())
				{
					WritePlain<bool>(LraNode.Get(), TEXT("bActive"), false);
				}

				// (1) Scalar bakes.
				WriteLegacyWeighted<FChaosClothAssetWeightedValue>(LraNode.Get(), TEXT("TetherStiffness"), PerCloth->TetherStiffness);
				WriteLegacyWeighted<FChaosClothAssetWeightedValue>(LraNode.Get(), TEXT("TetherScale"), PerCloth->TetherScale);
				WritePlain<bool>(LraNode.Get(), TEXT("bUseGeodesicTethers"), PerCloth->bUseGeodesicDistance);

				// (3) Custom tether generation from TetherEndsMask.
				const FPointWeightMap* const TetherEndsMask = PhysData.FindWeightMap(EWeightMapTargetCommon::TetherEndsMask);
				if (TetherEndsMask)
				{
					// Mirror ChaosCloth's local FClothTetherDataPrivate::KinematicDistanceThreshold
					// (declared as a static const float = 0.1f inside ChaosClothingSimulationCloth.cpp).
					constexpr float KinematicDistanceThreshold = 0.1f;

					TSet<int32> TetherEnds;
					for (int32 Index = 0; Index < TetherEndsMask->Values.Num(); ++Index)
					{
						if (TetherEndsMask->Values[Index] < KinematicDistanceThreshold)
						{
							TetherEnds.Add(Index);
						}
					}

					TSet<int32> AllSimVertices3D;
					const int32 NumSimVertices3D = PhysData.Vertices.Num();
					AllSimVertices3D.Reserve(NumSimVertices3D);
					for (int32 Index = 0; Index < NumSimVertices3D; ++Index)
					{
						AllSimVertices3D.Add(Index);
					}

					auto AddSimVertex3DSelection = [&](const FString& BaseName, const FString& SetName, const TSet<int32>& Indices) -> TSharedPtr<FDataflowNode>
					{
						UDataflowEdNode* const NewEdNode = UE::Dataflow::FEditAssetUtils::AddNewNode(
							Dataflow,
							FVector2D(384.0, 1300.0),
							FName(*BaseName),
							TEXT("FChaosClothAssetSelectionNode_v2"),
							/*FromPin*/ nullptr);
						if (!NewEdNode)
						{
							return nullptr;
						}
						TSharedPtr<FDataflowNode> SelNode = NewEdNode->GetDataflowNode();
						if (!SelNode)
						{
							return nullptr;
						}
						if (FChaosClothAssetConnectableOStringValue* const OutputName =
							GetNodePropertyPtr<FChaosClothAssetConnectableOStringValue>(SelNode.Get(), TEXT("OutputName")))
						{
							OutputName->StringValue = SetName;
						}
						if (FChaosClothAssetNodeSelectionGroup* const Group =
							GetNodePropertyPtr<FChaosClothAssetNodeSelectionGroup>(SelNode.Get(), TEXT("Group")))
						{
							Group->Name = TEXT("SimVertices3D");
						}
						if (TSet<int32>* const IndicesPtr = GetNodePropertyPtr<TSet<int32>>(SelNode.Get(), TEXT("Indices")))
						{
							*IndicesPtr = Indices;
						}
						return SelNode;
					};

					const FString TetherEndsSetName     = TEXT("LegacyTetherEnds");
					const FString AllSimVertsSetName    = TEXT("LegacyAllSimVertices3D");
					TSharedPtr<FDataflowNode> SelTetherEnds = AddSimVertex3DSelection(TEXT("LegacyTetherEnds"),     TetherEndsSetName,  TetherEnds);
					TSharedPtr<FDataflowNode> SelAllSimVerts = AddSimVertex3DSelection(TEXT("LegacyAllSimVertices3D"), AllSimVertsSetName, AllSimVertices3D);

					TSharedPtr<UE::Dataflow::FGraph> Graph = Dataflow->GetDataflow();
					if (Graph && SelTetherEnds && SelAllSimVerts)
					{
						// Splice [SelTetherEnds, SelAllSimVerts] into the Collection chain immediately
						// upstream of LRA_v2 so the named selections are written onto the cloth
						// collection before LRA evaluates.
						FDataflowInput* const LraCollectionInput = LraNode->FindInput(FName(TEXT("Collection")));
						if (LraCollectionInput)
						{
							const FDataflowOutput* const ConnectedFromOutput = LraCollectionInput->GetConnection();
							TSet<FGuid> NodesToRefresh;
							NodesToRefresh.Add(LraNode->GetGuid());
							NodesToRefresh.Add(SelTetherEnds->GetGuid());
							NodesToRefresh.Add(SelAllSimVerts->GetGuid());

							Dataflow->Modify();

							// Cache the upstream output we're about to replace, then disconnect.
							FDataflowOutput* MutableUpstreamOutput = nullptr;
							if (ConnectedFromOutput)
							{
								FDataflowNode* const UpstreamNode = const_cast<FDataflowNode*>(ConnectedFromOutput->GetOwningNode());
								if (UpstreamNode)
								{
									MutableUpstreamOutput = UpstreamNode->FindOutput(ConnectedFromOutput->GetName());
									NodesToRefresh.Add(UpstreamNode->GetGuid());
								}
							}
							Graph->ClearConnections(LraCollectionInput);

							// Chain: UpstreamOutput -> SelTetherEnds.Collection -> SelAllSimVerts.Collection -> LraCollectionInput.
							FDataflowInput* const  Sel1Input  = SelTetherEnds->FindInput(FName(TEXT("Collection")));
							FDataflowOutput* const Sel1Output = SelTetherEnds->FindOutput(FName(TEXT("Collection")));
							FDataflowInput* const  Sel2Input  = SelAllSimVerts->FindInput(FName(TEXT("Collection")));
							FDataflowOutput* const Sel2Output = SelAllSimVerts->FindOutput(FName(TEXT("Collection")));

							if (MutableUpstreamOutput && Sel1Input)
							{
								Graph->Connect(*MutableUpstreamOutput, *Sel1Input);
							}
							if (Sel1Output && Sel2Input)
							{
								Graph->Connect(*Sel1Output, *Sel2Input);
							}
							if (Sel2Output)
							{
								Graph->Connect(*Sel2Output, *LraCollectionInput);
							}

							// Wire the SelectionNode OutputName.StringValue output pins into LRA_v2's
							// CustomTetherData[0] string input pins. This is independent of the
							// Collection chain wiring.
							FDataflowOutput* const Sel1NameOut = SelTetherEnds->FindOutput(FName(TEXT("OutputName.StringValue")));
							FDataflowOutput* const Sel2NameOut = SelAllSimVerts->FindOutput(FName(TEXT("OutputName.StringValue")));
							FDataflowInput* const LraCustomFixed = LraNode->FindInput(FName(TEXT("CustomTetherData[0].CustomFixedEndSet.StringValue")));
							FDataflowInput* const LraCustomDynamic = LraNode->FindInput(FName(TEXT("CustomTetherData[0].CustomDynamicEndSet.StringValue")));
							if (Sel1NameOut && LraCustomFixed)
							{
								Graph->Connect(*Sel1NameOut, *LraCustomFixed);
							}
							if (Sel2NameOut && LraCustomDynamic)
							{
								Graph->Connect(*Sel2NameOut, *LraCustomDynamic);
							}

							// Activate custom tether generation.
							WritePlain<bool>(LraNode.Get(), TEXT("bEnableCustomTetherGeneration"), true);

							for (const FGuid& NodeGuid : NodesToRefresh)
							{
								Dataflow->RefreshEdNodeByGuid(NodeGuid);
							}
						}
					}
				}
			}
		}

		// =============================================================================================
		// Step 7: Apply UChaosClothSharedSimConfig (Bucket A solver counts + Bucket B XPBD routing).
		// Bucket D (bUseLocalSpaceSimulation warning) is TODO.
		// =============================================================================================
		if (Shared)
		{
			using namespace Private;
			if (const TSharedPtr<FDataflowNode> N = FindNodeByType<FChaosClothAssetSimulationSolverConfigNode>(Dataflow))
			{
				WritePlain<int32>(N.Get(), TEXT("NumIterations"), Shared->IterationCount);
				WritePlain<int32>(N.Get(), TEXT("MaxNumIterations"), Shared->MaxIterationCount);
				WriteToImported<FChaosClothAssetImportedIntValue, int32>(N.Get(), TEXT("NumSubstepsImported"), Shared->SubdivisionCount);
			}

			// Bucket B: legacy UChaosClothSharedSimConfig::bUseXPBDConstraints is solver-wide and
			// applies uniformly to stretch and bending. The new system splits the solver choice per
			// constraint node, so route the same toggle to both Stretch and Bending SolverType.
			const EChaosClothAssetConstraintSolverType SolverType = Shared->bUseXPBDConstraints
				? EChaosClothAssetConstraintSolverType::XPBD
				: EChaosClothAssetConstraintSolverType::PBD;
			if (const TSharedPtr<FDataflowNode> N = FindNodeByType<FChaosClothAssetSimulationStretchConfigNode>(Dataflow))
			{
				WritePlain<EChaosClothAssetConstraintSolverType>(N.Get(), TEXT("SolverType"), SolverType);
			}
			if (const TSharedPtr<FDataflowNode> N = FindNodeByType<FChaosClothAssetSimulationBendingConfigNode>(Dataflow))
			{
				WritePlain<EChaosClothAssetConstraintSolverType>(N.Get(), TEXT("SolverType"), SolverType);
			}
		}

		// =============================================================================================
		// Step 8: Propagate PhysicsAsset and ReferenceBone (Bucket A).
		// These were previously written by ClothingAssetImportNode::Evaluate directly onto the cloth
		// collection. Moved into the converter so users can edit them on dedicated, hand-authored
		// nodes (SetPhysicsAsset + ReferenceBone) just like a from-scratch ChaosClothAsset.
		// =============================================================================================
		if (const TSharedPtr<FDataflowNode> N = Private::FindNodeByType<FChaosClothAssetSetPhysicsAssetNode>(Dataflow))
		{
			if (TObjectPtr<UPhysicsAsset>* const P = Private::GetNodePropertyPtr<TObjectPtr<UPhysicsAsset>>(N.Get(), TEXT("PhysicsAsset")))
			{
				*P = SourceAsset->PhysicsAsset;
			}
		}

		// ReferenceBone: legacy stores an int32 index into the owning SkeletalMesh's reference
		// skeleton; the new ReferenceBone node holds the bone by name. Resolve at convert time.
		// Reuses the OwningMesh captured during Step 2's geometry import.
		if (OwningMesh)
		{
			const FReferenceSkeleton& RefSkeleton = OwningMesh->GetRefSkeleton();
			if (RefSkeleton.IsValidIndex(SourceAsset->ReferenceBoneIndex))
			{
				const FName ReferenceBoneName = RefSkeleton.GetBoneName(SourceAsset->ReferenceBoneIndex);
				if (const TSharedPtr<FDataflowNode> N = Private::FindNodeByType<FChaosClothAssetReferenceBoneNode>(Dataflow))
				{
					if (FChaosClothAssetReferenceBoneSelection* const Ref =
						Private::GetNodePropertyPtr<FChaosClothAssetReferenceBoneSelection>(N.Get(), TEXT("ReferenceBone")))
					{
						Ref->Name = ReferenceBoneName;
					}
				}
			}
		}

		// =============================================================================================
		// Step 9: Mirror legacy UseLegacyConfig disable-on-missing-mask behavior. The legacy sim
		// runtime sets UseLegacyConfig=true on the property collection, which causes constraint
		// solvers to disable themselves when their required per-vertex weight map is absent. The
		// new ChaosClothAsset path does not set that flag, so the equivalent here is to disable
		// (bActive=false) the Sim* config nodes whose required masks are missing on the legacy
		// source asset. Tether-related nodes (LRA_v2) are intentionally NOT touched here — tether
		// configuration is deferred per the design discussion (task #12).
		// =============================================================================================
		{
			using namespace Private;
			const bool bHasMaxDistance        = PhysData.FindWeightMap(EWeightMapTargetCommon::MaxDistance) != nullptr;
			const bool bHasBackstopDistance   = PhysData.FindWeightMap(EWeightMapTargetCommon::BackstopDistance) != nullptr;
			const bool bHasBackstopRadius     = PhysData.FindWeightMap(EWeightMapTargetCommon::BackstopRadius) != nullptr;
			const bool bHasAnimDriveStiffness = PhysData.FindWeightMap(EWeightMapTargetCommon::AnimDriveStiffness) != nullptr;

			if (!bHasMaxDistance)
			{
				if (const TSharedPtr<FDataflowNode> N = FindNodeByType<FChaosClothAssetSimulationMaxDistanceConfigNode>(Dataflow))
				{
					WritePlain<bool>(N.Get(), TEXT("bActive"), false);
				}
			}
			// Backstop needs both the distance and radius masks; if either is missing the constraint
			// is meaningless and the legacy runtime would silently no-op it.
			if (!bHasBackstopDistance || !bHasBackstopRadius)
			{
				if (const TSharedPtr<FDataflowNode> N = FindNodeByType<FChaosClothAssetSimulationBackstopConfigNode>(Dataflow))
				{
					WritePlain<bool>(N.Get(), TEXT("bActive"), false);
				}
			}
			if (!bHasAnimDriveStiffness)
			{
				if (const TSharedPtr<FDataflowNode> N = FindNodeByType<FChaosClothAssetSimulationAnimDriveConfigNode>(Dataflow))
				{
					WritePlain<bool>(N.Get(), TEXT("bActive"), false);
				}
			}
		}

		// =============================================================================================
		// Step 10: Bucket D warnings. Legacy properties that have no clean remap onto the new system
		// and would silently change effective behavior if ignored. Emit a single Warning per item so
		// the converter operator sees the divergence in the output log.
		// =============================================================================================
		if (PerCloth)
		{
			if (PerCloth->VolumeStiffness != 0.f)
			{
				UE_LOG(LogChaosClothAssetLegacyConverter, Warning,
					TEXT("Legacy UChaosClothConfig::VolumeStiffness=%f is non-default but has no equivalent in the new ChaosClothAsset; behavior will differ."),
					PerCloth->VolumeStiffness);
			}
			if (PerCloth->ShapeTargetStiffness != 0.f)
			{
				UE_LOG(LogChaosClothAssetLegacyConverter, Warning,
					TEXT("Legacy UChaosClothConfig::ShapeTargetStiffness=%f is non-default but has no equivalent in the new ChaosClothAsset; behavior will differ."),
					PerCloth->ShapeTargetStiffness);
			}
			if (PerCloth->bUseTetrahedralConstraints)
			{
				UE_LOG(LogChaosClothAssetLegacyConverter, Warning,
					TEXT("Legacy UChaosClothConfig::bUseTetrahedralConstraints=true has no equivalent in the new ChaosClothAsset; tetrahedral constraints will not be applied."));
			}
			if (PerCloth->bUseThinShellVolumeConstraints)
			{
				UE_LOG(LogChaosClothAssetLegacyConverter, Warning,
					TEXT("Legacy UChaosClothConfig::bUseThinShellVolumeConstraints=true has no equivalent in the new ChaosClothAsset; thin-shell volume constraints will not be applied."));
			}
			if (PerCloth->bUseContinuousCollisionDetection)
			{
				UE_LOG(LogChaosClothAssetLegacyConverter, Warning,
					TEXT("Legacy UChaosClothConfig::bUseContinuousCollisionDetection=true has no equivalent in the new ChaosClothAsset; use SimulationCollisionConfig::bUseCCD on the converted asset instead."));
			}
		}
		if (Shared && !Shared->bUseLocalSpaceSimulation)
		{
			UE_LOG(LogChaosClothAssetLegacyConverter, Warning,
				TEXT("Legacy UChaosClothSharedSimConfig::bUseLocalSpaceSimulation=false is unsupported in the new ChaosClothAsset (local-space simulation is always enabled); converted asset will use local-space, which may cause jitter behavior to differ for distant-from-origin characters."));
		}

		// =============================================================================================
		// Step 11: Force evaluation of the embedded Dataflow so the cloth collections are baked from
		// the converted graph immediately, without requiring the user to open the asset. The terminal
		// node name is whatever the template configured on FDataflowInstance (typically
		// "ClothAssetTerminal"). The evaluator's SetAssetValue() writes the result back onto the
		// UChaosClothAsset (populates ClothCollections + render data via the terminal node's asset
		// setter). We do not save the package here — that is the caller's responsibility.
		// =============================================================================================
		const FName TerminalName = NewClothAsset->GetDataflowInstance().GetDataflowTerminal();
		UDataflowBlueprintLibrary::EvaluateTerminalNodeByName(Dataflow, TerminalName, NewClothAsset);

		if (UPackage* const AssetPackage = NewClothAsset->GetPackage())
		{
			AssetPackage->MarkPackageDirty();
		}

		return Result;
	}
}

#undef LOCTEXT_NAMESPACE
