// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "K2Node.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicK2NodeUtils.h"

#include "K2Node_SubsonicParameterNodeBase.generated.h"

class FBlueprintActionDatabaseRegistrar;
class FCompilerResultsLog;
class FKismetCompilerContext;
class UEdGraph;
class UEdGraphPin;
class UK2Node_CallFunction;

namespace UE::Subsonic::Editor
{
	// Shared implementation for the Subsonic K2 nodes that call into a USubsonicEventCollectionExecutor
	// with a payload of named parameters.
	//
	// Two operational modes, driven by the InterfaceCollection property:
	// - InterfaceCollection set: one strongly-typed pin per opted-in parameter, chosen from the
	//   parameter surface the derived node exposes.
	// - InterfaceCollection null: a single FSubsonicParameterStore input pin carries the whole payload,
	//   for cases where the store is assembled at runtime.
	//
	// The property is seeded automatically when the node is first placed by tracing back from the
	// Target pin to find a Collection literal upstream. After placement the property is owned by the
	// user; clearing it forces the unresolved layout and picking any asset forces the per-parameter
	// layout from that Collection.
	UCLASS(Abstract)
	class UK2Node_SubsonicParameterNodeBase : public UK2Node
	{
		GENERATED_BODY()

	public:
#if WITH_EDITORONLY_DATA
		// Collection that drives the per-parameter pin UI. When null, the node exposes a single
		// parameter-store pin instead.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (DisplayName = "Interface Collection"))
		TObjectPtr<USubsonicEventCollection> InterfaceCollection;

		// Names of parameters the user has opted into as per-parameter pins. Order is preserved,
		// defining pin order on the node.
		UPROPERTY()
		TArray<FName> ActiveParameterPinNames;
#endif // WITH_EDITORONLY_DATA

		//~ Begin UEdGraphNode Interface
		virtual void AllocateDefaultPins() override;
		virtual void AutowireNewNode(UEdGraphPin* FromPin) override;
		virtual bool CanSplitPin(const UEdGraphPin* Pin) const override;
		virtual void ExpandNode(FKismetCompilerContext& CompilerContext, UEdGraph* SourceGraph) override;
		virtual FSlateIcon GetIconAndTint(FLinearColor& OutColor) const override;
		virtual void PostPlacedNewNode() override;
		//~ End UEdGraphNode Interface

		//~ Begin UObject Interface
		virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
		//~ End UObject Interface

		//~ Begin UK2Node Interface
		virtual void EarlyValidation(FCompilerResultsLog& MessageLog) const override;
		virtual void GetMenuActions(FBlueprintActionDatabaseRegistrar& ActionRegistrar) const override;
		virtual bool IsNodeSafeToIgnore() const override { return true; }
		virtual void PreloadRequiredAssets() override;
		virtual void ReallocatePinsDuringReconstruction(TArray<UEdGraphPin*>& OldPins) override;
		virtual bool ShouldShowNodeProperties() const override { return true; }
		//~ End UK2Node Interface

		// Exposes every not-yet-exposed parameter as a pin.
		void AddAllParameterPins();

		// Exposes ParameterName as a pin. No-op unless it is part of the current parameter surface and
		// not already exposed.
		void AddParameterPin(FName ParameterName);

		// Whether the node's pins diverge from the current parameter surface, with a reason describing
		// the first divergence found. Never stale in the unresolved layout.
		FPinSignatureDiagnostic DiagnosePinSignature() const;

		// Pin accessors.
		UEdGraphPin* GetFailedPin() const;
		UEdGraphPin* GetParametersPin() const;
		UEdGraphPin* GetSucceededPin() const;
		UEdGraphPin* GetTargetPin() const;

		// The parameter surface the node exposes as pins, sorted by name. Empty when no surface
		// resolves.
		const TArray<FSubsonicParameterSignature>& GetResolvedParameters() const;

		// Parameters on the current surface that are not yet exposed as pins.
		TArray<FSubsonicParameterSignature> GetSelectableParameterSignatures() const;

		// Whether a parameter surface resolves, so per-parameter pins can be offered.
		virtual bool HasParameterSurface() const;

		// Whether an Interface Collection is bound.
		bool IsCollectionResolved() const;

		// Shifts ParameterName's pin by Delta positions, clamped to the pin list bounds.
		void MoveParameterPin(FName ParameterName, int32 Delta);

		// Drops exposed parameters the current surface no longer defines.
		void PruneInvalidActiveParameters();

		// Regenerates the node's pins from the current parameter surface, breaking connections to any
		// pin whose parameter was removed or whose type changed.
		void RebuildNode();

		// Re-derives the Interface Collection from the graph, then regenerates the node's pins from it.
		// Leaves the Collection as-is when the graph resolves nothing.
		void RefreshInterfaceCollection();

		// Removes ParameterName's pin.
		void RemoveParameterPin(FName ParameterName);

		// The Collection reachable by tracing back from the Target pin, or null if none resolves.
		USubsonicEventCollection* ResolveCollectionFromGraph() const;

		// Human-readable description of where the parameter surface comes from, used in diagnostics.
		virtual FText GetParameterSourceDescription() const PURE_VIRTUAL(UK2Node_SubsonicParameterNodeBase::GetParameterSourceDescription, return FText::GetEmpty(););

		// Node name used to prefix compiler messages.
		virtual FText GetNodeDisplayLabel() const PURE_VIRTUAL(UK2Node_SubsonicParameterNodeBase::GetNodeDisplayLabel, return FText::GetEmpty(););

	protected:
		virtual void BindExpansionArguments(FKismetCompilerContext& CompilerContext, UK2Node_CallFunction& CallNode) PURE_VIRTUAL(UK2Node_SubsonicParameterNodeBase::BindExpansionArguments, );
		virtual TArray<FSubsonicParameterSignature> ComputeResolvedParameters() const PURE_VIRTUAL(UK2Node_SubsonicParameterNodeBase::ComputeResolvedParameters, return { };);
		virtual void CreateNodeSpecificPins() { }
		virtual void CreateUnresolvedLayoutPins() PURE_VIRTUAL(UK2Node_SubsonicParameterNodeBase::CreateUnresolvedLayoutPins, );
		virtual FPinSignatureDiagnostic DiagnoseParameterSource() const { return FPinSignatureDiagnostic { }; }
		virtual const UFunction* GetExpansionFunction() const PURE_VIRTUAL(UK2Node_SubsonicParameterNodeBase::GetExpansionFunction, return nullptr;);
		virtual FText GetTargetPinTooltip() const PURE_VIRTUAL(UK2Node_SubsonicParameterNodeBase::GetTargetPinTooltip, return FText::GetEmpty(););
		virtual void OnInterfaceCollectionRefreshed() { }
		virtual void OnInterfaceCollectionReplaced() { }
		virtual void OnParameterPinsChanged() { }
		virtual bool ShouldEmitParameterPin(const UEdGraphPin& Pin) const;
		virtual void ValidateNodeSpecific(FCompilerResultsLog& /*MessageLog*/) const { }

		void InvalidateParameterCaches();
		void MarkBlueprintModified();
		void ReconstructWithoutOrphanPins();

	private:
		void BreakLinksOnStaleParameterPins();
		void CreateParameterPins();
		void SeedInterfaceCollectionFromGraph();

		mutable TArray<FSubsonicParameterSignature> CachedParameterSignatures;
		mutable uint64 CachedParameterSignaturesFrame = TNumericLimits<uint64>::Max();

		mutable TWeakObjectPtr<USubsonicEventCollection> CachedGraphCollection;
		mutable uint64 CachedGraphCollectionFrame = TNumericLimits<uint64>::Max();
	};
} // namespace UE::Subsonic::Editor
