// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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
	/**
	 * Shared implementation for the Subsonic K2 nodes that call a USubsonicEventCollectionExecutor
	 * with a payload of named parameters. The raw executor entry points take a whole parameter
	 * store, which is a poor authoring surface; these nodes resolve a bound collection and offer
	 * one strongly-typed pin per parameter instead.
	 *
	 * Two layouts, selected by InterfaceCollection. Set: one pin per opted-in parameter. Null: a
	 * single store pin carrying the whole payload, for a store assembled at runtime. The property
	 * is seeded on placement by tracing back from the Target pin for a Collection literal, then
	 * belongs to the user -- clearing it forces the unresolved layout, picking an asset forces the
	 * per-parameter one; editing it empties the opt-in list, so swapping Collections discards every
	 * per-parameter pin.
	 *
	 * Each subclass defines its own parameter surface and the scope rule behind it.
	 *
	 * Pins are opt-in and ordered, and that order is emitted order. Pin names are encoded so a
	 * per-parameter pin is distinguishable from every other pin, and the decoder deliberately
	 * returns None for a split-struct sub-pin so a split pin is not mistaken for its own parameter.
	 *
	 * Staleness. The collection is an asset that changes underneath a placed node, so the node
	 * diagnoses divergence between its pins and the current surface, prunes opt-ins the surface no
	 * longer defines, and breaks links on retyped pins. Reconstruction goes through the no-orphan
	 * path so a removed parameter's pin disappears rather than lingering.
	 *
	 * Expansion spawns one intermediate call node and appends the per-parameter pins
	 * ShouldEmitParameterPin admits as variadic (Name, Value) argument pairs, which the CustomThunk
	 * reads off the script stack. The default admits only user-set pins, so an untouched pin's
	 * authored default stands; a node writing a persistent store admits all of them. It does NOT
	 * re-resolve the collection: the pin set is already shape-correct from edit time, so a node
	 * compiles to what it visibly shows.
	 */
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
