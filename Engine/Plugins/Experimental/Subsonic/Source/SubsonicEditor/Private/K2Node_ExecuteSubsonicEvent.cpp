// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "K2Node_ExecuteSubsonicEvent.h"

#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_CallFunction.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/CompilerResultsLog.h"
#include "KismetCompiler.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicParameterStore.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(K2Node_ExecuteSubsonicEvent)

#define LOCTEXT_NAMESPACE "K2Node_ExecuteSubsonicEvent"

namespace UE::Subsonic::Editor
{
	namespace ExecuteSubsonicEventPrivate
	{
		const FName EventPinName = TEXT("Event");
		const FName EventNameArgumentName = TEXT("EventName");
		const FName ParametersOverridePinName = TEXT("Parameters");
	} // namespace ExecuteSubsonicEventPrivate

	void UK2Node_ExecuteSubsonicEvent::BindExpansionArguments(FKismetCompilerContext& CompilerContext, UK2Node_CallFunction& CallNode)
	{
		UEdGraphPin* CallEventNamePin = CallNode.FindPinChecked(ExecuteSubsonicEventPrivate::EventNameArgumentName);
		UEdGraphPin* OriginalEventPin = GetEventPin();

		// In the resolved layout no Event pin exists and the name comes from the SelectedEvent
		// property, which duplicates cleanly into the consolidated event graph.
		if (!OriginalEventPin)
		{
#if WITH_EDITORONLY_DATA
			CallEventNamePin->DefaultValue = SelectedEvent.IsNone() ? FString() : SelectedEvent.ToString();
#endif // WITH_EDITORONLY_DATA
			return;
		}

		if (OriginalEventPin->LinkedTo.Num() > 0)
		{
			CompilerContext.MovePinLinksToIntermediate(*OriginalEventPin, *CallEventNamePin);
		}
		else
		{
			CallEventNamePin->DefaultValue = OriginalEventPin->DefaultValue;
		}
	}

	TArray<FSubsonicParameterSignature> UK2Node_ExecuteSubsonicEvent::ComputeResolvedParameters() const
	{
#if WITH_EDITORONLY_DATA
		const TArray<FSubsonicEventSignature> Events = GetResolvedEvents();
		const FSubsonicEventSignature* SelectedEventSig = Events.FindByPredicate(
			[this](const FSubsonicEventSignature& Candidate) { return Candidate.EventName == SelectedEvent; });
		if (SelectedEventSig)
		{
			return SelectedEventSig->Parameters;
		}
#endif // WITH_EDITORONLY_DATA

		return TArray<FSubsonicParameterSignature>();
	}

	void UK2Node_ExecuteSubsonicEvent::CreateUnresolvedLayoutPins()
	{
		using namespace ExecuteSubsonicEventPrivate;

		UEdGraphPin* EventPin = CreatePin(EGPD_Input, K2NodeUtils::GetNamePinType(), EventPinName);
		EventPin->PinToolTip = LOCTEXT("EventPinUnresolvedTooltip",
			"Name of the event to execute. No Interface Collection is bound; use the Parameters pin to pass runtime overrides.").ToString();

		UEdGraphPin* ParametersPin = CreatePin(EGPD_Input, K2NodeUtils::GetParameterStorePinType(), ParametersOverridePinName);
		ParametersPin->PinToolTip = LOCTEXT("ParametersStoreTooltip",
			"Parameter store overlaid on top of the event's defaults. Properties in this store are only utilized if they override matching event parameters.").ToString();
	}

	FPinSignatureDiagnostic UK2Node_ExecuteSubsonicEvent::DiagnoseParameterSource() const
	{
		FPinSignatureDiagnostic Result;

#if WITH_EDITORONLY_DATA
		if (SelectedEvent.IsNone())
		{
			return Result;
		}

		const TArray<FSubsonicEventSignature> Events = GetResolvedEvents();
		const bool bSelectionStillValid = Events.ContainsByPredicate(
			[this](const FSubsonicEventSignature& Candidate) { return Candidate.EventName == SelectedEvent; });
		if (!bSelectionStillValid)
		{
			Result.bIsStale = true;
			Result.Reason = FText::Format(
				LOCTEXT("PinDiag_EventMissingFmt", "Selected event '{0}' is no longer present on the bound Interface Collection."),
				FText::FromName(SelectedEvent));
		}
#endif // WITH_EDITORONLY_DATA

		return Result;
	}

	UEdGraphPin* UK2Node_ExecuteSubsonicEvent::GetEventPin() const
	{
		return FindPin(ExecuteSubsonicEventPrivate::EventPinName, EGPD_Input);
	}

	const UFunction* UK2Node_ExecuteSubsonicEvent::GetExpansionFunction() const
	{
		return USubsonicEventCollectionExecutor::StaticClass()->FindFunctionByName(
			GET_FUNCTION_NAME_CHECKED(USubsonicEventCollectionExecutor, ExecuteEventBP));
	}

	FText UK2Node_ExecuteSubsonicEvent::GetMenuCategory() const
	{
		return LOCTEXT("MenuCategory", "Subsonic|Collection|Events");
	}

	FText UK2Node_ExecuteSubsonicEvent::GetNodeDisplayLabel() const
	{
		return LOCTEXT("NodeDisplayLabel", "Execute Subsonic Event");
	}

	FText UK2Node_ExecuteSubsonicEvent::GetNodeTitle(ENodeTitleType::Type TitleType) const
	{
		if (TitleType == ENodeTitleType::MenuTitle)
		{
			return LOCTEXT("MenuTitle", "Execute Subsonic Event");
		}

#if WITH_EDITORONLY_DATA
		// The resolved layout suffixes the selected event so multiple nodes wired to the same executor
		// are distinguishable at a glance.
		if (IsCollectionResolved() && !SelectedEvent.IsNone())
		{
			if (CachedNodeTitle.IsOutOfDate(this))
			{
				FFormatNamedArguments Args;
				Args.Add(TEXT("EventName"), FText::FromName(SelectedEvent));
				CachedNodeTitle.SetCachedText(
					FText::Format(LOCTEXT("NodeTitleEventFmt", "Execute Subsonic Event ({EventName})"), Args),
					this);
			}
			return CachedNodeTitle;
		}
#endif // WITH_EDITORONLY_DATA

		return LOCTEXT("NodeTitleDefault", "Execute Subsonic Event");
	}

	FText UK2Node_ExecuteSubsonicEvent::GetParameterSourceDescription() const
	{
#if WITH_EDITORONLY_DATA
		return FText::Format(LOCTEXT("ParameterSourceEventFmt", "event '{0}'"), FText::FromName(SelectedEvent));
#else
		return FText::GetEmpty();
#endif // WITH_EDITORONLY_DATA
	}

	TArray<FSubsonicEventSignature> UK2Node_ExecuteSubsonicEvent::GetResolvedEvents() const
	{
		TArray<FSubsonicEventSignature> Result;

#if WITH_EDITORONLY_DATA
		const USubsonicEventCollection* Collection = InterfaceCollection;
		if (!Collection)
		{
			return Result;
		}

		const Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetDefinition();

		// Walk the EFFECTIVE event set (locally-owned + inherited, leftmost-wins) so inherited Public
		// events appear in the picker alongside local ones. The visitor yields the resolved event
		// (local override if present, otherwise the leftmost ancestor's), so pin signatures come from
		// the right copy regardless of authorship. Private events are filtered out below.
		Definition.ForEachEffectiveEvent(
			[&Result](FName EventName, const Core::FSubsonicEvent& Event, bool /*bIsInherited*/, const Core::FEventCollectionAncestorMetadata& /*Source*/)
			{
				if (Event.GetAccess() != ESubsonicMemberAccess::Public)
				{
					return;
				}

				FSubsonicEventSignature Sig;
				Sig.EventName = EventName;
				Sig.DisplayName = EventName;

				const FSubsonicParameterStore& EventParams = Event.GetParameters();
				const FInstancedPropertyBag& EventBag = EventParams.GetConstParameters();
				EventParams.ForEachParameter(
					[&Sig, &EventBag](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess Access)
					{
						if (Access != ESubsonicMemberAccess::Public || Desc.CachedProperty == nullptr)
						{
							return;
						}

						FSubsonicParameterSignature ParamSig;
						ParamSig.Name = Desc.Name;
						ParamSig.TypeId = K2NodeUtils::GetTypeIdForProperty(Desc.CachedProperty);

						const UEdGraphSchema_K2* Schema = GetDefault<UEdGraphSchema_K2>();
						if (!Schema->ConvertPropertyToPinType(Desc.CachedProperty, ParamSig.PinType))
						{
							return;
						}

						// Capture the event-authored default so the synthesized pin shows the value the
						// event will actually use when the pin is left alone. An empty result is fine --
						// the pin then takes the schema's type-default. PropertyValueToString applies the
						// property's offset to the bag's struct memory, matching the pattern used by the
						// StructUtils editor.
						if (const uint8* StructMemory = EventBag.GetValue().GetMemory())
						{
							FBlueprintEditorUtils::PropertyValueToString(Desc.CachedProperty, StructMemory, ParamSig.DefaultValueString, /*OwningObject=*/ nullptr, PPF_None);
						}

						Sig.Parameters.Add(MoveTemp(ParamSig));
					});

				Result.Add(MoveTemp(Sig));
			});
#endif // WITH_EDITORONLY_DATA

		// Sort by display name for a stable dropdown order.
		Result.Sort(
			[](const FSubsonicEventSignature& Left, const FSubsonicEventSignature& Right)
			{
				return Left.DisplayName.LexicalLess(Right.DisplayName);
			});

		return Result;
	}

	FText UK2Node_ExecuteSubsonicEvent::GetTargetPinTooltip() const
	{
		return LOCTEXT("TargetPinTooltip", "The Subsonic event collection executor that runs the event.");
	}

	FText UK2Node_ExecuteSubsonicEvent::GetTooltipText() const
	{
		return LOCTEXT("NodeTooltip",
			"Executes a public event on a Subsonic Event Collection Executor. When the Executor's "
			"Collection is resolvable at edit time, the Event property offers a dropdown of public events "
			"and typed pins can be opted in for each public event-level parameter.");
	}

	bool UK2Node_ExecuteSubsonicEvent::HasParameterSurface() const
	{
#if WITH_EDITORONLY_DATA
		return IsCollectionResolved() && !SelectedEvent.IsNone();
#else
		return false;
#endif // WITH_EDITORONLY_DATA
	}

	void UK2Node_ExecuteSubsonicEvent::OnInterfaceCollectionRefreshed()
	{
#if WITH_EDITORONLY_DATA
		// Keep a selection the refreshed Collection still defines; drop one it does not.
		if (!SelectedEvent.IsNone())
		{
			const TArray<FSubsonicEventSignature> Events = GetResolvedEvents();
			const bool bSelectionStillValid = Events.ContainsByPredicate(
				[this](const FSubsonicEventSignature& Candidate) { return Candidate.EventName == SelectedEvent; });
			if (!bSelectionStillValid)
			{
				SelectedEvent = NAME_None;
			}
		}

		CachedNodeTitle.MarkDirty();
#endif // WITH_EDITORONLY_DATA
	}

	void UK2Node_ExecuteSubsonicEvent::OnInterfaceCollectionReplaced()
	{
#if WITH_EDITORONLY_DATA
		SelectedEvent = NAME_None;
		CachedNodeTitle.MarkDirty();
#endif // WITH_EDITORONLY_DATA
	}

	void UK2Node_ExecuteSubsonicEvent::OnParameterPinsChanged()
	{
		CachedNodeTitle.MarkDirty();
	}

	void UK2Node_ExecuteSubsonicEvent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
	{
#if WITH_EDITORONLY_DATA
		const FName PropertyName = (PropertyChangedEvent.Property != nullptr)
			? PropertyChangedEvent.Property->GetFName()
			: NAME_None;
		const FName MemberName = (PropertyChangedEvent.MemberProperty != nullptr)
			? PropertyChangedEvent.MemberProperty->GetFName()
			: PropertyName;

		const FName SelectedEventName = GET_MEMBER_NAME_CHECKED(UK2Node_ExecuteSubsonicEvent, SelectedEvent);
		if (PropertyName == SelectedEventName || MemberName == SelectedEventName)
		{
			// Event swap: drop any opted-in pin that the new event does not define, and break any wire
			// left on a pin whose parameter changed type between the two events.
			RebuildNode();
		}
#endif // WITH_EDITORONLY_DATA

		Super::PostEditChangeProperty(PropertyChangedEvent);
	}

	void UK2Node_ExecuteSubsonicEvent::ValidateNodeSpecific(FCompilerResultsLog& MessageLog) const
	{
		if (IsCollectionResolved())
		{
#if WITH_EDITORONLY_DATA
			if (SelectedEvent.IsNone())
			{
				MessageLog.Error(*LOCTEXT("NoEventSelected", "Execute Subsonic Event: No event selected. @@").ToString(), this);
			}
#endif // WITH_EDITORONLY_DATA
			return;
		}

		if (!GetEventPin())
		{
			MessageLog.Error(*LOCTEXT("MissingEventPin", "Execute Subsonic Event: Event pin missing. @@").ToString(), this);
		}
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
