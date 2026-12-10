// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Graph/MovieGraphPostProcessMaterialUtils.h"

#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphNode.h"
#include "Graph/MovieGraphPin.h"
#include "Graph/Nodes/MovieGraphImagePassBaseNode.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Materials/MaterialInterface.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Char.h"
#include "Misc/PackageName.h"
#include "Misc/StringBuilder.h"
#include "MoviePipelineDeferredPasses.h"
#include "MovieRenderPipelineCoreModule.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/NameTypes.h"
#include "UObject/Stack.h"
#include "UObject/UnrealType.h"

#if WITH_EDITOR
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#endif

namespace UE::MovieGraph::Private
{
	namespace
	{
		// This prefix is saved in graphs as part of pin names (exposed property info, pins, and edges), so it must not change
		constexpr FStringView PostProcessMaterialPinNamePrefix = TEXTVIEW("PostProcessMaterial_");

		/** Gets the pin type for a property of FMoviePipelinePostProcessPass, or None if a pin can't carry the property's type. */
		EMovieGraphValueType GetPostProcessMaterialPinType(const FProperty* InProperty, TObjectPtr<const UObject>& OutValueTypeObject)
		{
			if (CastField<FBoolProperty>(InProperty))
			{
				return EMovieGraphValueType::Bool;
			}

			if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(InProperty))
			{
				OutValueTypeObject = EnumProperty->GetEnum();
				return EMovieGraphValueType::Enum;
			}

			if (const FSoftObjectProperty* SoftObjectProperty = CastField<FSoftObjectProperty>(InProperty))
			{
				OutValueTypeObject = SoftObjectProperty->PropertyClass.Get();
				return EMovieGraphValueType::SoftObject;
			}

			return EMovieGraphValueType::None;
		}

		/** Whether InProperty is a property of FMoviePipelinePostProcessPass that a pin can drive. */
		bool IsPostProcessMaterialPropertyPromotable(const FProperty* InProperty)
		{
			if (!InProperty || (InProperty->GetOwnerStruct() != FMoviePipelinePostProcessPass::StaticStruct()))
			{
				return false;
			}

			// The same rules as for properties on the node (see UMovieGraphNode::GetOverrideablePropertyInfo()). Arrays are excluded because
			// pins carry a single value.
			if (!InProperty->HasAnyPropertyFlags(CPF_Edit) || InProperty->HasAnyPropertyFlags(CPF_EditConst) || (InProperty->ArrayDim != 1)
				|| InProperty->IsA<FArrayProperty>())
			{
				return false;
			}

			TObjectPtr<const UObject> ValueTypeObject;
			return GetPostProcessMaterialPinType(InProperty, ValueTypeObject) != EMovieGraphValueType::None;
		}

		FMovieGraphPropertyInfo MakePostProcessMaterialPropertyInfo(const FString& InPassName, const FProperty* InProperty, const FName InPinName)
		{
			FMovieGraphPropertyInfo Info;
			Info.Name = InPinName;
			Info.bIsDynamicProperty = true;
			Info.ValueType = GetPostProcessMaterialPinType(InProperty, Info.ValueTypeObject);

#if WITH_EDITOR
			const FText PropertyDisplayName = InProperty->GetDisplayNameText();
			Info.ContextMenuName = FText::Format(
				NSLOCTEXT("MovieGraphNodes", "PostProcessMaterial_ContextMenuName", "[{0}] {1}"), FText::FromString(InPassName), PropertyDisplayName);

			// A pass name can have characters that the name of a variable can't (eg, an apostrophe), so only its letters, digits and
			// underscores are used
			const FString PassAndPropertyName = InPassName + PropertyDisplayName.BuildSourceString();
			FString PromotionName;
			for (const TCHAR Character : PassAndPropertyName)
			{
				if (FChar::IsAlnum(Character) || (Character == TEXT('_')))
				{
					PromotionName.AppendChar(Character);
				}
			}

			PromotionName.LeftInline(NAME_SIZE - 1);
			Info.PromotionName = FName(PromotionName);
#endif

			return Info;
		}

#if WITH_EDITOR
		bool IsPostProcessMaterialPropertyInfo(const FMovieGraphPropertyInfo& InPropertyInfo)
		{
			return InPropertyInfo.bIsDynamicProperty && InPropertyInfo.Name.ToString().StartsWith(PostProcessMaterialPinNamePrefix, ESearchCase::CaseSensitive);
		}
#endif

		void ReportPostProcessMaterialScriptError(const FString& InErrorMessage)
		{
#if WITH_EDITOR
			// RaiseScriptError() only reports errors that are raised from a script
			if (FFrame::GetThreadLocalTopStackFrame())
			{
				UKismetSystemLibrary::RaiseScriptError(InErrorMessage);
				return;
			}
#endif

			UE_LOGF(LogMovieRenderPipeline, Error, "%ls", *InErrorMessage);
		}

		/**
		 * Reads the value that is supplied to the pin of a node's passes. The pin has the type of one pass (a pin for an array has the
		 * type of its elements), so the value is usually the text of one pass. The text of an array of passes is read as well.
		 */
		void ImportPostProcessMaterials(const FArrayProperty* InPassesProperty, const FString& InValue, TArray<FMoviePipelinePostProcessPass>& OutPasses)
		{
			// The text of a pass is a list of its properties in parentheses. The text of an array has each pass in parentheses inside
			// its own, or nothing between them.
			FStringView Text = FStringView(InValue).TrimStart();
			bool bIsOnePass = false;
			if (Text.StartsWith(TEXT('(')))
			{
				Text.RightChopInline(1);
				Text.TrimStartInline();
				bIsOnePass = !Text.IsEmpty() && !Text.StartsWith(TEXT('(')) && !Text.StartsWith(TEXT(')'));
			}

			if (!bIsOnePass)
			{
				InPassesProperty->ImportText_Direct(*InValue, &OutPasses, nullptr, PPF_None);
				return;
			}

			const UScriptStruct* PassStruct = FMoviePipelinePostProcessPass::StaticStruct();
			PassStruct->ImportText(*InValue, &OutPasses.AddDefaulted_GetRef(), nullptr, PPF_None, GLog, PassStruct->GetName());
		}

		/** Whether InPass is the pass that InPassName names. Pass names are not case-sensitive. */
		bool IsPostProcessMaterialNamed(const FMoviePipelinePostProcessPass& InPass, const FString& InPassName)
		{
			return FPostProcessMaterialUtils::GetPassName(InPass).Equals(InPassName, ESearchCase::IgnoreCase);
		}

		/**
		 * Gets the name of the output that the renderer writes InPass to, which decides whether a pass that a node adds takes the place
		 * of an upstream pass. For a pass with no name it is the name of the material that the renderer loads. That is not the name in
		 * the pass's path if the material was renamed and the path was not updated, because the path is then loaded through a redirector.
		 * The name in the path is used for a material that can't be loaded.
		 */
		FString GetPostProcessMaterialOutputName(const FMoviePipelinePostProcessPass& InPass)
		{
			if (InPass.Name.IsEmpty())
			{
				if (const UMaterialInterface* Material = InPass.Material.LoadSynchronous())
				{
					return Material->GetName();
				}
			}

			return FPostProcessMaterialUtils::GetPassName(InPass);
		}

		/**
		 * Adds the entries of one node to the passes that were built from the nodes upstream of it. An entry that is not enabled adds
		 * nothing, so that the entries a node has by default leave the upstream passes as they are. An entry takes the place of the
		 * upstream passes that have its name, but not of another entry of its own node: two entries of a node that have one name are
		 * both kept, as they are for a node that replaces the upstream passes.
		 */
		void AddPostProcessMaterialEntries(const TConstArrayView<FMoviePipelinePostProcessPass> InEntries, TArray<FMoviePipelinePostProcessPass>& InOutPasses)
		{
			// Entries that are not enabled add nothing. This is checked first because the names of the passes are only needed to add an
			// entry, and getting them can load the materials of the passes.
			const bool bHasEnabledEntry = InEntries.ContainsByPredicate([](const FMoviePipelinePostProcessPass& Entry)
			{
				return Entry.bEnabled;
			});
			if (!bHasEnabledEntry)
			{
				return;
			}

			// The output name of each upstream pass in InOutPasses. Output names are not case-sensitive. A pass that an entry of this
			// node has taken the place of, or that this node has added, has no name here, so that no other entry of the node matches it.
			TArray<FString> UpstreamPassNames;
			UpstreamPassNames.Reserve(InOutPasses.Num() + InEntries.Num());
			for (const FMoviePipelinePostProcessPass& Pass : InOutPasses)
			{
				UpstreamPassNames.Add(GetPostProcessMaterialOutputName(Pass));
			}

			for (const FMoviePipelinePostProcessPass& Entry : InEntries)
			{
				if (!Entry.bEnabled)
				{
					continue;
				}

				const FString EntryName = GetPostProcessMaterialOutputName(Entry);
				const int32 UpstreamPassIndex = EntryName.IsEmpty() ? INDEX_NONE : UpstreamPassNames.IndexOfByPredicate([&EntryName](const FString& PassName)
				{
					return PassName.Equals(EntryName, ESearchCase::IgnoreCase);
				});
				if (UpstreamPassIndex == INDEX_NONE)
				{
					InOutPasses.Add(Entry);
					UpstreamPassNames.AddDefaulted();
					continue;
				}

				// The entry takes the place of the first upstream pass that has its name, and the other upstream passes with the name
				// are removed
				InOutPasses[UpstreamPassIndex] = Entry;
				UpstreamPassNames[UpstreamPassIndex].Reset();
				for (int32 PassIndex = InOutPasses.Num() - 1; PassIndex > UpstreamPassIndex; --PassIndex)
				{
					if (UpstreamPassNames[PassIndex].Equals(EntryName, ESearchCase::IgnoreCase))
					{
						InOutPasses.RemoveAt(PassIndex);
						UpstreamPassNames.RemoveAt(PassIndex);
					}
				}
			}
		}
	}

	void FPostProcessMaterialUtils::AppendOverrideablePropertyInfo(const UMovieGraphImagePassBaseNode& InNode, TArray<FMovieGraphPropertyInfo>& InOutPropertyInfo)
	{
		bool bIsOverridingPasses = false;
		GetPasses(InNode, bIsOverridingPasses);

		ForEachPromotableProperty(InNode, [&InNode, bIsOverridingPasses, &InOutPropertyInfo](const FMoviePipelinePostProcessPass& InPass, const FProperty* InProperty, const FName InPinName)
		{
			// The entries of a node that does not override its passes are not used, so their pins are not offered. A pin that is already
			// exposed stays valid, so that it is kept if the override is turned off and on again.
			const bool bIsExposed = InNode.ExposedPropertyInfo.ContainsByPredicate([InPinName](const FMovieGraphPropertyInfo& ExposedInfo)
			{
				return ExposedInfo.Name == InPinName;
			});
			if (bIsOverridingPasses || bIsExposed)
			{
				InOutPropertyInfo.Add(MakePostProcessMaterialPropertyInfo(GetPassName(InPass), InProperty, InPinName));
			}

			return true;
		});
	}

	bool FPostProcessMaterialUtils::GetPromotionDefaultValue(const UMovieGraphImagePassBaseNode& InNode, const FMovieGraphPropertyInfo& InPropertyInfo, FString& OutSerializedValue)
	{
		bool bFoundProperty = false;
		ForEachPromotableProperty(InNode, [&InPropertyInfo, &OutSerializedValue, &bFoundProperty](const FMoviePipelinePostProcessPass& InPass, const FProperty* InProperty, const FName InPinName)
		{
			if (InPinName != InPropertyInfo.Name)
			{
				return true;
			}

			// Promote with the current value of the pass, the same as native properties
			OutSerializedValue.Reset();
			InProperty->ExportTextItem_InContainer(OutSerializedValue, &InPass, nullptr, nullptr, PPF_None);
			bFoundProperty = true;
			return false;
		});

		return bFoundProperty;
	}

	void FPostProcessMaterialUtils::CollectEntriesForFlattening(const UMovieGraphImagePassBaseNode& InNode, UMovieGraphImagePassBaseNode& InFlattenedNode, const FMovieGraphEvaluationContext& InEvaluationContext)
	{
		// The graph is evaluated in reverse (Outputs to Inputs), so the nodes whose entries were already collected are downstream of
		// InNode. If one of them replaces the passes from upstream nodes (which a node does by default), the entries of InNode are not
		// used.
		if (InFlattenedNode.bArePendingPostProcessMaterialsComplete)
		{
			return;
		}

		TArray<FMoviePipelinePostProcessPass> Entries;
		if (!ResolveEntries(InNode, InEvaluationContext, Entries))
		{
			return;
		}

		// The passes of the flattened node are built from the collected entries in BuildFlattenedPasses(). They are marked as overridden
		// here so that the graph does not also copy InNode's passes to the flattened node: it would read the value of their pin as an
		// array, which fails for a value that is one pass.
		if (const FBoolProperty* OverrideProperty = UMovieGraphConfig::FindOverridePropertyForRealProperty(InNode.GetClass(), FindPassesProperty(InNode)))
		{
			OverrideProperty->SetPropertyValue_InContainer(&InFlattenedNode, true);
		}

		// InNode is upstream of the nodes whose entries were already collected, so its entries come before theirs
		InFlattenedNode.PendingPostProcessMaterialCounts.Insert(Entries.Num(), 0);
		InFlattenedNode.PendingPostProcessMaterials.Insert(MoveTemp(Entries), 0);
		InFlattenedNode.bArePendingPostProcessMaterialsComplete = ShouldReplace(InNode, InEvaluationContext);
	}

	void FPostProcessMaterialUtils::BuildFlattenedPasses(UMovieGraphImagePassBaseNode& InFlattenedNode)
	{
		bool bIsOverridingPasses = false;
		TArray<FMoviePipelinePostProcessPass>* Passes = InFlattenedNode.GetMutablePostProcessMaterials(bIsOverridingPasses);

		// Keep the original entries so ResolvePassNames() can match passes after resolving their names.
		if (Passes && !InFlattenedNode.PendingPostProcessMaterialCounts.IsEmpty())
		{
			*Passes = CombinePendingEntries(InFlattenedNode);
		}
	}

	void FPostProcessMaterialUtils::ResolvePassNames(UMovieGraphImagePassBaseNode& InFlattenedNode, TFunctionRef<void(FString&)> InResolveFunc)
	{
		bool bIsOverridingPasses = false;
		if (TArray<FMoviePipelinePostProcessPass>* Passes = InFlattenedNode.GetMutablePostProcessMaterials(bIsOverridingPasses))
		{
			// The names of the collected entries are resolved if nodes contributed any, otherwise the names of the node's own passes.
			// Each name is resolved once: the passes that are built from the collected entries have the names that are resolved here.
			const bool bHasContributingNodes = !InFlattenedNode.PendingPostProcessMaterialCounts.IsEmpty();
			TArray<FMoviePipelinePostProcessPass>& Entries = bHasContributingNodes ? InFlattenedNode.PendingPostProcessMaterials : *Passes;
			for (FMoviePipelinePostProcessPass& Entry : Entries)
			{
				InResolveFunc(Entry.Name);
			}

			// A pass is written under its name with the tokens in it resolved, so that is the name that decides whether a pass that a
			// node adds takes the place of an upstream pass. BuildFlattenedPasses() built the passes from the names as they are set, so
			// they are built again here from the resolved names.
			if (bHasContributingNodes)
			{
				*Passes = CombinePendingEntries(InFlattenedNode);
			}
		}

		InFlattenedNode.PendingPostProcessMaterials.Reset();
		InFlattenedNode.PendingPostProcessMaterialCounts.Reset();
		InFlattenedNode.bArePendingPostProcessMaterialsComplete = false;
	}

	FName FPostProcessMaterialUtils::GetPinName(const FString& InPassName, const FName& InPropertyName, const ANSICHAR* InFunctionName)
	{
		const FProperty* PassProperty = FindFProperty<FProperty>(FMoviePipelinePostProcessPass::StaticStruct(), InPropertyName);
		const FName PinName = GetPinNameIfPromotable(InPassName, PassProperty);
		if (PinName.IsNone())
		{
			ReportPostProcessMaterialScriptError(FString::Printf(
				TEXT("%hs: '%s' of a post-process material pass named '%s' can't be promoted to a pin. The pass must have a name, and promotable properties hold a single value. Use the C++ property name (eg, 'bEnabled')."),
				InFunctionName, *InPropertyName.ToString(), *InPassName));
		}

		return PinName;
	}

	FName FPostProcessMaterialUtils::GetPinNameIfPromotable(FStringView InPassName, const FProperty* InProperty)
	{
		if (InPassName.IsEmpty() || !IsPostProcessMaterialPropertyPromotable(InProperty))
		{
			return NAME_None;
		}

		// The property name is last so that a pass name that ends in a number is not read as the number of the FName
		TStringBuilder<256> PinName;
		PinName << PostProcessMaterialPinNamePrefix << InPassName << TEXT('_') << InProperty->GetName();

		return (PinName.Len() < NAME_SIZE) ? FName(PinName.ToView()) : NAME_None;
	}

	FString FPostProcessMaterialUtils::GetPassName(const FMoviePipelinePostProcessPass& InPass)
	{
		if (!InPass.Name.IsEmpty())
		{
			return InPass.Name;
		}

		// The renderer names a pass that has no name after its material, which is the object that the path refers to. That is not the
		// asset for a material that is inside one (eg, a material instance that is owned by another object).
		return FPackageName::ObjectPathToObjectName(InPass.Material.ToSoftObjectPath().ToString());
	}

	const TArray<FMoviePipelinePostProcessPass>* FPostProcessMaterialUtils::GetPasses(const UMovieGraphImagePassBaseNode& InNode, bool& bOutIsOverridden)
	{
		// GetMutablePostProcessMaterials() does not change the node; it is not const because it returns passes that can be changed
		return const_cast<UMovieGraphImagePassBaseNode&>(InNode).GetMutablePostProcessMaterials(bOutIsOverridden);
	}

	const FArrayProperty* FPostProcessMaterialUtils::FindPassesProperty(const UMovieGraphImagePassBaseNode& InNode)
	{
		bool bIsOverridingPasses = false;
		const TArray<FMoviePipelinePostProcessPass>* Passes = GetPasses(InNode, bIsOverridingPasses);
		if (!Passes)
		{
			return nullptr;
		}

		for (TFieldIterator<FArrayProperty> PropertyIterator(InNode.GetClass()); PropertyIterator; ++PropertyIterator)
		{
			if (PropertyIterator->ContainerPtrToValuePtr<void>(&InNode) == Passes)
			{
				return *PropertyIterator;
			}
		}

		return nullptr;
	}

	const FBoolProperty* FPostProcessMaterialUtils::FindReplaceProperty(const UMovieGraphImagePassBaseNode& InNode)
	{
		const FName PropertyName = InNode.GetReplacePostProcessMaterialsPropertyName();
		return PropertyName.IsNone() ? nullptr : FindFProperty<FBoolProperty>(InNode.GetClass(), PropertyName);
	}

	bool FPostProcessMaterialUtils::ShouldReplace(const UMovieGraphImagePassBaseNode& InNode, const FMovieGraphEvaluationContext& InEvaluationContext)
	{
		const FBoolProperty* ReplaceProperty = FindReplaceProperty(InNode);
		if (!ReplaceProperty)
		{
			return true;
		}

		// A value supplied to the pin of the property is used in place of the node's own value, the same as for other properties
		FString ResolvedValue;
		if (InNode.ResolveExposedPinValue(ReplaceProperty->GetFName(), InEvaluationContext, ResolvedValue))
		{
			return ResolvedValue.ToBool();
		}

		// The value of a property that is not overridden is not used, so the node has the default value
		const FBoolProperty* OverrideProperty = UMovieGraphConfig::FindOverridePropertyForRealProperty(InNode.GetClass(), ReplaceProperty);
		const bool bIsOverridden = OverrideProperty && OverrideProperty->GetPropertyValue_InContainer(&InNode);
		const UObject* ValueOwner = bIsOverridden ? &InNode : InNode.GetClass()->GetDefaultObject();
		return ReplaceProperty->GetPropertyValue_InContainer(ValueOwner);
	}

	bool FPostProcessMaterialUtils::ResolveEntries(const UMovieGraphImagePassBaseNode& InNode, const FMovieGraphEvaluationContext& InEvaluationContext, TArray<FMoviePipelinePostProcessPass>& OutEntries)
	{
		bool bIsOverridingPasses = false;
		const TArray<FMoviePipelinePostProcessPass>* Passes = GetPasses(InNode, bIsOverridingPasses);
		const FArrayProperty* PassesProperty = FindPassesProperty(InNode);
		if (!Passes || !PassesProperty)
		{
			return false;
		}

		// A value supplied to the pin of the passes property is used in place of the node's own entries, the same as for other properties
		FString ResolvedValue;
		if (InNode.ResolveExposedPinValue(PassesProperty->GetFName(), InEvaluationContext, ResolvedValue))
		{
			ImportPostProcessMaterials(PassesProperty, ResolvedValue, OutEntries);
			return true;
		}

		if (!bIsOverridingPasses)
		{
			return false;
		}

		OutEntries = *Passes;

		ForEachPromotableProperty(InNode, [&InNode, Passes, &InEvaluationContext, &OutEntries](const FMoviePipelinePostProcessPass& InPass, const FProperty* InProperty, const FName InPinName)
		{
			// If the pin is not connected (or its value can't be resolved), the entry's own value is used
			FString ResolvedPropertyValue;
			if (!InNode.ResolveExposedPinValue(InPinName, InEvaluationContext, ResolvedPropertyValue))
			{
				return true;
			}

			// Entries with the same name share the pin. They are found by the names on the node, because a pin can change the material
			// that names an entry in OutEntries.
			const FString PassName = GetPassName(InPass);
			for (int32 EntryIndex = 0; EntryIndex < OutEntries.Num(); ++EntryIndex)
			{
				if (!IsPostProcessMaterialNamed((*Passes)[EntryIndex], PassName))
				{
					continue;
				}

				if (!InProperty->ImportText_InContainer(*ResolvedPropertyValue, &OutEntries[EntryIndex], nullptr, PPF_None))
				{
					UE_LOGF(LogMovieRenderPipeline, Warning, "Node '%ls': could not apply the value '%ls' supplied to pin '%ls'.",
						*InNode.GetName(), *ResolvedPropertyValue, *InPinName.ToString());
				}
			}

			return true;
		});

		return true;
	}

	// If another struct array needs per-entry field pins, consider sharing field enumeration and pin promotion.
	// Each node can decide which entries share a pin. Here, passes with the same name share pins even if their materials differ.
	void FPostProcessMaterialUtils::ForEachPromotableProperty(const UMovieGraphImagePassBaseNode& InNode,
		TFunctionRef<bool(const FMoviePipelinePostProcessPass& InPass, const FProperty* InProperty, const FName InPinName)> InFunction)
	{
		bool bIsOverridingPasses = false;
		const TArray<FMoviePipelinePostProcessPass>* Passes = GetPasses(InNode, bIsOverridingPasses);
		if (!Passes)
		{
			return;
		}

		TSet<FName> VisitedPinNames;
		for (const FMoviePipelinePostProcessPass& Pass : *Passes)
		{
			const FString PassName = GetPassName(Pass);
			for (TFieldIterator<FProperty> PropertyIterator(FMoviePipelinePostProcessPass::StaticStruct()); PropertyIterator; ++PropertyIterator)
			{
				const FProperty* PassProperty = *PropertyIterator;
				const FName PinName = GetPinNameIfPromotable(PassName, PassProperty);
				if (PinName.IsNone())
				{
					continue;
				}

				bool bIsAlreadyVisited = false;
				VisitedPinNames.Add(PinName, &bIsAlreadyVisited);
				if (bIsAlreadyVisited)
				{
					continue;
				}

				if (!InFunction(Pass, PassProperty, PinName))
				{
					return;
				}
			}
		}
	}

	TArray<FMoviePipelinePostProcessPass> FPostProcessMaterialUtils::CombinePendingEntries(const UMovieGraphImagePassBaseNode& InFlattenedNode)
	{
		TArray<FMoviePipelinePostProcessPass> CombinedPasses;

		TConstArrayView<FMoviePipelinePostProcessPass> RemainingEntries = InFlattenedNode.PendingPostProcessMaterials;
		for (int32 NodeIndex = 0; NodeIndex < InFlattenedNode.PendingPostProcessMaterialCounts.Num(); ++NodeIndex)
		{
			const TConstArrayView<FMoviePipelinePostProcessPass> NodeEntries = RemainingEntries.Left(InFlattenedNode.PendingPostProcessMaterialCounts[NodeIndex]);
			RemainingEntries = RemainingEntries.RightChop(NodeEntries.Num());

			if (NodeIndex == 0)
			{
				// The entries of the most upstream node are the passes that the entries of the other nodes are added to. They are kept as
				// they are (a pass that is not enabled stays in the passes), so the passes of a node that replaces the upstream ones
				// don't change.
				CombinedPasses.Append(NodeEntries.GetData(), NodeEntries.Num());
			}
			else
			{
				AddPostProcessMaterialEntries(NodeEntries, CombinedPasses);
			}
		}

		return CombinedPasses;
	}

#if WITH_EDITOR
	void FPostProcessMaterialUtils::SavePassNamesBeforeChange(UMovieGraphImagePassBaseNode& InNode)
	{
		InNode.PostProcessMaterialNamesBeforeChange.Reset();

		bool bIsOverridingPasses = false;
		if (const TArray<FMoviePipelinePostProcessPass>* Passes = GetPasses(InNode, bIsOverridingPasses))
		{
			for (const FMoviePipelinePostProcessPass& Pass : *Passes)
			{
				InNode.PostProcessMaterialNamesBeforeChange.Add(GetPassName(Pass));
			}
		}
	}

	void FPostProcessMaterialUtils::UpdatePinsAfterChange(UMovieGraphImagePassBaseNode& InNode, const FPropertyChangedEvent& InPropertyChangedEvent)
	{
		const FArrayProperty* PassesProperty = FindPassesProperty(InNode);
		if (!PassesProperty || (InPropertyChangedEvent.GetMemberPropertyName() != PassesProperty->GetFName())
			|| (InPropertyChangedEvent.ChangeType == EPropertyChangeType::Interactive))
		{
			return;
		}

		// Only a change to a name, or to the material that names a pass without one, renames a pass. Other changes (eg, removing an entry)
		// move the entries, so their old and new names can't be paired up by index.
		const FName ChangedPropertyName = InPropertyChangedEvent.GetPropertyName();
		bool bChangedExposedProperties = false;
		if ((ChangedPropertyName == GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, Name))
			|| (ChangedPropertyName == GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, Material)))
		{
			bChangedExposedProperties |= RenamePins(InNode);
		}

		bChangedExposedProperties |= RemoveStalePins(InNode);

		if (bChangedExposedProperties)
		{
			InNode.UpdatePins();

			// Renaming a pin does not add or remove pins, so UpdatePins() does not always broadcast
			InNode.OnNodeChangedDelegate.Broadcast(&InNode);
		}
	}

	bool FPostProcessMaterialUtils::RenamePins(UMovieGraphImagePassBaseNode& InNode)
	{
		bool bIsOverridingPasses = false;
		const TArray<FMoviePipelinePostProcessPass>* Passes = GetPasses(InNode, bIsOverridingPasses);
		if (!Passes)
		{
			return false;
		}

		bool bRenamedPins = false;
		const int32 NumCommonPasses = FMath::Min(InNode.PostProcessMaterialNamesBeforeChange.Num(), Passes->Num());
		for (int32 Index = 0; Index < NumCommonPasses; ++Index)
		{
			const FString& OldName = InNode.PostProcessMaterialNamesBeforeChange[Index];
			const FString NewName = GetPassName((*Passes)[Index]);
			if (OldName.Equals(NewName, ESearchCase::CaseSensitive))
			{
				continue;
			}

			// Pin names are not case-sensitive, so a change of case keeps the pins and only updates their labels. Otherwise, the pins stay
			// with another entry that still has the old name.
			const bool bIsOnlyCaseChanged = OldName.Equals(NewName, ESearchCase::IgnoreCase);
			const bool bIsOldNameStillUsed = !bIsOnlyCaseChanged && Passes->ContainsByPredicate([&OldName](const FMoviePipelinePostProcessPass& Pass)
			{
				return IsPostProcessMaterialNamed(Pass, OldName);
			});
			if (bIsOldNameStillUsed)
			{
				continue;
			}

			// Entries with the same name share their pins, which are labeled with the name of the first of them (the entry that was
			// renamed, if no entry before it has the name)
			const FMoviePipelinePostProcessPass* FirstPassWithNewName = Passes->FindByPredicate([&NewName](const FMoviePipelinePostProcessPass& Pass)
			{
				return IsPostProcessMaterialNamed(Pass, NewName);
			});
			const FString PinLabelName = GetPassName(*FirstPassWithNewName);

			for (TFieldIterator<FProperty> PropertyIterator(FMoviePipelinePostProcessPass::StaticStruct()); PropertyIterator; ++PropertyIterator)
			{
				const FProperty* PassProperty = *PropertyIterator;
				const FName OldPinName = GetPinNameIfPromotable(OldName, PassProperty);
				const FName NewPinName = GetPinNameIfPromotable(PinLabelName, PassProperty);

				// If the new name has no pin name (eg, it is empty), the old pin is removed along with the other stale pins
				if (!OldPinName.IsNone() && !NewPinName.IsNone())
				{
					bRenamedPins |= RenameExposedProperty(InNode, OldPinName, MakePostProcessMaterialPropertyInfo(PinLabelName, PassProperty, NewPinName));
				}
			}
		}

		return bRenamedPins;
	}

	bool FPostProcessMaterialUtils::RemoveStalePins(UMovieGraphImagePassBaseNode& InNode)
	{
		TSet<FName> ValidPinNames;
		ForEachPromotableProperty(InNode, [&ValidPinNames](const FMoviePipelinePostProcessPass& InPass, const FProperty* InProperty, const FName InPinName)
		{
			ValidPinNames.Add(InPinName);
			return true;
		});

		TArray<FName> StalePinNames;
		for (const FMovieGraphPropertyInfo& ExposedInfo : InNode.ExposedPropertyInfo)
		{
			if (IsPostProcessMaterialPropertyInfo(ExposedInfo) && !ValidPinNames.Contains(ExposedInfo.Name))
			{
				StalePinNames.Add(ExposedInfo.Name);
			}
		}

		for (const FName& StalePinName : StalePinNames)
		{
			RemoveExposedProperty(InNode, StalePinName);
		}

		return !StalePinNames.IsEmpty();
	}

	void FPostProcessMaterialUtils::RemoveExposedProperty(UMovieGraphImagePassBaseNode& InNode, const FName InPropertyName)
	{
		if (UMovieGraphPin* Pin = InNode.GetInputPin(InPropertyName))
		{
			Pin->BreakAllEdges();
		}

		InNode.ExposedPropertyInfo.RemoveAll([InPropertyName](const FMovieGraphPropertyInfo& ExposedInfo)
		{
			return ExposedInfo.Name == InPropertyName;
		});
	}

	bool FPostProcessMaterialUtils::RenameExposedProperty(UMovieGraphImagePassBaseNode& InNode, const FName InOldPropertyName, const FMovieGraphPropertyInfo& InNewPropertyInfo)
	{
		FMovieGraphPropertyInfo* ExposedInfo = InNode.ExposedPropertyInfo.FindByPredicate([InOldPropertyName](const FMovieGraphPropertyInfo& Info)
		{
			return Info.Name == InOldPropertyName;
		});
		if (!ExposedInfo)
		{
			return false;
		}

		const FName NewPropertyName = InNewPropertyInfo.Name;
		if (InOldPropertyName != NewPropertyName)
		{
			const bool bIsNewNameExposed = InNode.ExposedPropertyInfo.ContainsByPredicate([NewPropertyName](const FMovieGraphPropertyInfo& Info)
			{
				return Info.Name == NewPropertyName;
			});
			if (bIsNewNameExposed)
			{
				// The new name already has a pin, which is kept. This one (and its connection) is redundant.
				RemoveExposedProperty(InNode, InOldPropertyName);
				return true;
			}

			if (UMovieGraphPin* Pin = InNode.GetInputPin(InOldPropertyName))
			{
				Pin->Modify();
				Pin->Properties.Label = NewPropertyName;
			}

			if (InNode.GraphNode)
			{
				if (UEdGraphPin* EditorPin = InNode.GraphNode->FindPin(InOldPropertyName, EGPD_Input))
				{
					EditorPin->Modify();
					EditorPin->PinName = NewPropertyName;
				}
			}
		}

		*ExposedInfo = InNewPropertyInfo;
		return true;
	}
#endif // WITH_EDITOR

	bool FindPostProcessMaterialConflicts(const TConstArrayView<FMoviePipelinePostProcessPass> InPasses, const FStringView InBeautyOutputName, TArray<FString>& OutConflicts)
	{
		// The output and the material of each pass that is rendered, which are found the way that FMovieGraphDeferredPass finds them
		struct FRenderedPass
		{
			FString OutputName;
			FName MaterialName;
		};
		TArray<FRenderedPass, TInlineAllocator<8>> RenderedPasses;

		const int32 NumConflictsBefore = OutConflicts.Num();
		for (const FMoviePipelinePostProcessPass& Pass : InPasses)
		{
			const UMaterialInterface* Material = Pass.bEnabled ? Pass.Material.LoadSynchronous() : nullptr;
			if (!Material)
			{
				continue;
			}

			FRenderedPass RenderedPass;
			RenderedPass.OutputName = Pass.Name.IsEmpty() ? Material->GetName() : Pass.Name;
			RenderedPass.MaterialName = Material->GetFName();

			// Output names are compared the way that FMovieGraphRenderDataIdentifier compares them, which is not case-sensitive
			const FRenderedPass* PassWithSameOutput = RenderedPasses.FindByPredicate([&RenderedPass](const FRenderedPass& EarlierPass)
			{
				return EarlierPass.OutputName.Equals(RenderedPass.OutputName, ESearchCase::IgnoreCase);
			});

			// The image of a material is given to the pipe that is registered under the material's name, so only one pass receives it
			const FRenderedPass* PassWithSameMaterial = RenderedPasses.FindByPredicate([&RenderedPass](const FRenderedPass& EarlierPass)
			{
				return EarlierPass.MaterialName == RenderedPass.MaterialName;
			});

			if (!InBeautyOutputName.IsEmpty() && FStringView(RenderedPass.OutputName).Equals(InBeautyOutputName, ESearchCase::IgnoreCase))
			{
				OutConflicts.Add(FString::Printf(
					TEXT("The post-process material pass '%s' has the same name as the beauty pass. Each output needs its own name."), *RenderedPass.OutputName));
			}
			else if (PassWithSameOutput)
			{
				OutConflicts.Add(FString::Printf(
					TEXT("More than one enabled post-process material pass is named '%s'. Each pass needs its own name (a pass with no name is named after its material)."),
					*RenderedPass.OutputName));
			}
			else if (PassWithSameMaterial)
			{
				OutConflicts.Add(FString::Printf(
					TEXT("The post-process material passes '%s' and '%s' both use a material named '%s'. Each enabled pass needs a material with its own name."),
					*PassWithSameMaterial->OutputName, *RenderedPass.OutputName, *RenderedPass.MaterialName.ToString()));
			}

			RenderedPasses.Add(MoveTemp(RenderedPass));
		}

		return OutConflicts.Num() > NumConflictsBefore;
	}
}
