// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAFLayerStack_EditorData.h"
#include "AnimGraphUncookedOnlyUtils.h"
#include "BindingPropertyUtils.h"
#include "BindableValue/UAFBindableTypes.h"
#include "Editor.h"
#include "Misc/TransactionObjectEvent.h"
#include "ScopedTransaction.h"
#include "UAFLayerStack.h"
#include "Compilation/AnimNextGetGraphCompileContext.h"
#include "Entries/AnimNextAnimationGraphEntry.h"
#include "Entries/AnimNextSharedVariablesEntry.h"
#include "Entries/AnimNextVariableEntry.h"
#include "Graph/AnimNextAnimationGraphSchema.h"
#include "Graph/RigUnit_AnimNextGraphRoot.h"
#include "Layers/UAFBaseLayer.h"
#include "Layers/UAFLayer.h"
#include "Layers/UAFLayerAssetProvider.h"
#include "Layers/UAFLayerBlendProviderBase.h"
#include "Layers/UAFLayerContentProviderBase.h"
#include "Layers/UAFLayerDefaultBlendProvider.h"
#include "Workspace/UAFLayerStackWorkspaceAssetUserData.h"
#include "AnimNodes/UAFLayerStackAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescUpgrade.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasParameterBindings.h"
#include "UAFCompilationScope.h"

#define LOCTEXT_NAMESPACE "UUAFLayerStack_EditorData"

UUAFLayerStack_EditorData::UUAFLayerStack_EditorData()
{
	if (GEditor)
	{
		GEditor->RegisterForUndo(this);
	}
}

UUAFLayerStack_EditorData::~UUAFLayerStack_EditorData()
{
	if (GEditor)
	{
		GEditor->UnregisterForUndo(this);
	}
}

bool UUAFLayerStack_EditorData::MatchesContext(const FTransactionContext& InContext, const TArray<TPair<UObject*, FTransactionObjectEvent>>& TransactionObjectContexts) const
{
	// Every layer stack editor data listens to the undo buffer, so without this filter an undo on any asset would
	// refresh and recompile every layer stack alive, and reach editor data that no asset owns
	const UObject* Asset = GetOuter();
	for (const TPair<UObject*, FTransactionObjectEvent>& ObjectContext : TransactionObjectContexts)
	{
		const UObject* Object = ObjectContext.Key;
		if (Object != nullptr && (Object == Asset || Object->IsInOuter(Asset)))
		{
			return true;
		}
	}
	return false;
}

void UUAFLayerStack_EditorData::PostUndo(bool bSuccess)
{
	if (bSuccess)
	{
		BroadcastLayerStackChanged(EAnimNextEditorDataNotifType::UndoRedo);
	}
}

void UUAFLayerStack_EditorData::PostRedo(bool bSuccess)
{
	PostUndo(bSuccess);
}

void UUAFLayerStack_EditorData::PostLoad()
{
	Super::PostLoad();

	// StackModifiers is a UPROPERTY of a UObject, so PostLoad covers loading for this container.
	UE::UAF::UpgradeModifierList(StackModifiers);
}

void UUAFLayerStack_EditorData::GenerateTraitBasedGraph(const FRigVMCompileSettings& InSettings, FAnimNextGetGraphCompileContext& OutCompileContext, TNotNull<UUAFLayerStack*> LayerStack)
{
	CreatedGraph = nullptr;

	if (!ShouldCreateTraitData())
	{
		return;
	}

	// In TraitAndAnimNode mode the AnimNode data applies the stack modifiers, so only TraitOnly loses them.
	if (!StackModifiers.IsEmpty() && !ShouldCreateAnimNodeData())
	{
		InSettings.ReportWarning(TEXT("Stack modifiers are only supported for AnimNode data and will not be applied to the trait-based graph."));
	}
	
	// Create procedural RigVM Graph to host our layer content and blend logic 
	URigVMGraph* Graph = NewObject<URigVMGraph>(this, NAME_None, RF_Transient);
	Graph->SetSchemaClass(UAnimNextAnimationGraphSchema::StaticClass());

	// Create Controller to manipulate the created graph
	UAnimNextController* Controller = CastChecked<UAnimNextController>(RigVMClient.GetOrCreateController(Graph));

	// Setup basic graph so we can add our custom trait stacks
	UE::UAF::UncookedOnly::FAnimGraphUtils::SetupAnimGraph(FRigUnit_AnimNextGraphRoot::DefaultEntryPoint, Controller, false);

	if (Controller->GetGraph()->GetNodes().Num() != 1)
	{
		InSettings.ReportError(TEXT("Failed to setup UAFAnimGraph - Expected singular FRigUnit_AnimNextGraphRoot node"));
		return;
	}

	URigVMNode* EntryNode = Controller->GetGraph()->GetNodes()[0];
	URigVMPin* GraphResultPin = EntryNode->FindPin(GET_MEMBER_NAME_STRING_CHECKED(FRigUnit_AnimNextGraphRoot, Result));
		
	UE::UAF::Layering::FLayerTraitCreationContext LayerCreationContext(InSettings);
	LayerCreationContext.LayerStack = LayerStack; 
	LayerCreationContext.LastNodeLocation = FVector2D::ZeroVector;
	LayerCreationContext.GraphController = Controller;

	URigVMPin* LayerOutputPin = nullptr;
	const TArray<TObjectPtr<UUAFLayer>> AllLayers = GetAllLayers();
	for (UUAFLayer* LayerToCreate : AllLayers)
	{
		if (!LayerToCreate || LayerToCreate->GetLayerState() == EUAFLayerState::Disabled)
		{
			continue;
		}
			
		LayerOutputPin = LayerToCreate->CreateLayerGraphContentTraits(LayerCreationContext);
		if (LayerOutputPin == nullptr)
		{
			InSettings.ReportErrorf(TEXT("Failed to create Layer with name [%s]"), *LayerToCreate->GetLayerName().ToString());
			return;
		}
			
		LayerCreationContext.LayerInputs[0] = LayerOutputPin;
	}

	// adjust location of results node 
	LayerCreationContext.LastNodeLocation += FVector2D(500.0f, 0.0f);
	Controller->SetNodePosition(EntryNode, LayerCreationContext.LastNodeLocation, false);

	// Link the final output to the graph result 
	const bool bLinkedResultNode = Controller->AddLink(LayerOutputPin, GraphResultPin, false);
	if (!bLinkedResultNode)
	{
		InSettings.ReportError(TEXT("Failed to link final Layer and Graph Output pin"));
		return;
	}

	CreatedGraph = Graph;
	OutCompileContext.GetMutableProgrammaticGraphs().Add(Graph);
}

void UUAFLayerStack_EditorData::GenerateAnimNodeData(const FRigVMCompileSettings& InSettings, TNotNull<UUAFLayerStack*> LayerStack)
{
	LayerStack->AnimNodeLayerConfig.Reset();
	LayerStack->IncrementCompileCounter();

	if (!ShouldCreateAnimNodeData())
	{
		return;
	}
	
	UE::UAF::Layering::FLayerAnimNodeCreationContext LayerCreationContext(InSettings);
	LayerCreationContext.LayerStack = LayerStack;
	LayerCreationContext.Layer = BaseLayer;
	LayerCreationContext.LayerIndex = 0;

	if (!BaseLayer)
	{
		InSettings.ReportError(TEXT("Layer stack has no base layer - cannot produce meaningful anim node data"));
		return;
	}

	if (!BaseLayer->CreateLayerContentAnimNodeDesc(LayerCreationContext, LayerStack->AnimNodeLayerConfig.BaseNodeDesc))
	{
		return;
	}
	LayerStack->AnimNodeLayerConfig.BaseLayerName = BaseLayer->GetLayerName();

	for (TObjectPtr<UUAFLayer>& Layer : Layers)
	{
		if (!Layer || Layer->GetLayerState() == EUAFLayerState::Disabled)
		{
			continue;
		}
		
		LayerCreationContext.Layer = Layer;
		// The base layer takes index 0
		LayerCreationContext.LayerIndex = LayerStack->AnimNodeLayerConfig.LayerNodeDescs.Num() + 1;
		TInstancedStruct<UE::UAF::Layering::FUAFDefaultLayerNodeDesc> LayerDesc;
		if (Layer->CreateLayerAnimNodeDesc(LayerCreationContext, LayerDesc))
		{
			LayerStack->AnimNodeLayerConfig.LayerNodeDescs.Add(MoveTemp(LayerDesc));
		}
	}

	LayerStack->AnimNodeLayerConfig.BuildStackModifiers(StackModifiers);
}

void UUAFLayerStack_EditorData::OnPreCompileAsset(FRigVMCompileSettings& InSettings)
{
	Super::OnPreCompileAsset(InSettings);

	FCompilerResultsLog& Log = UE::UAF::UncookedOnly::FCompilationScope::GetLogForObject(GetOuter());

	// Pick up Parameter variables added, removed or retyped on the assets the layers play since the layers were last edited.
	for (const TObjectPtr<UUAFLayer>& Layer : GetAllLayers())
	{
		if (UUAFLayer* LayerObject = Layer.Get())
		{
			TArray<FName> DroppedBindings;
			UE::UAF::RefreshParameterBindingsIn(*LayerObject, &DroppedBindings);

			for (const FName DroppedBinding : DroppedBindings)
			{
				const FText Message = FText::Format(LOCTEXT("DroppedParameterBinding", "@@ lost its binding for parameter '{0}', because the parameter changed on the asset the layer plays."), FText::FromName(DroppedBinding));
				Log.Warning(*Message.ToString(), LayerObject);
			}
		}
	}

	// Refresh only the stack modifiers, because a walk of this whole object would also reach the descs of its base class.
	TArray<FName> DroppedBindings;
	bool bModifiedStackModifiers = false;
	for (TInstancedStruct<UE::UAF::FUAFModifierAnimNodeDesc>& StackModifier : StackModifiers)
	{
		if (!StackModifier.IsValid())
		{
			continue;
		}

		// Refresh a copy, so Modify runs before this object changes.
		TInstancedStruct<UE::UAF::FUAFModifierAnimNodeDesc> RefreshedModifier = StackModifier;
		if (UE::UAF::RefreshParameterBindingsForCompile(RefreshedModifier.GetMutable(), &DroppedBindings))
		{
			if (!bModifiedStackModifiers)
			{
				Modify();
				bModifiedStackModifiers = true;
			}
			StackModifier = MoveTemp(RefreshedModifier);
		}
	}

	for (const FName DroppedBinding : DroppedBindings)
	{
		const FText Message = FText::Format(LOCTEXT("DroppedStackModifierParameterBinding", "@@ lost its stack modifier binding for parameter '{0}', because the parameter changed on the referenced asset."), FText::FromName(DroppedBinding));
		Log.Warning(*Message.ToString(), this);
	}
}

bool UUAFLayerStack_EditorData::IsStackModifierPropertyPath(const FString& InPropertyPath)
{
	static const FString StackModifiersPropertyString = GET_MEMBER_NAME_STRING_CHECKED(UUAFLayerStack_EditorData, StackModifiers);
	if (!InPropertyPath.StartsWith(StackModifiersPropertyString, ESearchCase::CaseSensitive))
	{
		return false;
	}

	// The match must end at the property name, so a longer name that starts with it does not count.
	const int32 NameLength = StackModifiersPropertyString.Len();
	return InPropertyPath.Len() == NameLength || InPropertyPath[NameLength] == TEXT('[') || InPropertyPath[NameLength] == TEXT('.');
}

void UUAFLayerStack_EditorData::ForEachBindingProperty(const UStruct* InMatchType, UE::UAF::UncookedOnly::FBindableVisitor InVisitor) const
{
	Super::ForEachBindingProperty(InMatchType, InVisitor);

	// Traverses layer models for contained bindables
	for (const UUAFLayer* Layer : GetAllLayers())
	{
		if (Layer != nullptr)
		{
			UE::UAF::UncookedOnly::BindingPropertyUtils::Visit(*Layer, InMatchType, InVisitor, Layer);
		}
	}

	if (!StackModifiers.IsEmpty())
	{
		// The walk starts at this object, so its sites carry the full path that MutateBindableAtSite resolves.
		// Base class members are reported by Super, so only sites under StackModifiers pass.
		UE::UAF::UncookedOnly::BindingPropertyUtils::Visit(*this, InMatchType,
			[&InVisitor](const void* NodeMemory, const UE::UAF::UncookedOnly::FUAFBindingSite& Site)
			{
				if (IsStackModifierPropertyPath(Site.PropertyPath))
				{
					InVisitor(NodeMemory, Site);
				}
			},
			this);
	}
}

bool UUAFLayerStack_EditorData::MutateBindableAtSite(const UE::UAF::UncookedOnly::FUAFBindingSite& InSite, TFunctionRef<void(FBindableValueBase*)> InMutate, bool bSetupUndoRedo)
{
	// Base owns RigVM-pin bindings; only non-base sites fall through to the live UUAFLayer and StackModifiers containers.
	if (Super::MutateBindableAtSite(InSite, InMutate, bSetupUndoRedo))
	{
		return true;
	}

	if (UUAFLayer* Layer = const_cast<UUAFLayer*>(Cast<UUAFLayer>(InSite.GetOwningObject())))
	{
		if (FBindableValueBase* Bindable = UE::UAF::UncookedOnly::BindingPropertyUtils::ResolvePathToBindable(Layer, Layer->GetClass(), InSite.PropertyPath))
		{
			if (bSetupUndoRedo)
			{
				Layer->Modify();
			}

			InMutate(Bindable);
			return true;
		}
	}
	else if (InSite.GetOwningObject() == this && IsStackModifierPropertyPath(InSite.PropertyPath))
	{
		if (FBindableValueBase* Bindable = UE::UAF::UncookedOnly::BindingPropertyUtils::ResolvePathToBindable(this, GetClass(), InSite.PropertyPath))
		{
			if (bSetupUndoRedo)
			{
				Modify();
			}

			InMutate(Bindable);

			// Stack modifier bindings live in the compiled anim node data, so the stack has to recompile.
			BroadcastLayerStackChanged(EAnimNextEditorDataNotifType::PropertyChanged, false);
			return true;
		}
	}

	return false;
}

bool UUAFLayerStack_EditorData::MutateOutputBindableAtSite(const UE::UAF::UncookedOnly::FUAFBindingSite& InSite, TFunctionRef<void(FBindableOutputBase*)> InMutate, bool bSetupUndoRedo)
{
	if (Super::MutateOutputBindableAtSite(InSite, InMutate, bSetupUndoRedo))
	{
		return true;
	}

	if (InSite.GetOwningObject() != this || !IsStackModifierPropertyPath(InSite.PropertyPath))
	{
		return false;
	}

	FBindableOutputBase* Output = UE::UAF::UncookedOnly::BindingPropertyUtils::ResolvePathToOutputBindable(this, GetClass(), InSite.PropertyPath);
	if (Output == nullptr)
	{
		return false;
	}

	if (bSetupUndoRedo)
	{
		Modify();
	}

	InMutate(Output);

	// Stack modifier bindings live in the compiled anim node data, so the stack has to recompile.
	BroadcastLayerStackChanged(EAnimNextEditorDataNotifType::PropertyChanged, false);
	return true;
}

void UUAFLayerStack_EditorData::OnPreCompileGetProgrammaticGraphs(const FRigVMCompileSettings& InSettings, FAnimNextGetGraphCompileContext& OutCompileContext)
{
	Super::OnPreCompileGetProgrammaticGraphs(InSettings, OutCompileContext);
	
	if (UUAFLayerStack* LayerStack = UE::UAF::UncookedOnly::FUtils::GetAsset<UUAFLayerStack>(this))
	{
		GenerateTraitBasedGraph(InSettings, OutCompileContext, LayerStack);
		GenerateAnimNodeData(InSettings, LayerStack);
	}
}

void UUAFLayerStack_EditorData::PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent)
{
	// A drag sends an Interactive change every tick, and each change would recompile the stack.
	// The check runs before Super, because Super broadcasts a modification for every change.
	const bool bStackModifiersChange = PropertyChangedEvent.MemberProperty && PropertyChangedEvent.MemberProperty->GetFName() == GetStackModifiersPropertyName();
	if (bStackModifiersChange && PropertyChangedEvent.ChangeType == EPropertyChangeType::Interactive)
	{
		return;
	}

	Super::PostEditChangeChainProperty(PropertyChangedEvent);

	static const FString LayerPropertyString = GET_MEMBER_NAME_STRING_CHECKED(UUAFLayerStack_EditorData, Layers);
	if (PropertyChangedEvent.MemberProperty && PropertyChangedEvent.MemberProperty->GetName() == LayerPropertyString)
	{
		// Check if a new layer got added manually e.g. via the details panel
		if (PropertyChangedEvent.ChangeType == EPropertyChangeType::ValueSet)
		{
			if (PropertyChangedEvent.PropertyChain.GetTail())
			{
				if (const FProperty* const Property = PropertyChangedEvent.PropertyChain.GetTail()->GetValue())
				{
					if (Property->GetName() == LayerPropertyString)
					{
						const int32 ChangedIndex = PropertyChangedEvent.GetArrayIndex(LayerPropertyString);
						if (Layers.IsValidIndex(ChangedIndex) && Layers[ChangedIndex])
						{
							OnLayerAdded(Layers[ChangedIndex].Get());
							return;
						}
					}
				}
			}
		}

		NotifyLayerLayoutChanged();
	}
	else if (bStackModifiersChange)
	{
		// The array and its elements share the property name, so this covers array edits and element replacements such as a new struct type.
		// Super already broadcast the change and recompiled, so only a structural change has to rebuild the UI.
		// An edit inside a modifier, nested arrays included, keeps the inline editor and its focus.
		const FEditPropertyChain::TDoubleLinkedListNode* ChainTail = PropertyChangedEvent.PropertyChain.GetTail();
		const FProperty* ChangedProperty = ChainTail != nullptr ? ChainTail->GetValue() : nullptr;
		if (ChangedProperty != nullptr && ChangedProperty->GetFName() == GetStackModifiersPropertyName())
		{
			NotifyLayerLayoutChanged();
		}
	}
}

int32 UUAFLayerStack_EditorData::AddStackModifier(const TNonNullPtr<const UScriptStruct> ModifierStruct)
{
	if (!ModifierStruct->IsChildOf(UE::UAF::FUAFModifierAnimNodeDesc::StaticStruct()) || ModifierStruct == UE::UAF::FUAFModifierAnimNodeDesc::StaticStruct())
	{
		return INDEX_NONE;
	}

	const FScopedTransaction Transaction(LOCTEXT("AddStackModifierAction", "Add Stack Modifier"));
	Modify();

	const int32 NewIndex = StackModifiers.AddDefaulted();
	StackModifiers[NewIndex].InitializeAsScriptStruct(ModifierStruct);

	BroadcastLayerStackChanged(EAnimNextEditorDataNotifType::PropertyChanged);
	return NewIndex;
}

void UUAFLayerStack_EditorData::RemoveStackModifier(int32 Index)
{
	if (!StackModifiers.IsValidIndex(Index))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("RemoveStackModifierAction", "Remove Stack Modifier"));
	Modify();

	StackModifiers.RemoveAt(Index);

	BroadcastLayerStackChanged(EAnimNextEditorDataNotifType::PropertyChanged);
}

void UUAFLayerStack_EditorData::MoveStackModifierUp(int32 Index)
{
	if (!StackModifiers.IsValidIndex(Index) || Index <= 0)
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("MoveStackModifierUpAction", "Move Stack Modifier Up"));
	Modify();

	StackModifiers.Swap(Index, Index - 1);

	BroadcastLayerStackChanged(EAnimNextEditorDataNotifType::PropertyChanged);
}

void UUAFLayerStack_EditorData::MoveStackModifierDown(int32 Index)
{
	if (!StackModifiers.IsValidIndex(Index) || Index >= StackModifiers.Num() - 1)
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("MoveStackModifierDownAction", "Move Stack Modifier Down"));
	Modify();

	StackModifiers.Swap(Index, Index + 1);

	BroadcastLayerStackChanged(EAnimNextEditorDataNotifType::PropertyChanged);
}

void UUAFLayerStack_EditorData::OnLayerAdded(const TNonNullPtr<UUAFLayer> NewLayer)
{
	NewLayer->RenameLayer(GetUniqueNameForLayer(NewLayer));
	BroadcastLayerStackChanged(EAnimNextEditorDataNotifType::PropertyChanged);
	OnNewLayerAdded.Broadcast(NewLayer.Get());
}

void UUAFLayerStack_EditorData::NotifyLayerLayoutChanged() const
{
	OnLayerLayoutChanged.Broadcast();
}

TArray<TObjectPtr<UUAFLayer>> UUAFLayerStack_EditorData::GetAllLayers() const
{
	TArray<TObjectPtr<UUAFLayer>> AllLayers;
	AllLayers.Add(BaseLayer);
	AllLayers.Append(Layers);
	
	return MoveTemp(AllLayers);
}

UUAFBaseLayer* UUAFLayerStack_EditorData::GetBaseLayer() const
{
	return BaseLayer;
}

void UUAFLayerStack_EditorData::MoveLayerUp(const TNonNullPtr<UUAFLayer> LayerToMove)
{
	const int32 SourceLayerIndex = Layers.Find(LayerToMove);
	if (SourceLayerIndex == INDEX_NONE)
	{
		// error, not a valid layer 
		return;
	}

	if (LayerToMove == BaseLayer)
	{
		// can not move the base layer 
		return;
	}

	if (SourceLayerIndex == 0)
	{
		// can not move this layer up, and it is already the uppermost layer after the base layer
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("MoveLayerUpAction", "Move Layer Up"));
	Modify();
	
	const int32 TargetIndex = SourceLayerIndex - 1;
	Layers.Swap(SourceLayerIndex, TargetIndex);

	BroadcastLayerStackChanged(EAnimNextEditorDataNotifType::PropertyChanged);
}

void UUAFLayerStack_EditorData::MoveLayerDown(const TNonNullPtr<UUAFLayer> LayerToMove)
{
	const int32 SourceLayerIndex = Layers.Find(LayerToMove);
	if (SourceLayerIndex == INDEX_NONE)
	{
		// error, not a valid layer 
		return;
	}

	if (LayerToMove == BaseLayer)
	{
		// cant move base layer 
		return;
	}
	
	if (SourceLayerIndex == Layers.Num() -1)
	{
		// if layer is the last one it makes no sense to move it down. 
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("MoveLayerDownAction", "Move Layer Down"));
	Modify();
	
	const int32 TargetIndex = SourceLayerIndex + 1;
	Layers.Swap(SourceLayerIndex, TargetIndex);

	BroadcastLayerStackChanged(EAnimNextEditorDataNotifType::PropertyChanged);
}

void UUAFLayerStack_EditorData::RemoveLayer(const TNonNullPtr<UUAFLayer> LayerToDelete)
{
	if (LayerToDelete == BaseLayer)
	{
		// not allowed to remove the base layer
		return;
	}
	
	const FScopedTransaction Transaction(LOCTEXT("DeleteLayerAction", "Delete Layer"));
	Modify();
	
	Layers.Remove(LayerToDelete);
	
	BroadcastLayerStackChanged(EAnimNextEditorDataNotifType::PropertyChanged);
}

void UUAFLayerStack_EditorData::SetLayerState(const TNonNullPtr<UUAFLayer> Layer, EUAFLayerState LayerState)
{
	const FScopedTransaction Transaction(LOCTEXT("SetLayerStateAction", "Set Layer State"));
	// Only the layer changes: a record for the editor data would make its PostTransacted and PostEditUndo request further compiles on undo
	Layer->Modify();
	Layer->SetLayerState(LayerState);
	BroadcastModified(EAnimNextEditorDataNotifType::PropertyChanged, this);
}

void UUAFLayerStack_EditorData::SelectLayer(const TObjectPtr<UUAFLayer> Layer) const
{
	OnLayerSelectionChanged.Broadcast(Layer);
}

void UUAFLayerStack_EditorData::ClearSelectedLayer() const
{
	OnLayerSelectionChanged.Broadcast(nullptr);
}

int32 UUAFLayerStack_EditorData::GetIndexForLayer(const TNonNullPtr<UUAFLayer> InLayer, const UE::UAF::Layering::EBaseLayerInclusion IncludeBaseLayer) const 
{
	switch (IncludeBaseLayer)
	{
	case UE::UAF::Layering::EBaseLayerInclusion::Include:
	{
		if (InLayer == BaseLayer)
		{
			return 0;
		}

		const int32 LayerIndex = Layers.Find(InLayer);
		return LayerIndex == INDEX_NONE ? INDEX_NONE : LayerIndex + 1; 
	}
	case UE::UAF::Layering::EBaseLayerInclusion::Exclude:
		return Layers.Find(InLayer);
	default:
		// Unhandled case
		return INDEX_NONE;
	}
}


int32 UUAFLayerStack_EditorData::GetNumLayers(const UE::UAF::Layering::EBaseLayerInclusion IncludeBaseLayer) const
{
	switch (IncludeBaseLayer)
	{
	case UE::UAF::Layering::EBaseLayerInclusion::Include:
		return GetAllLayers().Num();
	case UE::UAF::Layering::EBaseLayerInclusion::Exclude:
		return Layers.Num();
	default:
		// Unhandled case
		return INDEX_NONE;
	}
}

bool UUAFLayerStack_EditorData::IsBaseLayer(const TNonNullPtr<UUAFLayer> InLayer) const
{
	const int32 LayerIndex = GetIndexForLayer(InLayer);
	return LayerIndex == 0;
}

bool UUAFLayerStack_EditorData::IsLastLayer(const TNonNullPtr<UUAFLayer> InLayer) const
{
	const int32 LayerIndex = GetIndexForLayer(InLayer);
	return LayerIndex == GetAllLayers().Num() - 1;
}

bool UUAFLayerStack_EditorData::IsLayerNameValid(const TNonNullPtr<const UUAFLayer> InLayer, const FName NewLayerName) const
{
	// Empty layer names are not allowed 
	if (NewLayerName == NAME_None)
	{
		return false;
	}
	
	// If renaming a specific layer, it is allowed to keep the current name 
	if (InLayer->GetLayerName() == NewLayerName)
	{
		return true;
	}
	
	// Layer names need to be unique within the layer stack 
	for (const UUAFLayer* Layer : GetAllLayers())
	{
		if (!Layer || Layer == InLayer)
		{
			continue;
		}
		
		if (Layer->GetLayerName() == NewLayerName)
		{
			return false;
		}
	}
	return true;
}

FName UUAFLayerStack_EditorData::GetUniqueNameForLayer(const TNonNullPtr<UUAFLayer> InLayer) const
{
	// Check if the current name is already unique 
	if (IsLayerNameValid(InLayer, InLayer->GetLayerName()))
	{
		return InLayer->GetLayerName();
	}
	
	// Otherwise try and name the layer based on its index in the layer stack
	int32 LayerIndex = GetIndexForLayer(InLayer);
	if (LayerIndex == INDEX_NONE)
	{
		// If the given layer isn't in the layer stack yet, use the next index
		LayerIndex = GetAllLayers().Num();
	}
	
	static const FText LayerPrefix = LOCTEXT("LayerNamePrefix", "Layer");
	FName NewLayerName = FName(FString::Printf(TEXT("%s%d"), *LayerPrefix.ToString(), LayerIndex));
	int32 IterationIndex = 0;
	while (!IsLayerNameValid(InLayer, NewLayerName))
	{
		NewLayerName = FName(FString::Printf(TEXT("%s%d_%d"), *LayerPrefix.ToString(), LayerIndex, IterationIndex));
		++IterationIndex;
	}
	
	return NewLayerName;
}

void UUAFLayerStack_EditorData::MoveLayerToIndex(const TNonNullPtr<UUAFLayer> LayerToMove, int32 NewLayerIndex)
{
	if (!Layers.IsEmpty())
	{
		NewLayerIndex = FMath::Clamp(NewLayerIndex, 0, Layers.Num() - 1);
		int32 OriginalLayerIndex = GetIndexForLayer(LayerToMove, UE::UAF::Layering::EBaseLayerInclusion::Exclude);
		if (OriginalLayerIndex == NewLayerIndex || OriginalLayerIndex == INDEX_NONE)
		{
			return;
		}
		
		const FScopedTransaction Transaction(LOCTEXT("MoveLayerToIndexAction", "Move Layer to Index"));
		Modify();

		if (NewLayerIndex > OriginalLayerIndex)
		{
			NewLayerIndex += 1;
		}
		else
		{
			OriginalLayerIndex += 1;
		}
		
		if (NewLayerIndex > Layers.Num())
		{
			Layers.AddZeroed();
		}
		else
		{
			Layers.InsertZeroed(NewLayerIndex);
		}
		
		Layers.Swap(NewLayerIndex, OriginalLayerIndex);
		Layers.RemoveAt(OriginalLayerIndex);
		
		BroadcastLayerStackChanged(EAnimNextEditorDataNotifType::PropertyChanged);
	}
}

TObjectPtr<UUAFLayer> UUAFLayerStack_EditorData::AddDefaultAssetBasedLayer(const FAssetData& InAsset)
{
	FScopedTransaction Transaction(LOCTEXT("AddLayerAction", "Add Layer"));

	UUAFLayer* NewLayer = NewObject<UUAFLayer>(this, NAME_None, RF_Transactional);
	if (!NewLayer)
	{
		UE_LOGF(LogAnimation, Error, "UUAFLayerStack_EditorData::AddDefaultAssetBasedLayer: Failed to create a new layer!");
		return nullptr;
	}

	// Before the layer joins the stack: the drop target filters on asset registry data, which can be out of date, and
	// SetLayerAsset checks the loaded asset again. A refused asset adds no empty layer and leaves no undo entry
	FUAFLayerAssetProvider NewContentProvider;
	NewContentProvider.SetOwningLayer(NewLayer);
	if (!NewContentProvider.SetLayerAsset(InAsset.GetAsset()))
	{
		Transaction.Cancel();
		return nullptr;
	}

	Modify();
	if (Layers.Add(NewLayer) == INDEX_NONE)
	{
		UE_LOGF(LogAnimation, Error, "UUAFLayerStack_EditorData::AddDefaultAssetBasedLayer: Failed to add new layer to layer array!");
		return nullptr;
	}

	NewLayer->SetLayerContentProvider(TInstancedStruct<FUAFLayerAssetProvider>::Make(NewContentProvider));
	NewLayer->SetLayerBlendProvider(TInstancedStruct<FUAFDefaultBlendProvider>::Make());

	OnLayerAdded(NewLayer);

	return NewLayer;
}

void UUAFLayerStack_EditorData::SetLayerContentProviderType(const TNonNullPtr<UUAFLayer> Layer, const TNonNullPtr<const UScriptStruct> NewType)
{
	if (!NewType->IsChildOf(FUAFLayerContentProviderBase::StaticStruct()))
	{
		return;
	}

	// Nothing to do if the layer already uses this content provider type.
	if (Layer->GetLayerContentProvider().GetScriptStruct() == NewType)
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("SetLayerContentProviderTypeAction", "Change Layer Content Provider"));
	Modify();
	
	Layer->Modify();

	TInstancedStruct<FUAFLayerContentProviderBase> ContentProvider;
	ContentProvider.InitializeAsScriptStruct(NewType);
	Layer->SetLayerContentProvider(ContentProvider);

	BroadcastLayerStackChanged(EAnimNextEditorDataNotifType::PropertyChanged);
}

void UUAFLayerStack_EditorData::SetLayerBlendProviderType(const TNonNullPtr<UUAFLayer> Layer, const TNonNullPtr<const UScriptStruct> NewType)
{
	if (!NewType->IsChildOf(FUAFLayerBlendProviderBase::StaticStruct()))
	{
		return;
	}

	// Nothing to do if the layer already uses this blend provider type.
	if (Layer->GetLayerBlendProvider().GetScriptStruct() == NewType)
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("SetLayerBlendProviderTypeAction", "Change Layer Blend Provider"));
	Modify();
	
	Layer->Modify();

	TInstancedStruct<FUAFLayerBlendProviderBase> BlendProvider;
	BlendProvider.InitializeAsScriptStruct(NewType);
	Layer->SetLayerBlendProvider(BlendProvider);

	BroadcastLayerStackChanged(EAnimNextEditorDataNotifType::PropertyChanged);
}

bool UUAFLayerStack_EditorData::ShouldCreateAnimNodeData() const
{
	return GenerationMode == UE::UAF::Layering::ELayerDataGenerationMode::TraitAndAnimNode || GenerationMode == UE::UAF::Layering::ELayerDataGenerationMode::AnimNodeOnly;
}

bool UUAFLayerStack_EditorData::ShouldCreateTraitData() const
{
	return GenerationMode == UE::UAF::Layering::ELayerDataGenerationMode::TraitAndAnimNode || GenerationMode == UE::UAF::Layering::ELayerDataGenerationMode::TraitOnly;
}

UE::UAF::Layering::ELayerDataGenerationMode UUAFLayerStack_EditorData::GetGenerationMode() const
{
	return GenerationMode;
}

void UUAFLayerStack_EditorData::BroadcastLayerStackChanged(EAnimNextEditorDataNotifType InType, bool bRefreshUI)
{
	BroadcastModified(InType, this);
	if (bRefreshUI)
	{
		NotifyLayerLayoutChanged();
	}
}

void UUAFLayerStack_EditorData::Initialize(bool bRecompileVM)
{
	const bool bCreatedBaseLayer = BaseLayer == nullptr;
	if (bCreatedBaseLayer)
	{
		BaseLayer = NewObject<UUAFBaseLayer>(this, NAME_None, RF_Transactional);
	}

	Super::Initialize(bRecompileVM);

	if (bCreatedBaseLayer)
	{
		OnLayerAdded(BaseLayer.Get());
	}
}

TSubclassOf<UAssetUserData> UUAFLayerStack_EditorData::GetAssetUserDataClass() const
{
	return UUAFLayerStackWorkspaceAssetUserData::StaticClass();
}

TConstArrayView<TSubclassOf<UUAFRigVMAssetEntry>> UUAFLayerStack_EditorData::GetEntryClasses() const
{
	static const TSubclassOf<UUAFRigVMAssetEntry> Classes[] =
	{
			UAnimNextVariableEntry::StaticClass(),
			UAnimNextAnimationGraphEntry::StaticClass(),
			UUAFSharedVariablesEntry::StaticClass(),
	};

	return Classes;
}

TConstArrayView<EUAFVariableScope> UUAFLayerStack_EditorData::GetAllowedVariableScopes() const
{
	// Derived asset types opt in to Parameter with their own override.
	if (GetClass() == UUAFLayerStack_EditorData::StaticClass())
	{
		static const EUAFVariableScope LayerStackScopes[] = { EUAFVariableScope::Internal, EUAFVariableScope::Parameter, EUAFVariableScope::Local };
		return LayerStackScopes;
	}
	return Super::GetAllowedVariableScopes();
}

#undef LOCTEXT_NAMESPACE
